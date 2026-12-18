// Include the production loop to step its private poll function deterministically.
#include "radio_app.c"
#include <assert.h>

static struct {
    unsigned present;
    TickType_t ticks;
    bool mutex, ui_locked, log_enabled, mounted, back_before_draw;
    bool switch_rate_on_read;
    unsigned log_samples;
    uint8_t last_log_radio, last_log_channel;
    int16_t last_log_rssi;
    uint32_t last_log_hz;
    uint8_t in[512], out[8192];
    size_t unread, written, write_limit;
    uint32_t tx, rx, lost;
    unsigned scan_updates;
    int16_t chart[64];
    uint16_t last_channel;
} host;

void vTaskDelay(TickType_t ticks) { host.ticks += ticks; }
TickType_t xTaskGetTickCount(void) { return host.ticks; }
int64_t esp_timer_get_time(void) { return (int64_t)host.ticks * 1000; }
SemaphoreHandle_t xSemaphoreCreateMutex(void) { return &host.mutex; }

int xSemaphoreTake(SemaphoreHandle_t mutex, TickType_t timeout)
{
    assert(mutex == &host.mutex && !*mutex && timeout == portMAX_DELAY);
    *mutex = true;
    return pdTRUE;
}

int xSemaphoreGive(SemaphoreHandle_t mutex)
{
    assert(mutex == &host.mutex && *mutex);
    *mutex = false;
    return pdTRUE;
}

void radio_app_ui_lock(void)
{
    assert(!host.mutex && !host.ui_locked);
    if (host.back_before_draw) {
        // LVGL received Back while the worker was waiting to publish its snapshot.
        host.back_before_draw = false;
        example_radio_set_ui_mode(EXAMPLE_UI_MODE_HOME);
    }
    host.ui_locked = true;
}

void radio_app_ui_unlock(void)
{
    assert(host.ui_locked);
    host.ui_locked = false;
}

void example_lvgl_send_recv_update(uint16_t ch, int16_t rssi, uint32_t tx,
                                   uint32_t rx, bool usb_ok, uint32_t lost)
{
    (void)rssi;
    assert(host.ui_locked && ch <= 63 && usb_ok == host.mounted);
    host.tx = tx;
    host.rx = rx;
    host.lost = lost;
}

void example_lvgl_radio_scanner_update(const int16_t *values, uint16_t count, uint16_t ch,
                                      int16_t rssi, uint32_t sweeps)
{
    (void)rssi;
    (void)sweeps;
    assert(host.ui_locked && count == 64 && ch < count);
    memcpy(host.chart, values, sizeof(host.chart));
    host.last_channel = ch;
    ++host.scan_updates;
}

bool scan_log_available(void) { return true; }
bool scan_log_set_enabled(bool enabled) { host.log_enabled = enabled; return true; }
bool scan_log_enabled(void) { return host.log_enabled; }
uint32_t scan_log_dropped(void) { return 0; }

void scan_log_sample(uint32_t sweeps, uint8_t id, uint8_t ch, int16_t rssi, uint32_t hz)
{
    (void)sweeps;
    if (!host.log_enabled) return;
    ++host.log_samples;
    host.last_log_radio = id;
    host.last_log_channel = ch;
    host.last_log_rssi = rssi;
    host.last_log_hz = hz;
}

bool tud_mounted(void) { return host.mounted; }

bool tud_cdc_n_write_clear(uint8_t itf)
{
    assert(itf == TINYUSB_CDC_ACM_0);
    return true;
}

void tud_cdc_n_read_flush(uint8_t itf)
{
    assert(itf == TINYUSB_CDC_ACM_0);
    host.unread = 0;
}

esp_err_t tinyusb_cdcacm_read(tinyusb_cdcacm_itf_t itf, uint8_t *data, size_t cap, size_t *len)
{
    assert(itf == TINYUSB_CDC_ACM_0);
    *len = cap < host.unread ? cap : host.unread;
    memcpy(data, host.in, *len);
    host.unread -= *len;
    memmove(host.in, host.in + *len, host.unread);
    if (host.switch_rate_on_read) {
        host.switch_rate_on_read = false;
        radio_app_usb_baud(230400);
    }
    return ESP_OK;
}

