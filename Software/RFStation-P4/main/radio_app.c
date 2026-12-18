#include "radio_app.h"

#include <inttypes.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "tusb.h"
#include "tinyusb_cdc_acm.h"
#include "si446x.h"
#include "radio_config1.h"
#include "scan_log.h"
#include "usb_console.h"

#define CHANNELS 64
#define POLL_MS 5
#define BOTH 2
#define CDC_PORT TINYUSB_CDC_ACM_0
#define CONTROL_BAUD 230400
#define NO_CHANNEL UINT8_MAX

typedef struct {
    uint8_t radio, first, last;
    uint16_t dwell_ms;
    bool hold;
} scan_config_t;

typedef struct {
    uint32_t base_hz, step_hz;
} frequency_plan_t;

static const frequency_plan_t defaults[2] = {
    {433000000u, 250000u}, {915000000u, 250000u}
};
static frequency_plan_t standalone[2], pc_plan[2];

// Validate the full sum before narrowing. Even valid plans can have channels
// outside the Si4464 bands, including holes in the middle of a requested scan.
static uint32_t frequency(const frequency_plan_t *plan, uint8_t ch)
{
    if (ch >= CHANNELS) return 0;
    uint64_t hz = plan->base_hz + (uint64_t)plan->step_hz * ch;
    return hz <= UINT32_MAX && Si446x_frequencyDivider(hz) ? (uint32_t)hz : 0;
}

typedef struct {
    si446x_handle_t dev;
    uint8_t tuned, fixed_len;
    uint16_t sync;
    int64_t retry_after;
    bool custom_profile, restore_profile;
} radio_t;

// The radio task owns all SPI and CDC data transfers. The UI takes this mutex
// only to change controls. Never acquire the LVGL lock while holding it.
static SemaphoreHandle_t control;
static atomic_bool disconnected, port_open, announce;
static atomic_bool usb_locked, release_requested;
// CDC line coding persists across bus resets. A raw client must explicitly
// switch away from the control rate, independently of DTR or cable changes.
enum { BAUD_NORMAL, BAUD_CONTROL, BAUD_FLUSH };
static atomic_int baud_gate;
static bool exiting_pc;
static bool awaiting_command;
static int64_t next_greeting;
static radio_t radios[2];
static example_ui_mode_t screen;
static uint32_t generation;
static uint8_t selected, dual_tx, channel;
static scan_config_t scan = { .last = CHANNELS - 1, .dwell_ms = 80 };
static int16_t samples[CHANNELS];
static uint8_t scan_ch;
static int16_t peak;
static uint32_t sweep;
static int64_t next_sample, dwell_end, next_status;
static uint32_t tx_bytes, rx_bytes, dropped;
static uint8_t sending, pending_len;
static uint32_t pending_generation;
static bool dirty;
static usb_console_t parser;
static enum { PC_STOPPED, PC_SCAN, PC_RX } pc_mode;
static uint8_t pc_radio, pc_channel;
static scan_config_t pc_scan;
static uint8_t output[2048];
static size_t queued;

static void reply(const char *text);
static void lock_controls(void) { xSemaphoreTake(control, portMAX_DELAY); }
static void unlock_controls(void) { xSemaphoreGive(control); }

bool radio_app_usb_locked(void)
{
    return atomic_load(&usb_locked) || atomic_load(&baud_gate) != BAUD_NORMAL;
}

bool example_radio_available(uint8_t index)
{
    if (index == BOTH) return radios[0].dev && radios[1].dev;
    return index < 2 && radios[index].dev;
}

static bool scanning(void)
{
    return screen == EXAMPLE_UI_MODE_SCANNER ||
           (screen == EXAMPLE_UI_MODE_PC && pc_mode == PC_SCAN);
}

static bool receiving(void)
{
    return screen == EXAMPLE_UI_MODE_SEND_RECV ||
           (screen == EXAMPLE_UI_MODE_PC && pc_mode == PC_RX);
}