size_t tinyusb_cdcacm_write_queue(tinyusb_cdcacm_itf_t itf, const uint8_t *data, size_t len)
{
    assert(itf == TINYUSB_CDC_ACM_0 && host.mounted);
    if (len > host.write_limit) len = host.write_limit;
    assert(host.written + len < sizeof(host.out));
    memcpy(host.out + host.written, data, len);
    host.written += len;
    host.out[host.written] = 0;
    return len;
}

esp_err_t tinyusb_cdcacm_write_flush(tinyusb_cdcacm_itf_t itf, uint32_t timeout)
{
    assert(itf == TINYUSB_CDC_ACM_0 && timeout == 0);
    return ESP_OK;
}

static struct si446x_dev_s {
    si446x_config_t cfg;
    uint8_t fixed;
    uint32_t hz;
    uint16_t sync;
    bool armed, ready, failed, fail_tune, fail_freq;
    int16_t rssi;
    unsigned delay_sent;
    uint8_t tx[1024], packet[63];
    size_t n_tx, n_rx;
} chip[2];

static void require_chip(si446x_handle_t dev)
{
    assert(dev == chip || dev == chip + 1);
    assert(host.present & (1u << (dev - chip)));
}

si446x_handle_t Si446x_init(const si446x_config_t *cfg)
{
    assert(cfg->spi_host == SPI2_HOST || cfg->spi_host == SPI3_HOST);
    unsigned i = cfg->spi_host == SPI3_HOST;
    assert(cfg->pin_mosi == (i ? 17 : 10) && cfg->pin_miso == (i ? 15 : 8));
    assert(cfg->pin_cs == (i ? 14 : 7) && cfg->pin_sclk == (i ? 16 : 9));
    if (i) assert(cfg->rf_config && cfg->rf_config_size);
    if (!(host.present & (1u << i))) return NULL;
    chip[i].cfg = *cfg;
    chip[i].sync = SI446X_DEFAULT_SYNC_WORD;
    chip[i].rssi = -60 - (int)i * 20;
    return &chip[i];
}

uint8_t Si446x_setPacketProfile(si446x_handle_t dev, uint8_t len, uint16_t sync_word)
{
    require_chip(dev);
    assert(len <= SI446X_MAX_PACKET_LEN && !dev->ready);
    dev->fixed = len;
    dev->sync = sync_word;
    dev->armed = false;
    return 1;
}

uint8_t Si446x_sleep(si446x_handle_t dev)
{
    require_chip(dev);
    assert(!dev->ready);
    dev->armed = false;
    return 1;
}

uint8_t Si446x_setFrequency(si446x_handle_t dev, uint32_t hz)
{
    require_chip(dev);
    assert(!dev->ready && Si446x_frequencyDivider(hz));
    if (dev->fail_freq) return 0;
    if (dev->hz != hz) dev->armed = false;
    dev->hz = hz;
    return 1;
}

uint8_t Si446x_RX(si446x_handle_t dev, uint8_t ch)
{
    require_chip(dev);
    assert(ch == 0 && dev->hz && !dev->ready);
    if (dev->fail_tune) return 0;
    dev->armed = true;
    return 1;
}

int16_t Si446x_getRSSI(si446x_handle_t dev)
{
    require_chip(dev);
    return dev->rssi;
}

uint8_t Si446x_TX(si446x_handle_t dev, const void *payload, uint8_t len,
                  uint8_t ch, si446x_state_t after)
{
    require_chip(dev);
    assert(ch == 0 && dev->hz && len > 0 && len <= SI446X_MAX_PACKET_LEN && !dev->ready);
    if (dev->fixed && dev->fixed != len) return 0;
    assert(dev->n_tx + len <= sizeof(dev->tx));
    memcpy(dev->tx + dev->n_tx, payload, len);
    dev->n_tx += len;
    dev->ready = true;
    dev->armed = after == SI446X_STATE_RX;
    return 1;
}

uint8_t Si446x_read(si446x_handle_t dev, void *dst, uint8_t len)
{
    require_chip(dev);
    assert(dev->n_rx && len == dev->n_rx);
    memcpy(dst, dev->packet, len);
    dev->n_rx = 0;
    return 1;
}