static uint8_t tx_radio(void)
{
    return selected == BOTH ? dual_tx : selected;
}

static const scan_config_t *scan_settings(void)
{
    return screen == EXAMPLE_UI_MODE_PC ? &pc_scan : &scan;
}

static uint32_t active_frequency(uint8_t index, uint8_t ch)
{
    const frequency_plan_t *plans = screen == EXAMPLE_UI_MODE_PC ? pc_plan : standalone;
    return index < 2 ? frequency(&plans[index], ch) : 0;
}

static bool custom_frequency(uint8_t index)
{
    return pc_plan[index].base_hz != defaults[index].base_hz ||
           pc_plan[index].step_hz != defaults[index].step_hz;
}

// A route change invalidates old USB input, partial commands and old UI data.
// A frame already on air is serviced to completion before touching that chip.
static void change_route(void)
{
    ++generation;
    dirty = true;
    next_status = 0;
    if (scanning()) {
        scan_ch = scan_settings()->first;
        sweep = 0;
        next_sample = dwell_end = 0;
        peak = SI446X_RSSI_INVALID;
        for (int i = 0; i < CHANNELS; ++i) samples[i] = SI446X_RSSI_INVALID;
    }
}

static void clear_usb(void)
{
    if (tud_mounted()) {
        tud_cdc_n_read_flush(CDC_PORT);
        if (!exiting_pc) tud_cdc_n_write_clear(CDC_PORT);
    }
    // Preserve a partially written EXIT across fast Home -> Send & Recv changes.
    if (!exiting_pc) queued = 0;
    parser = (usb_console_t){0};
    awaiting_command = true;
    next_greeting = 0;
}

static void reset_stream(void)
{
    clear_usb();
    memcpy(pc_plan, defaults, sizeof(pc_plan));
    for (unsigned i = 0; i < 2; ++i) {
        if (radios[i].custom_profile) radios[i].restore_profile = true;
    }
    change_route();
}

void example_radio_set_ui_mode(uint8_t mode)
{
    if (mode > EXAMPLE_UI_MODE_PC) return;
    lock_controls();
    if (screen != mode) {
        bool leaving_pc = screen == EXAMPLE_UI_MODE_PC;
        if (mode == EXAMPLE_UI_MODE_PC) exiting_pc = false;
        scan_log_set_enabled(false);
        pc_mode = PC_STOPPED;
        screen = mode;
        tx_bytes = rx_bytes = dropped = 0;
        reset_stream();
        if (leaving_pc && atomic_load(&port_open)) {
            atomic_store(&usb_locked, true);
            exiting_pc = true;
            reply("RFSTATION EXIT\r\n");
        }
    }
    unlock_controls();
}

// Only LVGL writes these settings. PC sessions have independent settings.
uint8_t example_radio_get_send_recv_channel(void) { return channel; }
uint8_t example_radio_get_send_recv_radio(void) { return selected; }
uint8_t example_radio_get_dual_tx(void) { return dual_tx; }
uint8_t example_radio_get_scanner_radio(void) { return scan.radio; }
bool example_scanner_get_hold(void) { return scan.hold; }

void example_radio_get_frequency(uint8_t index, uint32_t *base_hz, uint32_t *step_hz)
{
    if (base_hz) *base_hz = index < 2 ? standalone[index].base_hz : 0;
    if (step_hz) *step_hz = index < 2 ? standalone[index].step_hz : 0;
}

uint32_t example_radio_channel_hz(uint8_t index, uint8_t ch)
{
    return index < 2 ? frequency(&standalone[index], ch) : 0;
}

uint8_t example_radio_last_channel(uint8_t index)
{
    if (index == BOTH) {
        uint8_t a = example_radio_last_channel(0), b = example_radio_last_channel(1);
        if (!standalone[0].step_hz) return b;
        if (!standalone[1].step_hz) return a;
        return a < b ? a : b;
    }
    if (index > 1 || !standalone[index].step_hz) return 0;
    uint8_t last = 0;
    while (last + 1 < CHANNELS && example_radio_channel_hz(index, last + 1)) ++last;
    return last;
}

bool example_radio_set_frequency(uint8_t index, uint32_t base_hz, uint32_t step_hz)
{
    if (index > 1 || !example_radio_available(index) ||
        !Si446x_frequencyDivider(base_hz) || step_hz > 841000000u) return false;
    lock_controls();
    // Retuning a live raw bridge could put queued bytes on a new carrier.
    bool allowed = screen == EXAMPLE_UI_MODE_HOME && !pending_len;
    if (allowed) {
        standalone[index] = (frequency_plan_t){base_hz, step_hz};
        channel = 0;
        scan.first = 0;
        scan.last = example_radio_last_channel(scan.radio);
    }
    unlock_controls();
    return allowed;
}

void example_radio_set_send_recv_channel(uint8_t ch)
{
    if (ch > example_radio_last_channel(selected)) return;
    lock_controls();
    if (channel != ch) {
        channel = ch;
        reset_stream();
    }
    unlock_controls();
}

void example_radio_set_send_recv_radio(uint8_t index)
{
    if (!example_radio_available(index)) return;
    lock_controls();
    if (selected != index) {
        selected = index;
        if (channel > example_radio_last_channel(selected)) channel = 0;
        reset_stream();
    }
    unlock_controls();
}

void example_radio_set_dual_tx(uint8_t index)
{
    if (index >= 2 || !example_radio_available(index)) return;
    lock_controls();
    if (dual_tx != index) {
        dual_tx = index;
        reset_stream();
    }
    unlock_controls();
}

void example_radio_set_scanner_radio(uint8_t index)
{
    if (index >= 2 || !example_radio_available(index)) return;
    lock_controls();
    if (scan.radio != index) {
        scan.radio = index;
        uint8_t last = example_radio_last_channel(index);
        if (scan.last > last) {
            scan.first = 0;
            scan.last = last;
        }
        change_route();
    }
    unlock_controls();
}

bool example_scanner_set_range(uint8_t first, uint8_t last, uint16_t dwell_ms)
{
    if (first > last || last > example_radio_last_channel(scan.radio) || dwell_ms < POLL_MS ||
        dwell_ms > 1000 || dwell_ms % POLL_MS) return false;
    lock_controls();
    scan.first = first;
    scan.last = last;
    scan.dwell_ms = dwell_ms;
    change_route();
    unlock_controls();
    return true;
}

void example_scanner_get_range(uint8_t *first, uint8_t *last, uint16_t *dwell_ms)
{
    *first = scan.first;
    *last = scan.last;
    *dwell_ms = scan.dwell_ms;
}

void example_scanner_set_hold(bool enabled)
{
    lock_controls();
    scan.hold = enabled;
    change_route();
    unlock_controls();
}

void radio_app_usb_disconnected(void)
{
    // TinyUSB event callback. Do not wait for the SPI task or take an LVGL lock.
    atomic_store(&port_open, false);
    atomic_store(&release_requested, true);
    atomic_store(&disconnected, true);
}

void radio_app_usb_dtr(bool open)
{
    if (atomic_exchange(&port_open, open) == open) return;
    if (open) {
        if (atomic_load(&usb_locked)) atomic_store(&release_requested, true);
        atomic_store(&announce, true);
    } else {
        atomic_store(&disconnected, true);
    }
}

void radio_app_usb_baud(uint32_t rate)
{
    // A raw radio packet can contain the READY greeting. Block both bridge
    // directions for software clients even if USB control was never selected.
    if (rate == CONTROL_BAUD) {
        atomic_store(&baud_gate, BAUD_CONTROL);
    } else {
        int expected = BAUD_CONTROL;
        atomic_compare_exchange_strong(&baud_gate, &expected, BAUD_FLUSH);
    }
}