uint8_t Si446x_SERVICE(si446x_handle_t dev)
{
    require_chip(dev);
    if (dev->failed) {
        dev->failed = dev->ready = dev->armed = false;
        return 0;
    }
    if (dev->ready && dev->delay_sent) {
        --dev->delay_sent;
        return 1;
    }
    if (dev->ready) {
        dev->ready = false;
        dev->cfg.cb_sent(dev, dev->cfg.user_data);
    }
    if (dev->n_rx && dev->armed) {
        dev->armed = false;
        dev->cfg.cb_rxcomplete(dev, dev->n_rx, dev->rssi, dev->cfg.user_data);
        dev->n_rx = 0;
    }
    return 1;
}

static void step(unsigned n)
{
    while (n--) {
        host.ticks += 5;
        radio_app_poll();
        assert(!host.ui_locked && !host.mutex);
    }
}

static void usb_input(const void *data, size_t len)
{
    assert(host.unread + len <= sizeof(host.in));
    memcpy(host.in + host.unread, data, len);
    host.unread += len;
}

static void command(const char *line)
{
    host.written = host.out[0] = 0;
    usb_input(line, strlen(line));
    step(4);
}

static void inject(unsigned i, const char *payload)
{
    assert(chip[i].armed && !chip[i].n_rx);
    chip[i].n_rx = strlen(payload);
    assert(chip[i].n_rx <= sizeof(chip[i].packet));
    memcpy(chip[i].packet, payload, chip[i].n_rx);
}

static void test_startup(void)
{
    for (unsigned i = 0; i < 2; ++i)
        assert(example_radio_available(i) == ((host.present & (1u << i)) != 0));
    assert(example_radio_available(2) == (host.present == 3));
    assert(!example_radio_available(3));

    command("TX 0 2 AB\n");
    assert(!host.unread && !host.written && !chip[0].n_tx && !chip[1].n_tx);
    radio_app_usb_dtr(true);
    step(2);
    assert(!host.written && !radio_app_usb_locked());
    example_radio_set_ui_mode(EXAMPLE_UI_MODE_PC);
    step(1);
    assert(radio_app_usb_locked());
    assert(!strcmp((char *)host.out, "RFSTATION READY\r\n"));
    host.written = 0;
    step(100);
    assert(!strcmp((char *)host.out, "RFSTATION READY\r\n"));
    command("HELP\r\n");
    assert(strstr((char *)host.out, "PROFILE"));
    host.written = 0;
    step(110);
    assert(!host.written);
    command("TX 0 0 ");
    radio_app_usb_dtr(false);
    step(1);
    radio_app_usb_dtr(true);
    step(1);
    command("A0\n");
    assert(!chip[0].n_tx && !chip[1].n_tx);
    command("STATUS\n");
    assert(host.written);
    if (!(host.present & 1)) command("TX 0 2 AB\n");
    if (!(host.present & 2)) command("TX 1 2 AB\n");
    assert(!chip[0].n_tx && !chip[1].n_tx);
}

static void test_pc_interlock(void)
{
    // Back and immediate navigation must leave the EXIT line intact, even
    // when TinyUSB initially accepts only the first two bytes.
    host.written = 0;
    host.write_limit = 2;
    example_radio_set_ui_mode(EXAMPLE_UI_MODE_HOME);
    step(1);
    example_radio_set_ui_mode(EXAMPLE_UI_MODE_SEND_RECV);
    step(10);
    assert(!strcmp((char *)host.out, "RFSTATION EXIT\r\n"));
    host.write_limit = SIZE_MAX;
    radio_app_usb_dtr(true); // repeated DTR high is not a new session
    command("STOP\r\nTX 0 1 AA\n");
    assert(radio_app_usb_locked() && !host.unread && !host.written);
    assert(!chip[0].n_tx && !chip[1].n_tx);

    radio_app_usb_dtr(false);
    step(1);
    command("STOP\n");
    assert(radio_app_usb_locked() && !chip[0].n_tx && !chip[1].n_tx);
    usb_input("stale", 5);
    radio_app_usb_dtr(true);
    step(2);
    assert(!radio_app_usb_locked() && !host.unread && !host.written);
    assert(!chip[0].n_tx && !chip[1].n_tx);

    // A passive client that only saw READY must also be locked out. A cable
    // detach drops unsent EXIT bytes and allows a fresh host without DTR.
    example_radio_set_ui_mode(EXAMPLE_UI_MODE_PC);
    step(1);
    assert(!strcmp((char *)host.out, "RFSTATION READY\r\n"));
    example_radio_set_ui_mode(EXAMPLE_UI_MODE_HOME);
    example_radio_set_ui_mode(EXAMPLE_UI_MODE_SEND_RECV);
    command("STOP\n");
    assert(radio_app_usb_locked() && !chip[0].n_tx && !chip[1].n_tx);
    assert(!strcmp((char *)host.out, "RFSTATION EXIT\r\n"));
    example_radio_set_ui_mode(EXAMPLE_UI_MODE_PC);
    step(1);
    host.written = 0;
    example_radio_set_ui_mode(EXAMPLE_UI_MODE_HOME);
    host.mounted = false;
    radio_app_usb_disconnected();
    step(2);
    host.mounted = true;
    step(2);
    assert(!host.written && !radio_app_usb_locked());
    example_radio_set_ui_mode(EXAMPLE_UI_MODE_PC);
    step(2);
    example_radio_set_ui_mode(EXAMPLE_UI_MODE_HOME);
    step(2);
    assert(!host.written && !radio_app_usb_locked());
}