// Queue complete records, retaining any suffix TinyUSB cannot accept yet.
static void enqueue(const void *bytes, size_t length)
{
    if (!tud_mounted() || length > sizeof(output) - queued) {
        dropped += length;
        return;
    }
    memcpy(output + queued, bytes, length);
    queued += length;
}

static void reply(const char *text)
{
    enqueue(text, strlen(text));
}

static void write_usb(void)
{
    if (!tud_mounted() || !queued) return;
    if (screen == EXAMPLE_UI_MODE_SEND_RECV && !exiting_pc && radio_app_usb_locked()) return;
    if (exiting_pc && !atomic_load(&port_open)) return;
    size_t written = tinyusb_cdcacm_write_queue(CDC_PORT, output, queued);
    if (written) {
        queued -= written;
        memmove(output, output + written, queued);
    }
    tinyusb_cdcacm_write_flush(CDC_PORT, 0);
}

static void sent(si446x_handle_t dev, void *arg)
{
    (void)arg;
    if (!pending_len || radios[sending].dev != dev) return;
    if (pending_generation == generation) {
        tx_bytes += pending_len;
        if (screen == EXAMPLE_UI_MODE_PC) reply("SENT\r\n");
    }
    pending_len = 0;
}

static void received(si446x_handle_t dev, uint8_t len, int16_t rssi, void *arg)
{
    radio_t *r = arg;
    uint8_t ch = r->tuned;
    r->tuned = NO_CHANNEL; // Re-arm after SERVICE releases the device.
    if (dirty || !receiving() || ch == NO_CHANNEL) return;
    uint8_t packet[SI446X_MAX_PACKET_LEN];
    if (!len || len > sizeof(packet) || !Si446x_read(dev, packet, len)) {
        dropped += len;
        return;
    }
    rx_bytes += len;
    if (screen == EXAMPLE_UI_MODE_PC) {
        uint8_t index = r - radios;
        char line[48 + 2 * SI446X_MAX_PACKET_LEN];
        int pos = snprintf(line, sizeof(line), "RX %u %u %d ", index, ch, rssi);
        for (uint8_t i = 0; i < len; ++i) {
            pos += snprintf(line + pos, sizeof(line) - pos, "%02X", packet[i]);
        }
        if (custom_frequency(index)) {
            pos += snprintf(line + pos, sizeof(line) - pos, " %" PRIu32, active_frequency(index, ch));
        }
        memcpy(line + pos, "\r\n", 2);
        enqueue(line, pos + 2);
    } else if (!radio_app_usb_locked()) {
        enqueue(packet, len);
    }
}

static void invalid(si446x_handle_t dev, int16_t rssi, void *arg)
{
    (void)dev;
    (void)rssi;
    ((radio_t *)arg)->tuned = NO_CHANNEL;
}

void radio_app_init(void)
{
    memcpy(standalone, defaults, sizeof(standalone));
    memcpy(pc_plan, defaults, sizeof(pc_plan));
    static const uint8_t config1[] = RADIO_CONFIGURATION_DATA_ARRAY_1;
    si446x_config_t config[2] = {
        { .spi_host = SPI2_HOST, .pin_mosi = 10, .pin_miso = 8, .pin_sclk = 9,
          .pin_cs = 7, .pin_irq = 11 },
        // U3 SDI is wired to SPI3_Q, U3 SDO to SPI3_D.
        { .spi_host = SPI3_HOST, .pin_mosi = 17, .pin_miso = 15, .pin_sclk = 16,
          .pin_cs = 14, .pin_irq = 18, .rf_config = config1, .rf_config_size = sizeof(config1) },
    };
    control = xSemaphoreCreateMutex();
    if (!control) abort();
    for (unsigned i = 0; i < 2; ++i) {
        config[i].pin_sdn = -1;
        config[i].spi_clock_speed_hz = 4000000;
        config[i].cb_rxcomplete = received;
        config[i].cb_rxinvalid = invalid;
        config[i].cb_sent = sent;
        config[i].user_data = &radios[i];
        radios[i] = (radio_t) {
            .dev = Si446x_init(&config[i]), .tuned = NO_CHANNEL, .sync = SI446X_DEFAULT_SYNC_WORD,
        };
        if (!radios[i].dev) ESP_LOGW("RFStation", "Radio %u unavailable", i);
    }
    selected = scan.radio = dual_tx = radios[0].dev ? 0 : 1;
    dirty = true;
}