static void test_control_baud(void)
{
    example_radio_set_ui_mode(EXAMPLE_UI_MODE_SEND_RECV);
    radio_app_usb_baud(115200);
    step(2);
    host.write_limit = 0;
    inject(0, "RFSTATION READY\r\n");
    step(1);
    assert(queued && !host.written);

    // A line coding event can race an in-progress raw read. Neither that
    // command nor the pending raw greeting should reach the opposite end.
    host.write_limit = SIZE_MAX;
    host.switch_rate_on_read = true;
    command("STATUS\n");
    assert(radio_app_usb_locked() && !host.unread && !host.written && !queued);
    assert(!chip[0].n_tx);
    radio_app_usb_dtr(true);
    inject(0, "RFSTATION READY\r\n");
    command("STATUS\n");
    assert(!host.written && !chip[0].n_tx);

    // Control commands remain usable at the reserved rate. DTR reopening
    // alone cannot override the baud interlock.
    example_radio_set_ui_mode(EXAMPLE_UI_MODE_PC);
    step(1);
    assert(!strcmp((char *)host.out, "RFSTATION READY\r\n"));
    command("STATUS\n");
    assert(strstr((char *)host.out, "MODE=IDLE"));
    example_radio_set_ui_mode(EXAMPLE_UI_MODE_SEND_RECV);
    radio_app_usb_dtr(false);
    radio_app_usb_dtr(true);
    command("STOP\n");
    assert(radio_app_usb_locked() && !host.written && !chip[0].n_tx);

    usb_input("stale", 5);
    radio_app_usb_baud(115200);
    assert(radio_app_usb_locked());
    step(1);
    assert(!radio_app_usb_locked() && !host.unread && !host.written && !chip[0].n_tx);
    // Preserve the default test rig state for test_stream's raw round trip.
    radio_app_usb_dtr(false);
    example_radio_set_ui_mode(EXAMPLE_UI_MODE_HOME);
    step(1);
}

static void test_single_radio(unsigned index)
{
    assert(example_radio_get_send_recv_radio() == index);
    assert(example_radio_get_scanner_radio() == index);
    example_radio_set_ui_mode(EXAMPLE_UI_MODE_SCANNER);
    step(2);
    assert(chip[index].armed);
    example_radio_set_scanner_radio(1 - index);
    assert(example_radio_get_scanner_radio() == index);
    example_radio_set_ui_mode(EXAMPLE_UI_MODE_SEND_RECV);
    example_radio_set_send_recv_radio(1 - index);
    example_radio_set_send_recv_radio(2);
    assert(example_radio_get_send_recv_radio() == index);
    command("ABC");
    assert(chip[index].n_tx == 3 && !memcmp(chip[index].tx, "ABC", 3));
}

static void test_stream(void)
{
    example_radio_set_ui_mode(EXAMPLE_UI_MODE_SEND_RECV);
    step(2);
    assert(chip[0].armed && !chip[1].armed);
    usb_input("stale", 5);
    example_radio_set_send_recv_radio(1);
    step(2);
    assert(!chip[0].armed && chip[1].armed && chip[1].hz == 915000000);
    assert(!chip[0].n_tx && !chip[1].n_tx && !host.unread);

    // A single endpoint transfer spans multiple radio frames, including NUL bytes.
    uint8_t payload[512];
    for (size_t i = 0; i < sizeof(payload); ++i) payload[i] = (uint8_t)i;
    usb_input(payload, sizeof(payload));
    step(60);
    assert(!host.unread && !chip[0].n_tx);
    assert(chip[1].n_tx == sizeof(payload) && !memcmp(chip[1].tx, payload, sizeof(payload)));
    assert(host.tx == sizeof(payload) && host.lost == 0);

    example_radio_set_send_recv_radio(2);
    example_radio_set_send_recv_channel(42);
    step(2);
    assert(chip[0].armed && chip[1].armed && chip[0].hz == 443500000 && chip[1].hz == 925500000);
    command("TX 1 0 01\n"); // raw bytes here, never interpreted as a console command
    assert(chip[0].n_tx == 10 && !memcmp(chip[0].tx, "TX 1 0 01\n", 10));
    example_radio_set_dual_tx(1);
    command("Q");
    assert(chip[1].tx[sizeof(payload)] == 'Q' && chip[1].hz == 925500000);

    // Simulate a busy USB host, followed by writes that accept only two bytes.
    host.write_limit = 0;
    inject(0, "abc");
    inject(1, "def"); // weaker R1 packet must also be forwarded
    step(2);
    assert(host.written == 0 && chip[0].armed && chip[1].armed);
    host.write_limit = 2;
    step(30);
    assert(host.written == 6 && !memcmp(host.out, "abcdef", 6));
    assert(host.rx == 6 && !host.lost);
    host.write_limit = SIZE_MAX;

    // The hardware rejects a pending frame. Only acknowledged TX bytes count.
    uint32_t counted = host.tx;
    usb_input("N", 1);
    step(1);
    assert(chip[1].ready);
    chip[1].failed = true;
    step(30);
    assert(host.tx == counted && host.lost == 1 && chip[1].armed);

    // Leave immediately with unread CDC input and one TX awaiting confirmation.
    chip[1].delay_sent = 2;
    usb_input(payload, sizeof(payload));
    step(1);
    assert(chip[1].ready);
    size_t submitted = chip[1].n_tx;
    example_radio_set_ui_mode(EXAMPLE_UI_MODE_HOME);
    command("TX 1 0 00\r\n");
    assert(!host.unread && !host.written && chip[1].n_tx == submitted);
    assert(!chip[0].armed && !chip[1].armed);
}

static void next_chart(void)
{
    unsigned prev = host.scan_updates;
    for (unsigned i = 0; i < 10 && host.scan_updates == prev; ++i) step(1);
    assert(host.scan_updates == prev + 1);
}

static void test_scanner(void)
{
    assert(!example_scanner_set_range(0, 64, 5));
    assert(!example_scanner_set_range(8, 7, 5));
    assert(!example_scanner_set_range(0, 63, 6));
    assert(example_scanner_set_range(9, 10, 10));
    example_scanner_set_hold(true);
    example_radio_set_ui_mode(EXAMPLE_UI_MODE_SCANNER);
    scan_log_set_enabled(true);
    next_chart();
    assert(host.last_channel == 9 && host.chart[9] == -60);
    assert(host.chart[10] == INT16_MIN);
    chip[0].rssi = -90;
    next_chart();
    assert(host.last_channel == 10 && host.chart[10] == -90);
    next_chart();
    assert(host.last_channel == 9 && host.chart[9] == -60);
    assert(host.last_log_channel == 9 && host.last_log_rssi == -90);

    example_radio_set_scanner_radio(1);
    step(1);
    assert(chip[1].armed && chip[1].hz == 917250000 && !chip[0].armed);
    next_chart();
    assert(host.last_channel == 9 && host.chart[9] == -80 && host.chart[10] == INT16_MIN);
    assert(host.last_log_radio == 1 && host.log_samples >= 4);
    example_scanner_set_hold(false);
    assert(example_scanner_set_range(63, 63, 5));
    next_chart();
    assert(host.last_channel == 63 && host.chart[9] == INT16_MIN);
    chip[1].rssi = -95;
    next_chart();
    assert(host.chart[63] == -95);
    size_t before = chip[1].n_tx;
    command("TX 1 0 FF\n");
    assert(chip[1].n_tx == before && !host.unread);
    unsigned before_back = host.scan_updates;
    host.back_before_draw = true;
    step(4);
    assert(!host.back_before_draw && host.scan_updates == before_back && !scan_log_enabled());
}