static uint8_t target_channel(uint8_t index)
{
    if (scanning() && index == scan_settings()->radio) return scan_ch;
    uint8_t rx = screen == EXAMPLE_UI_MODE_PC ? pc_radio : selected;
    if (!receiving() || (rx != BOTH && rx != index)) return NO_CHANNEL;
    return screen == EXAMPLE_UI_MODE_PC ? pc_channel : channel;
}

static bool arm_receiver(uint8_t index, uint8_t ch)
{
    if (index >= 2) return false;
    uint32_t hz = active_frequency(index, ch);
    si446x_handle_t dev = radios[index].dev;
    return hz && Si446x_setFrequency(dev, hz) && Si446x_RX(dev, 0);
}

static void service_radios(void)
{
    int64_t now = esp_timer_get_time() / 1000;
    for (unsigned i = 0; i < 2; ++i) {
        radio_t *r = &radios[i];
        if (!r->dev) continue;
        bool busy = pending_len && sending == i;
        // Discard stale RX interrupts on route changes by entering RX afresh.
        if (busy || (!dirty && r->tuned != NO_CHANNEL)) {
            if (!Si446x_SERVICE(r->dev)) {
                if (busy) {
                    if (pending_generation == generation) {
                        dropped += pending_len;
                        if (screen == EXAMPLE_UI_MODE_PC) reply("ERR TX\r\n");
                    }
                    pending_len = 0;
                }
                r->tuned = NO_CHANNEL;
            }
        }
        if (pending_len && sending == i) {
            if (dirty) r->tuned = NO_CHANNEL;
            continue;
        }
        if (!dirty && !busy && now < r->retry_after) continue;
        r->retry_after = 0;
        if (r->restore_profile) {
            r->tuned = NO_CHANNEL;
            if (!Si446x_setPacketProfile(r->dev, 0, SI446X_DEFAULT_SYNC_WORD)) {
                r->retry_after = now + 500;
                continue;
            }
            r->fixed_len = 0;
            r->sync = SI446X_DEFAULT_SYNC_WORD;
            r->restore_profile = r->custom_profile = false;
        }
        uint8_t ch = target_channel(i);
        if (!dirty && r->tuned == ch && !(busy && pending_generation != generation)) continue;
        if (ch == NO_CHANNEL) {
            Si446x_sleep(r->dev);
            r->tuned = NO_CHANNEL;
        } else {
            r->tuned = arm_receiver(i, ch) ? ch : NO_CHANNEL;
            if (r->tuned == NO_CHANNEL) r->retry_after = now + 500;
        }
    }
    if (screen == EXAMPLE_UI_MODE_PC && pc_mode != PC_STOPPED) {
        for (unsigned i = 0; i < 2; ++i) {
            uint8_t ch = target_channel(i);
            if (ch != NO_CHANNEL && radios[i].tuned != ch) {
                pc_mode = PC_STOPPED;
                scan_log_set_enabled(false);
                change_route();
                reply("ERR RADIO\r\n");
                return;
            }
        }
        // Only acknowledge RX/SCAN after every requested receiver has armed.
        if (dirty) reply("OK\r\n");
    }
    dirty = false;
}