static void test_console(void)
{
    size_t before = chip[1].n_tx;
    example_radio_set_ui_mode(EXAMPLE_UI_MODE_PC);
    chip[1].fail_tune = true;
    command("RX 2 12\n");
    assert(strstr((char *)host.out, "ERR RADIO") && !strstr((char *)host.out, "OK"));
    assert(!chip[0].armed && !chip[1].armed);
    command("SCAN 1 7 8 10 0\n");
    assert(strstr((char *)host.out, "ERR RADIO") && !strstr((char *)host.out, "OK"));
    chip[1].fail_tune = false;
    command("RX 2 12\r\n");
    assert(chip[0].armed && chip[1].armed && chip[0].hz == 436000000 && chip[1].hz == 918000000);
    command("TX 1 11 00\n"); // would silently change the listening channel
    assert(strstr((char *)host.out, "ERR") && chip[1].n_tx == before && chip[1].hz == 918000000);
    inject(1, "12");
    step(3);
    assert(strstr((char *)host.out, "3132")); // packet hex
    command("STOP\n");
    assert(!chip[0].armed && !chip[1].armed);
    command("PROFILE 1 2 1234\n");
    assert(chip[1].fixed == 2 && chip[1].sync == 0x1234);
    command("TX 1 63 A0\n");
    assert(chip[1].n_tx == before);
    command("TX 1 63 A0");
    assert(chip[1].n_tx == before);
    command("B1\n");
    assert(chip[1].hz == 930750000 && chip[1].n_tx == before + 2);
    assert(strstr((char *)host.out, "SENT"));
    assert(chip[1].tx[before] == 0xA0 && chip[1].tx[before + 1] == 0xB1);

    // A partial command cannot span unplug or a round trip through Home.
    command("TX 1 8 ");
    host.mounted = false;
    radio_app_usb_disconnected();
    step(2);
    assert(chip[1].fixed == 0 && chip[1].sync == SI446X_DEFAULT_SYNC_WORD);
    host.mounted = true;
    command("1122\n");
    assert(chip[1].n_tx == before + 2);
    command("PROFILE 1 1 5678\n");
    assert(chip[1].fixed == 1 && chip[1].sync == 0x5678);
    command("TX 1 8 ");
    example_radio_set_ui_mode(EXAMPLE_UI_MODE_HOME);
    // Re-enter before even one radio task poll. The old profile must still expire.
    example_radio_set_ui_mode(EXAMPLE_UI_MODE_PC);
    step(2);
    assert(chip[1].fixed == 0 && chip[1].sync == SI446X_DEFAULT_SYNC_WORD);
    command("33\n");
    assert(chip[1].n_tx == before + 2);
    command("PROFILE 0 63 1234\n");
    example_radio_set_ui_mode(EXAMPLE_UI_MODE_HOME);
    step(2);
    assert(chip[0].fixed == 0 && chip[0].sync == SI446X_DEFAULT_SYNC_WORD);
    example_radio_set_ui_mode(EXAMPLE_UI_MODE_PC);
    command("SCAN 0 7 8 10 0\n");
    command("TX 1 8 AA\n");
    assert(strstr((char *)host.out, "ERR") && chip[1].n_tx == before + 2);
    command("LOG 1\n");
    step(5);
    assert(host.log_enabled && host.last_log_radio == 0);
    assert(host.last_log_channel == 7 || host.last_log_channel == 8);
    command("STOP\n");
    assert(!chip[0].armed && !chip[1].armed);
    example_radio_set_ui_mode(EXAMPLE_UI_MODE_HOME);
    assert(!scan_log_enabled());
}