static bool send_packet(uint8_t index, uint8_t ch, const uint8_t *data, uint8_t len)
{
    radio_t *r = &radios[index];
    if (!r->dev || pending_len || !tud_mounted() || atomic_load(&disconnected)) return false;
    // The line coding callback may have run during the CDC read.
    if (screen == EXAMPLE_UI_MODE_SEND_RECV && radio_app_usb_locked()) return false;
    if (r->restore_profile) return false;
    si446x_state_t after = receiving() && r->tuned == ch ? SI446X_STATE_RX : SI446X_STATE_READY;
    uint32_t hz = active_frequency(index, ch);
    if (!hz || !Si446x_setFrequency(r->dev, hz) || atomic_load(&disconnected) ||
        (screen == EXAMPLE_UI_MODE_SEND_RECV && radio_app_usb_locked()) ||
        !Si446x_TX(r->dev, data, len, 0, after)) {
        r->tuned = NO_CHANNEL;
        return false;
    }
    pending_generation = generation;
    sending = index;
    pending_len = len;
    return true;
}

static void execute(const usb_command_t *cmd)
{
    uint8_t index = cmd->radio;
    if (cmd->type == USB_CMD_HELP) {
        reply(usb_console_help);
        return;
    }
    if (cmd->type == USB_CMD_STATUS) {
        char info[288];
        snprintf(info, sizeof(info),
                 "R0=%u R1=%u MODE=%s TX=%" PRIu32 " RX=%" PRIu32 " DROP=%" PRIu32
                 " SD=%u LOG=%u MISSED=%" PRIu32 " P0=%u/%04X P1=%u/%04X"
                 " F0=%" PRIu32 "/%" PRIu32 " F1=%" PRIu32 "/%" PRIu32 "\r\n",
                 example_radio_available(0), example_radio_available(1),
                 scanning() ? "SCAN" : receiving() ? "RX" : pending_len ? "TX" : "IDLE",
                 tx_bytes, rx_bytes, dropped, scan_log_available(), scan_log_enabled(),
                 scan_log_dropped(), radios[0].fixed_len, radios[0].sync,
                 radios[1].fixed_len, radios[1].sync,
                 pc_plan[0].base_hz, pc_plan[0].step_hz, pc_plan[1].base_hz, pc_plan[1].step_hz);
        reply(info);
        return;
    }
    if (cmd->type == USB_CMD_STOP) {
        pc_mode = PC_STOPPED;
        scan_log_set_enabled(false);
        change_route();
        reply("OK\r\n");
        return;
    }
    if (cmd->type == USB_CMD_LOG) {
        reply(scan_log_set_enabled(cmd->enabled) ? "OK\r\n" : "ERR SD\r\n");
        return;
    }
    if (!example_radio_available(index)) {
        reply("ERR RADIO\r\n");
        return;
    }
    if (pending_len) {
        reply("ERR BUSY\r\n");
        return;
    }
    switch (cmd->type) {
    case USB_CMD_FREQ:
        if (pc_mode != PC_STOPPED) {
            reply("ERR STOP FIRST\r\n");
        } else if (!Si446x_frequencyDivider(cmd->base_hz)) {
            reply("ERR FREQUENCY\r\n");
        } else if (!Si446x_setFrequency(radios[index].dev, cmd->base_hz)) {
            reply("ERR RADIO\r\n");
        } else {
            pc_plan[index] = (frequency_plan_t){cmd->base_hz, cmd->step_hz};
            Si446x_sleep(radios[index].dev);
            reply("OK\r\n");
        }
        break;
    case USB_CMD_SCAN:
        for (unsigned ch = cmd->first; ch <= cmd->last; ++ch) {
            if (!active_frequency(index, ch)) {
                reply("ERR FREQUENCY\r\n");
                return;
            }
        }
        pc_scan = (scan_config_t){index, cmd->first, cmd->last, cmd->dwell_ms, cmd->hold};
        pc_mode = PC_SCAN;
        change_route();
        service_radios();
        break;
    case USB_CMD_RX:
        if (((index == BOTH || index == 0) && !active_frequency(0, cmd->channel)) ||
            ((index == BOTH || index == 1) && !active_frequency(1, cmd->channel))) {
            reply("ERR FREQUENCY\r\n");
            break;
        }
        pc_radio = index;
        pc_channel = cmd->channel;
        pc_mode = PC_RX;
        change_route();
        service_radios();
        break;
    case USB_CMD_TX:
        if (!active_frequency(index, cmd->channel)) {
            reply("ERR FREQUENCY\r\n");
        } else if (pc_mode != PC_STOPPED && (pc_mode != PC_RX || target_channel(index) != cmd->channel ||
                                      radios[index].tuned != cmd->channel)) {
            reply("ERR STOP FIRST\r\n");
        } else if (radios[index].fixed_len && cmd->len != radios[index].fixed_len) {
            reply("ERR LENGTH\r\n");
        } else {
            reply(send_packet(index, cmd->channel, cmd->data, cmd->len) ?
                  "OK TX\r\n" : "ERR TX\r\n");
        }
        break;
    case USB_CMD_PROFILE: {
        if (pc_mode != PC_STOPPED) {
            reply("ERR STOP FIRST\r\n");
            break;
        }
        radio_t *r = &radios[index];
        r->custom_profile = true;
        if (Si446x_setPacketProfile(r->dev, cmd->fixed_len, cmd->sync_word)) {
            r->restore_profile = false;
            r->fixed_len = cmd->fixed_len;
            r->sync = cmd->sync_word;
            reply("OK\r\n");
        } else {
            reply("ERR PROFILE\r\n");
        }
        break;
    }
    default:
        reply("ERR COMMAND\r\n");
    }
}

static void service_usb(void)
{
    if (!tud_mounted()) return;
    if (screen == EXAMPLE_UI_MODE_PC) {
        // Let passive PC tools identify this mode before writing anything.
        // Repeating covers drivers that flush buffered input when opening.
        if (atomic_exchange(&announce, false)) {
            awaiting_command = true;
            next_greeting = 0;
        }
        int64_t now = esp_timer_get_time() / 1000;
        if (awaiting_command && atomic_load(&port_open) && now >= next_greeting) {
            atomic_store(&usb_locked, true);
            reply("RFSTATION READY\r\n");
            next_greeting = now + 500;
        }
        // Stop at a line boundary so the next command sees the applied route.
        // Leave unread bytes in TinyUSB for backpressure while output is full.
        if (sizeof(output) - queued < 384) return;
        usb_command_t cmd;
        for (size_t i = 0; i < sizeof(parser.line); ++i) {
            uint8_t byte;
            size_t n = 0;
            if (tinyusb_cdcacm_read(CDC_PORT, &byte, 1, &n) != ESP_OK || !n) break;
            int result = usb_console_feed(&parser, byte, &cmd);
            if (result != 0) awaiting_command = false;
            if (result == 1) {
                if (atomic_load(&port_open)) atomic_store(&usb_locked, true);
                execute(&cmd);
            }
            if (result < 0) reply("ERR COMMAND\r\n");
            if (result != 0) break;
        }
    } else if (screen == EXAMPLE_UI_MODE_SEND_RECV && !radio_app_usb_locked()) {
        if (pending_len) return;
        uint8_t index = tx_radio();
        uint8_t data[SI446X_MAX_PACKET_LEN];
        size_t n = 0;
        // The next poll resumes draining even if there is no new OUT interrupt.
        if (tinyusb_cdcacm_read(CDC_PORT, data, sizeof(data), &n) == ESP_OK && n &&
            (radios[index].tuned != channel || !send_packet(index, channel, data, n))) {
            dropped += n;
        }
    } else if (screen == EXAMPLE_UI_MODE_SEND_RECV) {
        clear_usb(); // Also purge queued radio data, preserving an in-flight EXIT.
    } else {
        // No command or payload may cross from an inactive screen into TX.
        tud_cdc_n_read_flush(CDC_PORT);
    }
}