static void test_frequency(void)
{
    uint32_t base, spacing;
    assert(!example_radio_set_frequency(2, 433920000, 0));
    assert(!example_radio_set_frequency(0, 500000000, 0));
    assert(!example_radio_set_frequency(0, 433920000, UINT32_MAX));
    assert(example_radio_set_frequency(0, 959975000, 12500));
    assert(example_radio_set_frequency(1, 315000000, 0));
    example_radio_get_frequency(0, &base, &spacing);
    assert(base == 959975000 && spacing == 12500);
    assert(example_radio_last_channel(0) == 2 && example_radio_last_channel(1) == 0);
    assert(example_radio_channel_hz(0, 2) == 960000000 && !example_radio_channel_hz(0, 3));
    example_radio_set_scanner_radio(0);
    assert(!example_scanner_set_range(0, 3, 20));
    example_radio_set_ui_mode(EXAMPLE_UI_MODE_SEND_RECV);
    example_radio_set_send_recv_radio(2);
    step(2);
    assert(chip[0].armed && chip[0].hz == 959975000 && chip[1].armed && chip[1].hz == 315000000);
    assert(!example_radio_set_frequency(1, 433920000, 0));
    assert(example_radio_last_channel(2) == 2);
    example_radio_set_send_recv_channel(1);
    step(2);
    assert(chip[0].hz == 959987500 && chip[1].hz == 315000000);
    example_radio_set_send_recv_channel(0);
    example_radio_set_ui_mode(EXAMPLE_UI_MODE_PC);
    command("STATUS\n");
    assert(strstr((char *)host.out, "F0=433000000/250000 F1=915000000/250000"));
    command("FREQ 0 868300000 0\n");
    assert(!strcmp((char *)host.out, "OK\r\n"));
    command("FREQ 1 433920000 12500\n");
    assert(!strcmp((char *)host.out, "OK\r\n"));
    command("FREQ 0 510000000 1\n");
    assert(!strcmp((char *)host.out, "ERR FREQUENCY\r\n"));
    command("RX 2 2\n");
    assert(chip[0].armed && chip[0].hz == 868300000 && chip[1].armed && chip[1].hz == 433945000);
    inject(0, "x");
    step(1);
    assert(strstr((char *)host.out, "78 868300000\r\n"));
    command("FREQ 1 915000000 0\n");
    assert(strstr((char *)host.out, "ERR STOP FIRST"));
    inject(1, "abc");
    step(2);
    assert(strstr((char *)host.out, "616263 433945000\r\n"));
    command("TX 1 2 0022\n");
    assert(chip[1].hz == 433945000 && strstr((char *)host.out, "SENT"));
    command("STOP\n");
    command("LOG 1\n");
    command("SCAN 1 1 1 5 1\n");
    assert(strstr((char *)host.out, "SCAN 0 1 1 -95 -95 433932500\r\n"));
    assert(host.last_log_hz == 433932500);
    command("STOP\n");
    // Both endpoints are valid, but the intermediate point is in the gap.
    command("FREQ 0 479000000 113000000\n");
    command("SCAN 0 0 2 5 1\n");
    assert(strstr((char *)host.out, "ERR FREQUENCY") && !chip[0].armed);
    command("RX 2 1\n");
    assert(strstr((char *)host.out, "ERR FREQUENCY") && !chip[1].armed);
    size_t before = chip[0].n_tx;
    command("FREQ 0 433920000 536870912\n");
    command("TX 0 8 AA\n"); // Would wrap to 433.92 MHz with a 32-bit intermediate.
    assert(strstr((char *)host.out, "ERR FREQUENCY") && chip[0].n_tx == before);
    chip[0].fail_freq = true;
    command("FREQ 0 915000000 0\n");
    assert(strstr((char *)host.out, "ERR RADIO"));
    command("TX 0 0 00\n");
    assert(strstr((char *)host.out, "ERR TX") && chip[0].n_tx == before);
    chip[0].fail_freq = false;
    command("STATUS\n");
    assert(strstr((char *)host.out, "F0=433920000/536870912 F1=433920000/12500"));
    command("RX 2 0\n");
    assert(chip[0].armed && chip[1].armed && chip[0].hz == 433920000 && chip[1].hz == 433920000);
    radio_app_usb_disconnected();
    step(1);
    command("STATUS\n");
    assert(strstr((char *)host.out, "F0=433000000/250000 F1=915000000/250000"));
    example_radio_set_ui_mode(EXAMPLE_UI_MODE_SEND_RECV);
    step(2);
    assert(chip[0].hz == 959975000 && chip[1].hz == 315000000);
}

int main(int argc, char **argv)
{
    assert(argc == 2 && argv[1][0] >= '0' && argv[1][0] <= '3');
    host.present = argv[1][0] - '0';
    host.mounted = true;
    host.write_limit = SIZE_MAX;
    radio_app_init();
    test_startup();
    test_pc_interlock();
    if (host.present == 1 || host.present == 2) test_single_radio(host.present - 1);
    if (host.present == 3) {
        test_control_baud();
        test_stream();
        test_scanner();
        test_console();
        test_frequency();
    }
    printf("Application: radio mask %u passed\n", host.present);
    return 0;
}