static bool take_sample(int64_t now, uint8_t *out_channel, int16_t *out_rssi)
{
    const scan_config_t *settings = scan_settings();
    radio_t *r = &radios[settings->radio];
    if (r->tuned != scan_ch) return false;
    if (!dwell_end) {
        dwell_end = now + settings->dwell_ms;
        next_sample = now + POLL_MS;
    }
    if (now < next_sample) return false;
    int16_t rssi = Si446x_getRSSI(r->dev);
    next_sample = now + POLL_MS;
    if (rssi > peak) peak = rssi;
    if (now < dwell_end) return false;

    *out_channel = scan_ch;
    *out_rssi = peak;
    if (!settings->hold || peak > samples[scan_ch]) samples[scan_ch] = peak;
    uint32_t hz = active_frequency(settings->radio, scan_ch);
    if (peak != SI446X_RSSI_INVALID) scan_log_sample(sweep, settings->radio, scan_ch, peak, hz);
    if (screen == EXAMPLE_UI_MODE_PC) {
        char line[96];
        int n = snprintf(line, sizeof(line), "SCAN %" PRIu32 " %u %u %d %d",
                         sweep, settings->radio, scan_ch, peak, samples[scan_ch]);
        if (custom_frequency(settings->radio)) {
            n += snprintf(line + n, sizeof(line) - n, " %" PRIu32, hz);
        }
        memcpy(line + n, "\r\n", 3);
        reply(line);
    }
    if (scan_ch == settings->last) {
        scan_ch = settings->first;
        ++sweep;
    } else {
        ++scan_ch;
    }
    peak = SI446X_RSSI_INVALID;
    // Tune immediately so the next poll samples the new channel after settling.
    if (r->tuned != scan_ch) {
        r->tuned = arm_receiver(settings->radio, scan_ch) ? scan_ch : NO_CHANNEL;
    }
    dwell_end = r->tuned == scan_ch ? now + settings->dwell_ms : 0;
    return true;
}

static void radio_app_poll(void)
{
    uint8_t ch = 0;
    int16_t rssi = SI446X_RSSI_INVALID;
    bool chart = false;
    lock_controls();
    // Never release the interlock from a TinyUSB callback. Discard all bytes
    // from the old session under the same mutex used by the transmit path.
    int expected = BAUD_FLUSH;
    if (atomic_compare_exchange_strong(&baud_gate, &expected, BAUD_NORMAL) &&
        screen == EXAMPLE_UI_MODE_SEND_RECV) clear_usb();
    bool release = atomic_exchange(&release_requested, false);
    if (atomic_exchange(&disconnected, false) || release) {
        exiting_pc = false;
        if (release) atomic_store(&usb_locked, false);
        if (screen == EXAMPLE_UI_MODE_PC) {
            pc_mode = PC_STOPPED;
            scan_log_set_enabled(false);
        }
        if (screen == EXAMPLE_UI_MODE_SCANNER) clear_usb();
        else reset_stream();
    }
    service_radios();
    service_usb();
    int64_t now = esp_timer_get_time() / 1000;
    if (scanning() && !dirty) chart = take_sample(now, &ch, &rssi);
    bool status = screen == EXAMPLE_UI_MODE_SEND_RECV && now >= next_status;
    if (status) {
        radio_t *r = &radios[tx_radio()];
        if (r->tuned == channel && !pending_len) rssi = Si446x_getRSSI(r->dev);
        next_status = now + 120;
    }
    write_usb();
    chart = chart && screen == EXAMPLE_UI_MODE_SCANNER;
    uint32_t snapshot = generation;
    unlock_controls();

    if (chart || status) {
        // UI callbacks can change the route while this task waits to render.
        // They are serialized by the same LVGL lock, so recheck after taking it.
        radio_app_ui_lock();
        if (snapshot == generation) {
            if (chart) example_lvgl_radio_scanner_update(samples, CHANNELS, ch, rssi, sweep);
            if (status) example_lvgl_send_recv_update(channel, rssi, tx_bytes, rx_bytes,
                                                       tud_mounted(), dropped);
        }
        radio_app_ui_unlock();
    }
}

void radio_app_task(void *arg)
{
    (void)arg;
    for (;;) {
        radio_app_poll();
        vTaskDelay(pdMS_TO_TICKS(POLL_MS));
    }
}
