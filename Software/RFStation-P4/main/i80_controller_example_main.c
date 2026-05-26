/*
 * SPDX-FileCopyrightText: 2021-2025 Espressif Systems (Shanghai) CO LTD
 *
 * SPDX-License-Identifier: CC0-1.0
 */

#include <stdio.h>
#include <limits.h>
#include <string.h>
#include <sys/lock.h>
#include <sys/param.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "esp_timer.h"
#include "esp_err.h"
#include "esp_log.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_vendor.h"
#include "esp_lcd_panel_ops.h"
#include "esp_spiffs.h"
#include "driver/gpio.h"
#include "lvgl.h"
#include "tusb.h"
#include "tinyusb.h"
#include "tinyusb_cdc_acm.h"
#include "tinyusb_default_config.h"
#include "si446x.h"
#include "radio_config1.h"    // Radio1 WDS-generated config

/* Radio1 configuration data array (from WDS radio_config1.h) */
static const uint8_t s_radio1_config[] = RADIO_CONFIGURATION_DATA_ARRAY_1;
#include "cst816.h"

static const char *TAG = "example";

////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
//////////////////// Please update the following configuration according to your LCD spec //////////////////////////////
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
#define EXAMPLE_LCD_PIXEL_CLOCK_HZ     CONFIG_EXAMPLE_LCD_PIXEL_CLOCK_HZ

#define EXAMPLE_LCD_BK_LIGHT_ON_LEVEL  1
#define EXAMPLE_LCD_BK_LIGHT_OFF_LEVEL !EXAMPLE_LCD_BK_LIGHT_ON_LEVEL
#define EXAMPLE_PIN_NUM_RD             31  // LCD RD pin, directly active high to disable read

// Si446x Radio0 SPI pin configuration (SPI2_HOST)
#define SI446X_PIN_MOSI     10   // SPI_D  -> GPIO10
#define SI446X_PIN_MISO     8    // SPI_Q  -> GPIO8
#define SI446X_PIN_SCLK     9    // SPI_CK -> GPIO9
#define SI446X_PIN_CS       7    // SPI_CS -> GPIO7
#define SI446X_PIN_SDN      (-1) // SDN not connected
#define SI446X_PIN_IRQ      11   // nIRQ   -> GPIO11

// Si446x Radio1 SPI pin configuration (SPI3_HOST)
// Physical header: HOLD=13, CS=14, D=15, CK=16, Q=17, WP=18
#define SI446X1_PIN_MOSI    17   // D      -> GPIO15
#define SI446X1_PIN_MISO    15   // Q      -> GPIO17
#define SI446X1_PIN_SCLK    16   // CK     -> GPIO16
#define SI446X1_PIN_CS      14   // CS     -> GPIO14
#define SI446X1_PIN_SDN     (-1) // SDN not connected
#define SI446X1_PIN_IRQ     18   // HOLD   -> GPIO13 (nIRQ)
// CST816 touch pin configuration
#define CST816_PIN_SDA      51
#define CST816_PIN_SCL      50
#define CST816_PIN_RST      49
#define CST816_PIN_INT      52
#define EXAMPLE_PIN_NUM_DATA0          CONFIG_EXAMPLE_PIN_NUM_DATA0
#define EXAMPLE_PIN_NUM_DATA1          CONFIG_EXAMPLE_PIN_NUM_DATA1
#define EXAMPLE_PIN_NUM_DATA2          CONFIG_EXAMPLE_PIN_NUM_DATA2
#define EXAMPLE_PIN_NUM_DATA3          CONFIG_EXAMPLE_PIN_NUM_DATA3
#define EXAMPLE_PIN_NUM_DATA4          CONFIG_EXAMPLE_PIN_NUM_DATA4
#define EXAMPLE_PIN_NUM_DATA5          CONFIG_EXAMPLE_PIN_NUM_DATA5
#define EXAMPLE_PIN_NUM_DATA6          CONFIG_EXAMPLE_PIN_NUM_DATA6
#define EXAMPLE_PIN_NUM_DATA7          CONFIG_EXAMPLE_PIN_NUM_DATA7
#if CONFIG_EXAMPLE_LCD_I80_BUS_WIDTH > 8
#define EXAMPLE_PIN_NUM_DATA8          CONFIG_EXAMPLE_PIN_NUM_DATA8
#define EXAMPLE_PIN_NUM_DATA9          CONFIG_EXAMPLE_PIN_NUM_DATA9
#define EXAMPLE_PIN_NUM_DATA10         CONFIG_EXAMPLE_PIN_NUM_DATA10
#define EXAMPLE_PIN_NUM_DATA11         CONFIG_EXAMPLE_PIN_NUM_DATA11
#define EXAMPLE_PIN_NUM_DATA12         CONFIG_EXAMPLE_PIN_NUM_DATA12
#define EXAMPLE_PIN_NUM_DATA13         CONFIG_EXAMPLE_PIN_NUM_DATA13
#define EXAMPLE_PIN_NUM_DATA14         CONFIG_EXAMPLE_PIN_NUM_DATA14
#define EXAMPLE_PIN_NUM_DATA15         CONFIG_EXAMPLE_PIN_NUM_DATA15
#endif
#define EXAMPLE_PIN_NUM_PCLK           CONFIG_EXAMPLE_PIN_NUM_PCLK
#define EXAMPLE_PIN_NUM_CS             CONFIG_EXAMPLE_PIN_NUM_CS
#define EXAMPLE_PIN_NUM_DC             CONFIG_EXAMPLE_PIN_NUM_DC
#define EXAMPLE_PIN_NUM_RST            CONFIG_EXAMPLE_PIN_NUM_RST
#define EXAMPLE_PIN_NUM_BK_LIGHT       CONFIG_EXAMPLE_PIN_NUM_BK_LIGHT

// The pixel number in horizontal and vertical
#define EXAMPLE_LCD_H_RES              240
#define EXAMPLE_LCD_V_RES              320
// Bit number used to represent command and parameter
#if CONFIG_EXAMPLE_LCD_I80_CONTROLLER_ST7789
#define EXAMPLE_LCD_CMD_BITS           8
#define EXAMPLE_LCD_PARAM_BITS         8
#elif CONFIG_EXAMPLE_LCD_I80_CONTROLLER_NT35510
#define EXAMPLE_LCD_CMD_BITS           16
#define EXAMPLE_LCD_PARAM_BITS         16
#elif CONFIG_EXAMPLE_LCD_I80_CONTROLLER_ILI9341
#define EXAMPLE_LCD_CMD_BITS           8
#define EXAMPLE_LCD_PARAM_BITS         8
#endif

#define EXAMPLE_LVGL_TICK_PERIOD_MS    2
#define EXAMPLE_LVGL_TASK_MAX_DELAY_MS 500
#define EXAMPLE_LVGL_TASK_MIN_DELAY_MS 1000 / CONFIG_FREERTOS_HZ
#define EXAMPLE_LVGL_TASK_STACK_SIZE   (32 * 1024)
#define EXAMPLE_LVGL_TASK_PRIORITY     2
#define EXAMPLE_LVGL_DRAW_BUF_LINES    100

#define EXAMPLE_SI446X_TX_CHANNEL      0
#define EXAMPLE_SI446X_SERVICE_PERIOD_MS 10
#define EXAMPLE_SI446X_SERVICE_TASK_STACK_SIZE (4 * 1024)
#define EXAMPLE_SI446X_SERVICE_TASK_PRIORITY   3
#define EXAMPLE_SI446X_RADIO_TASK_STACK_SIZE   (6 * 1024)
#define EXAMPLE_SI446X_RADIO_TASK_PRIORITY     4
#define EXAMPLE_SEND_RECV_RSSI_PERIOD_MS       120
#define EXAMPLE_USB_CDC_RX_BUF_SIZE            128
#define EXAMPLE_USB_DESC_LEN                   (TUD_CONFIG_DESC_LEN + TUD_CDC_DESC_LEN)
#define EXAMPLE_USB_CDC_ITF                    0
#define EXAMPLE_USB_CDC_EP_NOTIF               0x81
#define EXAMPLE_USB_CDC_EP_OUT                 0x02
#define EXAMPLE_USB_CDC_EP_IN                  0x82

#define EXAMPLE_SCANNER_MIN_CHANNEL    0
#define EXAMPLE_SCANNER_MAX_CHANNEL    63
#define EXAMPLE_SCANNER_CHANNEL_COUNT  (EXAMPLE_SCANNER_MAX_CHANNEL - EXAMPLE_SCANNER_MIN_CHANNEL + 1)
#define EXAMPLE_SCANNER_SAMPLE_INTERVAL_MS 5
#define EXAMPLE_SCANNER_DWELL_TIME_MS  80

#define EXAMPLE_DMA_BURST_SIZE         64 // 16, 32, 64. Higher burst size can improve the performance when the DMA buffer comes from PSRAM

// LVGL library is not thread-safe, this example will call LVGL APIs from different tasks, so use a mutex to protect it
static _lock_t lvgl_api_lock;

typedef enum {
    EXAMPLE_RADIO_UI_MODE_SCANNER = 0,
    EXAMPLE_RADIO_UI_MODE_SEND_RECV,
} example_radio_ui_mode_t;

extern void example_lvgl_demo_ui(lv_disp_t *disp);
extern void example_lvgl_radio_scanner_update(const int16_t *values, uint16_t count,
                                              uint16_t active_channel, int16_t active_rssi,
                                              uint32_t sweep_count);
extern void example_lvgl_send_recv_update(uint16_t channel, int16_t rssi,
                                          uint32_t tx_bytes, uint32_t rx_bytes,
                                          bool usb_ok);

// CST816 touch handle (global for LVGL callback)
static cst816_handle_t s_touch_handle;

// Si446x radio handles (radio0 = primary, radio1 = diversity)
static si446x_handle_t s_radio0;
static si446x_handle_t s_radio1;
static volatile example_radio_ui_mode_t s_radio_ui_mode = EXAMPLE_RADIO_UI_MODE_SCANNER;
static volatile uint8_t s_scanner_channel = EXAMPLE_SCANNER_MIN_CHANNEL;
static int16_t s_scanner_rssi[EXAMPLE_SCANNER_CHANNEL_COUNT];
static volatile uint8_t s_send_recv_channel = EXAMPLE_SI446X_TX_CHANNEL;
static volatile int16_t s_send_recv_rssi = -130;
static volatile uint32_t s_send_recv_tx_bytes;
static volatile uint32_t s_send_recv_rx_bytes;
static volatile bool s_usb_cdc_ready;

/* Radio selection: 0=Radio0, 1=Radio1 (scanner/send_recv); 2=Diversity (send_recv only) */
static volatile uint8_t s_scanner_radio_sel   = 0;
static volatile uint8_t s_send_recv_radio_sel = 0;

static const tusb_desc_device_t s_usb_device_descriptor = {
    .bLength = sizeof(tusb_desc_device_t),
    .bDescriptorType = TUSB_DESC_DEVICE,
    .bcdUSB = 0x0200,
    .bDeviceClass = TUSB_CLASS_MISC,
    .bDeviceSubClass = MISC_SUBCLASS_COMMON,
    .bDeviceProtocol = MISC_PROTOCOL_IAD,
    .bMaxPacketSize0 = CFG_TUD_ENDPOINT0_SIZE,
    .idVendor = 0x303A,
    .idProduct = 0x4001,
    .bcdDevice = 0x0100,
    .iManufacturer = 0x01,
    .iProduct = 0x02,
    .iSerialNumber = 0x03,
    .bNumConfigurations = 0x01,
};

static const uint8_t s_usb_fs_config_descriptor[] = {
    TUD_CONFIG_DESCRIPTOR(1, 2, 0, EXAMPLE_USB_DESC_LEN, 0, 100),
    TUD_CDC_DESCRIPTOR(EXAMPLE_USB_CDC_ITF, 4, EXAMPLE_USB_CDC_EP_NOTIF, 8,
                       EXAMPLE_USB_CDC_EP_OUT, EXAMPLE_USB_CDC_EP_IN, 64),
};

static const char *s_usb_string_descriptors[] = {
    (const char[]) {0x09, 0x04},
    "RFStation",
    "RFStation P4 CDC",
    "RFSTATIONP4",
    "RF CDC",
};

static void example_usb_cdc_rx_callback(int itf, cdcacm_event_t *event);
static void example_usb_event_callback(tinyusb_event_t *event, void *arg);

static void example_usb_event_callback(tinyusb_event_t *event, void *arg)
{
    (void)arg;

    if (event == NULL) {
        return;
    }

    switch (event->id) {
    case TINYUSB_EVENT_ATTACHED:
        ESP_LOGI(TAG, "USB attached by host on rhport %u", event->rhport);
        break;
    case TINYUSB_EVENT_DETACHED:
        ESP_LOGW(TAG, "USB detached from host on rhport %u", event->rhport);
        break;
    default:
        break;
    }
}

static bool example_notify_lvgl_flush_ready(esp_lcd_panel_io_handle_t panel_io, esp_lcd_panel_io_event_data_t *edata, void *user_ctx)
{
    lv_display_t *display = (lv_display_t *)user_ctx;
    lv_display_flush_ready(display);
    return false;
}

static void example_lvgl_flush_cb(lv_display_t *display, const lv_area_t *area, uint8_t *color_map)
{
    esp_lcd_panel_handle_t panel_handle = lv_display_get_user_data(display);
    int offsetx1 = area->x1;
    int offsetx2 = area->x2;
    int offsety1 = area->y1;
    int offsety2 = area->y2;

    // because LCD is big-endian, we need to swap the RGB bytes order
    lv_draw_sw_rgb565_swap(color_map, (offsetx2 + 1 - offsetx1) * (offsety2 + 1 - offsety1));
    // copy a buffer's content to a specific area of the display
    esp_lcd_panel_draw_bitmap(panel_handle, offsetx1, offsety1, offsetx2 + 1, offsety2 + 1, color_map);
}

static void example_lvgl_touch_cb(lv_indev_t *indev, lv_indev_data_t *data)
{
    cst816_touch_t touch;
    if (cst816_read(&s_touch_handle, &touch) == ESP_OK && touch.touched) {
        data->point.x = EXAMPLE_LCD_H_RES - 1 - touch.x;
        data->point.y = touch.y;
        data->state = LV_INDEV_STATE_PRESSED;
    } else {
        data->state = LV_INDEV_STATE_RELEASED;
    }
}

static void example_increase_lvgl_tick(void *arg)
{
    /* Tell LVGL how many milliseconds has elapsed */
    lv_tick_inc(EXAMPLE_LVGL_TICK_PERIOD_MS);
}

static void example_si446x_service_task(void *arg)
{
    while (1) {
        if (s_radio0) Si446x_SERVICE(s_radio0);
        if (s_radio1) Si446x_SERVICE(s_radio1);
        vTaskDelay(pdMS_TO_TICKS(EXAMPLE_SI446X_SERVICE_PERIOD_MS));
    }
}

static void example_scanner_push_ui_update(uint16_t active_channel, int16_t active_rssi, uint32_t sweep_count)
{
    _lock_acquire(&lvgl_api_lock);
    example_lvgl_radio_scanner_update(s_scanner_rssi, EXAMPLE_SCANNER_CHANNEL_COUNT,
                                      active_channel, active_rssi, sweep_count);
    _lock_release(&lvgl_api_lock);
}

static void example_send_recv_push_ui_update(uint16_t channel, int16_t rssi)
{
    _lock_acquire(&lvgl_api_lock);
    example_lvgl_send_recv_update(channel, rssi, s_send_recv_tx_bytes, s_send_recv_rx_bytes,
                                  tud_mounted());
    _lock_release(&lvgl_api_lock);
}

static void example_usb_cdc_write_bytes(const uint8_t *data, size_t len)
{
    if (!s_usb_cdc_ready || !tud_mounted() || data == NULL || len == 0) {
        return;
    }

    tinyusb_cdcacm_write_queue(TINYUSB_CDC_ACM_0, data, len);
    tinyusb_cdcacm_write_flush(TINYUSB_CDC_ACM_0, 0);
}

static void example_usb_cdc_init(void)
{
    // ESP32-P4 USB OTG 1.1 Full-Speed peripheral uses GPIO26 (D-) and GPIO27 (D+).
    // USB Serial JTAG is disabled (CONFIG_USJ_ENABLE_USB_SERIAL_JTAG not set),
    // so there is no conflict with TinyUSB OTG on the same GPIOs.
    tinyusb_config_t tusb_cfg = TINYUSB_CONFIG_FULL_SPEED(example_usb_event_callback, NULL);
    tusb_cfg.descriptor.device = &s_usb_device_descriptor;
    tusb_cfg.descriptor.string = s_usb_string_descriptors;
    tusb_cfg.descriptor.string_count = sizeof(s_usb_string_descriptors) / sizeof(s_usb_string_descriptors[0]);
    tusb_cfg.descriptor.full_speed_config = s_usb_fs_config_descriptor;

    ESP_ERROR_CHECK(tinyusb_driver_install(&tusb_cfg));

    tinyusb_config_cdcacm_t acm_cfg = {
        .cdc_port = TINYUSB_CDC_ACM_0,
        .callback_rx = example_usb_cdc_rx_callback,
        .callback_rx_wanted_char = NULL,
        .callback_line_state_changed = NULL,
        .callback_line_coding_changed = NULL,
    };

    ESP_ERROR_CHECK(tinyusb_cdcacm_init(&acm_cfg));
    s_usb_cdc_ready = true;
    ESP_LOGI(TAG, "USB CDC ACM ready on GPIO26/27");
}

static void example_usb_cdc_rx_callback(int itf, cdcacm_event_t *event)
{
    uint8_t buffer[EXAMPLE_USB_CDC_RX_BUF_SIZE];
    size_t rx_size = 0;

    (void)event;

    if (s_radio_ui_mode != EXAMPLE_RADIO_UI_MODE_SEND_RECV) {
        return;
    }

    if (tinyusb_cdcacm_read(itf, buffer, sizeof(buffer), &rx_size) != ESP_OK || rx_size == 0) {
        return;
    }

    if (!Si446x_TX(s_radio0, buffer, (uint8_t)rx_size, s_send_recv_channel, SI446X_STATE_RX)) {
        static const char busy_msg[] = "[radio busy]\r\n";
        example_usb_cdc_write_bytes((const uint8_t *)busy_msg, sizeof(busy_msg) - 1);
    } else {
        s_send_recv_tx_bytes += rx_size;
    }
}

void example_radio_set_ui_mode(uint8_t mode)
{
    /* mode is example_ui_mode_t from lvgl_demo_ui: HOME=0, SCANNER=1, SEND_RECV=2
     * EXAMPLE_RADIO_UI_MODE_SEND_RECV=1 — do NOT compare against it here. */
    s_radio_ui_mode = (mode == 2u) /* EXAMPLE_UI_MODE_SEND_RECV */
                      ? EXAMPLE_RADIO_UI_MODE_SEND_RECV
                      : EXAMPLE_RADIO_UI_MODE_SCANNER;
    if (s_radio_ui_mode == EXAMPLE_RADIO_UI_MODE_SEND_RECV) {
        s_send_recv_tx_bytes = 0;
        s_send_recv_rx_bytes = 0;
    }
}

void example_radio_set_send_recv_channel(uint8_t channel)
{
    if (channel > EXAMPLE_SCANNER_MAX_CHANNEL) {
        channel = EXAMPLE_SCANNER_MAX_CHANNEL;
    }
    s_send_recv_channel = channel;
}

uint8_t example_radio_get_send_recv_channel(void)
{
    return s_send_recv_channel;
}

/* Radio selection setters — called from LVGL UI callbacks */
void example_radio_set_scanner_radio(uint8_t sel)
{
    if (sel > 1) sel = 1;  /* Scanner: 0=R0, 1=R1 only */
    s_scanner_radio_sel = sel;
}

void example_radio_set_send_recv_radio(uint8_t sel)
{
    if (sel > 2) sel = 2;  /* Send&Recv: 0=R0, 1=R1, 2=Diversity */
    s_send_recv_radio_sel = sel;
}

uint8_t example_radio_get_scanner_radio(void)   { return s_scanner_radio_sel; }
uint8_t example_radio_get_send_recv_radio(void) { return s_send_recv_radio_sel; }

static void example_si446x_radio_task(void *arg)
{
    const TickType_t sample_delay = pdMS_TO_TICKS(EXAMPLE_SCANNER_SAMPLE_INTERVAL_MS);
    const TickType_t send_recv_delay = pdMS_TO_TICKS(EXAMPLE_SEND_RECV_RSSI_PERIOD_MS);
    const uint32_t sample_count = EXAMPLE_SCANNER_DWELL_TIME_MS / EXAMPLE_SCANNER_SAMPLE_INTERVAL_MS;
    uint32_t sweep_count = 0;
    uint8_t active_send_recv_channel = UINT8_MAX;

    while (1) {
        if (s_radio_ui_mode == EXAMPLE_RADIO_UI_MODE_SCANNER) {
            /* Choose scanner radio based on user selection */
            si446x_handle_t scan_radio = (s_scanner_radio_sel == 1 && s_radio1) ? s_radio1 : s_radio0;
            active_send_recv_channel = UINT8_MAX;
            for (uint16_t channel = EXAMPLE_SCANNER_MIN_CHANNEL; channel <= EXAMPLE_SCANNER_MAX_CHANNEL; channel++) {
                int16_t peak_rssi = INT16_MIN;

                if (s_radio_ui_mode != EXAMPLE_RADIO_UI_MODE_SCANNER) {
                    break;
                }

                s_scanner_channel = (uint8_t)channel;
                Si446x_RX(scan_radio, (uint8_t)channel);

                for (uint32_t sample = 0; sample < sample_count; sample++) {
                    vTaskDelay(sample_delay);

                    int16_t rssi = Si446x_getRSSI(scan_radio);
                    if (rssi > peak_rssi) {
                        peak_rssi = rssi;
                    }
                }

                s_scanner_rssi[channel - EXAMPLE_SCANNER_MIN_CHANNEL] = peak_rssi;
                example_scanner_push_ui_update(channel, peak_rssi, sweep_count);
            }

            sweep_count++;
            continue;
        }

        if (active_send_recv_channel != s_send_recv_channel) {
            active_send_recv_channel = s_send_recv_channel;
            /* Arm RX on selected radio(s) */
            if (s_send_recv_radio_sel == 1 && s_radio1) {
                Si446x_RX(s_radio1, active_send_recv_channel);
            } else if (s_send_recv_radio_sel == 2) {
                /* Diversity: arm both */
                Si446x_RX(s_radio0, active_send_recv_channel);
                if (s_radio1) Si446x_RX(s_radio1, active_send_recv_channel);
            } else {
                Si446x_RX(s_radio0, active_send_recv_channel);
            }
        }

        /* Poll RSSI from active radio */
        si446x_handle_t active_radio = (s_send_recv_radio_sel == 1 && s_radio1) ? s_radio1 : s_radio0;
        s_send_recv_rssi = Si446x_getRSSI(active_radio);
        example_send_recv_push_ui_update(active_send_recv_channel, s_send_recv_rssi);
        vTaskDelay(send_recv_delay);
    }
}

/* Callback: radio0 (primary) packet received */
static void example_radio0_rxcomplete(si446x_handle_t dev, uint8_t length,
                                      int16_t rssi, void *user_data)
{
    (void)user_data;
    if (s_radio_ui_mode == EXAMPLE_RADIO_UI_MODE_SEND_RECV) {
        /* Ignore radio0 data when user selected radio1 exclusively */
        if (s_send_recv_radio_sel == 1) {
            uint8_t discard[SI446X_MAX_PACKET_LEN];
            if (length > sizeof(discard)) length = sizeof(discard);
            Si446x_read(dev, discard, length);
            Si446x_RX(dev, s_send_recv_channel);
            return;
        }
        uint8_t buffer[SI446X_MAX_PACKET_LEN];
        if (length > sizeof(buffer)) length = sizeof(buffer);
        Si446x_read(dev, buffer, length);
        s_send_recv_rssi = rssi;
        s_send_recv_rx_bytes += length;
        example_send_recv_push_ui_update(s_send_recv_channel, s_send_recv_rssi);
        example_usb_cdc_write_bytes(buffer, length);
        Si446x_RX(dev, s_send_recv_channel);
        return;
    }
    /* Scanner mode: only service radio0 if it is the selected scanner radio */
    if (s_scanner_radio_sel == 0) {
        Si446x_RX(dev, s_scanner_channel);
    }
}

/* Callback: radio0 (primary) CRC error */
static void example_radio0_rxinvalid(si446x_handle_t dev, int16_t rssi, void *user_data)
{
    (void)user_data;
    if (s_radio_ui_mode == EXAMPLE_RADIO_UI_MODE_SEND_RECV) {
        if (s_send_recv_radio_sel != 1) {
            s_send_recv_rssi = rssi;
            example_send_recv_push_ui_update(s_send_recv_channel, s_send_recv_rssi);
        }
        Si446x_RX(dev, s_send_recv_channel);
        return;
    }
    if (s_scanner_radio_sel == 0) {
        Si446x_RX(dev, s_scanner_channel);
    }
}

/* Callback: radio1 (diversity) packet received — forward to CDC as backup */
static void example_radio1_rxcomplete(si446x_handle_t dev, uint8_t length,
                                      int16_t rssi, void *user_data)
{
    (void)user_data;
    if (s_radio_ui_mode != EXAMPLE_RADIO_UI_MODE_SEND_RECV) {
        /* Scanner: service radio1 only if selected */
        if (s_scanner_radio_sel == 1) {
            Si446x_RX(dev, s_scanner_channel);
        }
        return;
    }
    /* Exclusive radio1 mode: always accept */
    if (s_send_recv_radio_sel == 1) {
        uint8_t buffer[SI446X_MAX_PACKET_LEN];
        if (length > sizeof(buffer)) length = sizeof(buffer);
        Si446x_read(dev, buffer, length);
        s_send_recv_rssi = rssi;
        s_send_recv_rx_bytes += length;
        example_send_recv_push_ui_update(s_send_recv_channel, s_send_recv_rssi);
        example_usb_cdc_write_bytes(buffer, length);
        Si446x_RX(dev, s_send_recv_channel);
        return;
    }
    /* Diversity mode: use radio1 only when RSSI is better than radio0's last */
    if (s_send_recv_radio_sel == 2 && rssi > s_send_recv_rssi) {
        uint8_t buffer[SI446X_MAX_PACKET_LEN];
        if (length > sizeof(buffer)) length = sizeof(buffer);
        Si446x_read(dev, buffer, length);
        s_send_recv_rssi = rssi;
        s_send_recv_rx_bytes += length;
        example_send_recv_push_ui_update(s_send_recv_channel, s_send_recv_rssi);
        example_usb_cdc_write_bytes(buffer, length);
    } else {
        /* Drain FIFO even if not used */
        uint8_t discard[SI446X_MAX_PACKET_LEN];
        if (length > sizeof(discard)) length = sizeof(discard);
        Si446x_read(dev, discard, length);
    }
    Si446x_RX(dev, s_send_recv_channel);
}

/* Callback: radio1 (diversity) CRC error */
static void example_radio1_rxinvalid(si446x_handle_t dev, int16_t rssi, void *user_data)
{
    (void)rssi;
    (void)user_data;
    Si446x_RX(dev, (s_radio_ui_mode == EXAMPLE_RADIO_UI_MODE_SEND_RECV)
                    ? s_send_recv_channel : s_scanner_channel);
}

static void example_lvgl_port_task(void *arg)
{
    ESP_LOGI(TAG, "Starting LVGL task");
    uint32_t time_till_next_ms = 0;
    while (1) {
        _lock_acquire(&lvgl_api_lock);
        time_till_next_ms = lv_timer_handler();
        _lock_release(&lvgl_api_lock);
        // in case of triggering a task watch dog time out
        time_till_next_ms = MAX(time_till_next_ms, EXAMPLE_LVGL_TASK_MIN_DELAY_MS);
        // in case of lvgl display not ready yet
        time_till_next_ms = MIN(time_till_next_ms, EXAMPLE_LVGL_TASK_MAX_DELAY_MS);
        vTaskDelay(pdMS_TO_TICKS(time_till_next_ms));
    }
}

#if CONFIG_EXAMPLE_LCD_IMAGE_FROM_FILE_SYSTEM
void example_init_filesystem(void)
{
    ESP_LOGI(TAG, "Initializing filesystem");
    esp_vfs_spiffs_conf_t conf = {
        .base_path = "/spiffs",
        .partition_label = "storage",
        .max_files = 5,
        .format_if_mount_failed = true
    };

    // Use settings defined above to initialize and mount SPIFFS filesystem.
    // Note: esp_vfs_spiffs_register is an all-in-one convenience function.
    esp_err_t ret = esp_vfs_spiffs_register(&conf);

    if (ret != ESP_OK) {
        if (ret == ESP_FAIL) {
            ESP_LOGE(TAG, "Failed to mount or format filesystem");
        } else if (ret == ESP_ERR_NOT_FOUND) {
            ESP_LOGE(TAG, "Failed to find SPIFFS partition");
        } else {
            ESP_LOGE(TAG, "Failed to initialize SPIFFS (%s)", esp_err_to_name(ret));
        }
        return;
    }

    size_t total = 0, used = 0;
    ret = esp_spiffs_info(conf.partition_label, &total, &used);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Failed to get SPIFFS partition information (%s). Formatting...", esp_err_to_name(ret));
        esp_spiffs_format(conf.partition_label);
        return;
    } else {
        ESP_LOGI(TAG, "Partition size: total: %zu, used: %zu", total, used);
    }
}
#endif // CONFIG_EXAMPLE_LCD_IMAGE_FROM_FILE_SYSTEM

void example_init_i80_bus(esp_lcd_panel_io_handle_t *io_handle)
{
    ESP_LOGI(TAG, "Initialize Intel 8080 bus");
    esp_lcd_i80_bus_handle_t i80_bus = NULL;
    esp_lcd_i80_bus_config_t bus_config = {
        .clk_src = LCD_CLK_SRC_DEFAULT,
        .dc_gpio_num = EXAMPLE_PIN_NUM_DC,
        .wr_gpio_num = EXAMPLE_PIN_NUM_PCLK,
        .data_gpio_nums = {
            EXAMPLE_PIN_NUM_DATA0,
            EXAMPLE_PIN_NUM_DATA1,
            EXAMPLE_PIN_NUM_DATA2,
            EXAMPLE_PIN_NUM_DATA3,
            EXAMPLE_PIN_NUM_DATA4,
            EXAMPLE_PIN_NUM_DATA5,
            EXAMPLE_PIN_NUM_DATA6,
            EXAMPLE_PIN_NUM_DATA7,
#if CONFIG_EXAMPLE_LCD_I80_BUS_WIDTH > 8
            EXAMPLE_PIN_NUM_DATA8,
            EXAMPLE_PIN_NUM_DATA9,
            EXAMPLE_PIN_NUM_DATA10,
            EXAMPLE_PIN_NUM_DATA11,
            EXAMPLE_PIN_NUM_DATA12,
            EXAMPLE_PIN_NUM_DATA13,
            EXAMPLE_PIN_NUM_DATA14,
            EXAMPLE_PIN_NUM_DATA15,
#endif
        },
        .bus_width = CONFIG_EXAMPLE_LCD_I80_BUS_WIDTH,
        .max_transfer_bytes = EXAMPLE_LCD_H_RES * 100 * sizeof(uint16_t),
        .dma_burst_size = EXAMPLE_DMA_BURST_SIZE,
    };
    ESP_ERROR_CHECK(esp_lcd_new_i80_bus(&bus_config, &i80_bus));

    esp_lcd_panel_io_i80_config_t io_config = {
        .cs_gpio_num = EXAMPLE_PIN_NUM_CS,
        .pclk_hz = EXAMPLE_LCD_PIXEL_CLOCK_HZ,
        .trans_queue_depth = 10,
        .dc_levels = {
            .dc_idle_level = 0,
            .dc_cmd_level = 0,
            .dc_dummy_level = 0,
            .dc_data_level = 1,
        },
        .lcd_cmd_bits = EXAMPLE_LCD_CMD_BITS,
        .lcd_param_bits = EXAMPLE_LCD_PARAM_BITS,
    };
    ESP_ERROR_CHECK(esp_lcd_new_panel_io_i80(i80_bus, &io_config, io_handle));
}

void example_init_lcd_panel(esp_lcd_panel_io_handle_t io_handle, esp_lcd_panel_handle_t *panel)
{
    esp_lcd_panel_handle_t panel_handle = NULL;
#if CONFIG_EXAMPLE_LCD_I80_CONTROLLER_ST7789
    ESP_LOGI(TAG, "Install LCD driver of st7789");
    esp_lcd_panel_dev_config_t panel_config = {
        .reset_gpio_num = EXAMPLE_PIN_NUM_RST,
        .rgb_ele_order = LCD_RGB_ELEMENT_ORDER_RGB,
        .bits_per_pixel = 16,
    };
    ESP_ERROR_CHECK(esp_lcd_new_panel_st7789(io_handle, &panel_config, &panel_handle));

    esp_lcd_panel_reset(panel_handle);
    esp_lcd_panel_init(panel_handle);
    // Set inversion, x/y coordinate order, x/y mirror according to your LCD module spec
    // the gap is LCD panel specific, even panels with the same driver IC, can have different gap value
    esp_lcd_panel_invert_color(panel_handle, true);
    esp_lcd_panel_set_gap(panel_handle, 0, 0);
#elif CONFIG_EXAMPLE_LCD_I80_CONTROLLER_NT35510
    ESP_LOGI(TAG, "Install LCD driver of nt35510");
    esp_lcd_panel_dev_config_t panel_config = {
        .reset_gpio_num = EXAMPLE_PIN_NUM_RST,
        .rgb_ele_order = LCD_RGB_ELEMENT_ORDER_BGR,
        .bits_per_pixel = 16,
    };
    ESP_ERROR_CHECK(esp_lcd_new_panel_nt35510(io_handle, &panel_config, &panel_handle));

    esp_lcd_panel_reset(panel_handle);
    esp_lcd_panel_init(panel_handle);
    // Set inversion, x/y coordinate order, x/y mirror according to your LCD module spec
    // the gap is LCD panel specific, even panels with the same driver IC, can have different gap value
    esp_lcd_panel_swap_xy(panel_handle, true);
    esp_lcd_panel_mirror(panel_handle, true, false);
#elif CONFIG_EXAMPLE_LCD_I80_CONTROLLER_ILI9341
    // ILI9341 is NOT a distinct driver, but a special case of ST7789
    // (essential registers are identical). A few lines further down in this code,
    // it's shown how to issue additional device-specific commands.
    ESP_LOGI(TAG, "Install LCD driver of ili9341 (st7789 compatible)");
    esp_lcd_panel_dev_config_t panel_config = {
        .reset_gpio_num = EXAMPLE_PIN_NUM_RST,
        .rgb_ele_order = LCD_RGB_ELEMENT_ORDER_BGR,
        .bits_per_pixel = 16,
    };
    ESP_ERROR_CHECK(esp_lcd_new_panel_st7789(io_handle, &panel_config, &panel_handle));

    esp_lcd_panel_reset(panel_handle);
    esp_lcd_panel_init(panel_handle);
    // Set inversion, x/y coordinate order, x/y mirror according to your LCD module spec
    // the gap is LCD panel specific, even panels with the same driver IC, can have different gap value
    esp_lcd_panel_swap_xy(panel_handle, true);
    esp_lcd_panel_invert_color(panel_handle, false);
    // ILI9341 is very similar to ST7789 and shares the same driver.
    // Anything unconventional (such as this custom gamma table) can
    // be issued here in user code and need not modify the driver.
    esp_lcd_panel_io_tx_param(io_handle, 0xF2, (uint8_t[]) {
        0
    }, 1); // 3Gamma function disable
    esp_lcd_panel_io_tx_param(io_handle, 0x26, (uint8_t[]) {
        1
    }, 1); // Gamma curve 1 selected
    esp_lcd_panel_io_tx_param(io_handle, 0xE0, (uint8_t[]) {          // Set positive gamma
        0x0F, 0x31, 0x2B, 0x0C, 0x0E, 0x08, 0x4E, 0xF1, 0x37, 0x07, 0x10, 0x03, 0x0E, 0x09, 0x00
    }, 15);
    esp_lcd_panel_io_tx_param(io_handle, 0xE1, (uint8_t[]) {          // Set negative gamma
        0x00, 0x0E, 0x14, 0x03, 0x11, 0x07, 0x31, 0xC1, 0x48, 0x08, 0x0F, 0x0C, 0x31, 0x36, 0x0F
    }, 15);
#endif
    *panel = panel_handle;
}

void app_main(void)
{
    bool radio_ready = false;

    // ---- USB CDC 优先初始化，确保 Windows 能在设备启动时完成枚举 ----
    example_usb_cdc_init();

    for (size_t i = 0; i < EXAMPLE_SCANNER_CHANNEL_COUNT; i++) {
        s_scanner_rssi[i] = -130;
    }

    // ---- Si446x Radio0 (SPI2_HOST, primary) ----
    ESP_LOGI(TAG, "=== Si446x Radio0 Init ===");
    si446x_config_t radio0_cfg = {
        .spi_host           = SPI2_HOST,
        .pin_mosi           = SI446X_PIN_MOSI,
        .pin_miso           = SI446X_PIN_MISO,
        .pin_sclk           = SI446X_PIN_SCLK,
        .pin_cs             = SI446X_PIN_CS,
        .pin_sdn            = SI446X_PIN_SDN,
        .pin_irq            = SI446X_PIN_IRQ,
        .spi_clock_speed_hz = 4000000,
        .cb_rxcomplete      = example_radio0_rxcomplete,
        .cb_rxinvalid       = example_radio0_rxinvalid,
    };
    s_radio0 = Si446x_init(&radio0_cfg);
    if (s_radio0) {
        si446x_info_t info;
        Si446x_getInfo(s_radio0, &info);
        ESP_LOGI(TAG, "Radio0 Part: 0x%04X  Rev: %d  ROM: %d", info.part, info.chipRev, info.romId);
        float temp = Si446x_adc_temperature(s_radio0);
        ESP_LOGI(TAG, "Radio0 Temp: %.1f C", temp);
        radio_ready = true;
    } else {
        ESP_LOGE(TAG, "Radio0 init FAILED");
    }

    // ---- Si446x Radio1 (SPI3_HOST, diversity) ----
    ESP_LOGI(TAG, "=== Si446x Radio1 Init ===");
    si446x_config_t radio1_cfg = {
        .spi_host           = SPI3_HOST,
        .pin_mosi           = SI446X1_PIN_MOSI,
        .pin_miso           = SI446X1_PIN_MISO,
        .pin_sclk           = SI446X1_PIN_SCLK,
        .pin_cs             = SI446X1_PIN_CS,
        .pin_sdn            = SI446X1_PIN_SDN,
        .pin_irq            = SI446X1_PIN_IRQ,
        .spi_clock_speed_hz = 4000000,
        .cb_rxcomplete      = example_radio1_rxcomplete,
        .cb_rxinvalid       = example_radio1_rxinvalid,
        .rf_config          = s_radio1_config,   // Radio1 独立配置
    };
    s_radio1 = Si446x_init(&radio1_cfg);
    if (s_radio1) {
        si446x_info_t info1;
        Si446x_getInfo(s_radio1, &info1);
        ESP_LOGI(TAG, "Radio1 Part: 0x%04X  Rev: %d  ROM: %d", info1.part, info1.chipRev, info1.romId);
        radio_ready = true;
    } else {
        ESP_LOGE(TAG, "Radio1 init FAILED (diversity disabled)");
    }

    if (radio_ready) {
        xTaskCreate(example_si446x_service_task, "si446x_svc",
                    EXAMPLE_SI446X_SERVICE_TASK_STACK_SIZE, NULL,
                    EXAMPLE_SI446X_SERVICE_TASK_PRIORITY, NULL);
    }

#if EXAMPLE_PIN_NUM_BK_LIGHT >= 0
    ESP_LOGI(TAG, "Turn off LCD backlight");
    gpio_config_t bk_gpio_config = {
        .mode = GPIO_MODE_OUTPUT,
        .pin_bit_mask = 1ULL << EXAMPLE_PIN_NUM_BK_LIGHT
    };
    ESP_ERROR_CHECK(gpio_config(&bk_gpio_config));
    gpio_set_level(EXAMPLE_PIN_NUM_BK_LIGHT, EXAMPLE_LCD_BK_LIGHT_OFF_LEVEL);
#endif // EXAMPLE_PIN_NUM_BK_LIGHT >= 0

    // Pull LCD RD pin high to disable read mode (write-only)
    ESP_LOGI(TAG, "Pull LCD RD pin high");
    gpio_config_t rd_gpio_config = {
        .mode = GPIO_MODE_OUTPUT,
        .pin_bit_mask = 1ULL << EXAMPLE_PIN_NUM_RD
    };
    ESP_ERROR_CHECK(gpio_config(&rd_gpio_config));
    gpio_set_level(EXAMPLE_PIN_NUM_RD, 1);

#if CONFIG_EXAMPLE_LCD_IMAGE_FROM_FILE_SYSTEM
    example_init_filesystem();
#endif // CONFIG_EXAMPLE_LCD_IMAGE_FROM_FILE_SYSTEM

    esp_lcd_panel_io_handle_t io_handle = NULL;
    example_init_i80_bus(&io_handle);

    esp_lcd_panel_handle_t panel_handle = NULL;
    example_init_lcd_panel(io_handle, &panel_handle);

    // Stub: user can flush pre-defined pattern to the screen before we turn on the screen or backlight

    ESP_ERROR_CHECK(esp_lcd_panel_disp_on_off(panel_handle, true));

#if EXAMPLE_PIN_NUM_BK_LIGHT >= 0
    ESP_LOGI(TAG, "Turn on LCD backlight");
    gpio_set_level(EXAMPLE_PIN_NUM_BK_LIGHT, EXAMPLE_LCD_BK_LIGHT_ON_LEVEL);
#endif // EXAMPLE_PIN_NUM_BK_LIGHT >= 0

    ESP_LOGI(TAG, "Initialize LVGL library");
    lv_init();

    // create a lvgl display
    lv_display_t *display = lv_display_create(EXAMPLE_LCD_H_RES, EXAMPLE_LCD_V_RES);

    // it's recommended to choose the size of the draw buffer(s) to be at least 1/10 screen sized
    size_t draw_buffer_sz = EXAMPLE_LCD_H_RES * EXAMPLE_LVGL_DRAW_BUF_LINES * sizeof(lv_color16_t);
    // alloc draw buffers used by LVGL
    uint32_t draw_buf_alloc_caps = 0;
#if CONFIG_EXAMPLE_LCD_I80_COLOR_IN_PSRAM
    draw_buf_alloc_caps |= MALLOC_CAP_SPIRAM;
#endif
    void *buf1 = esp_lcd_i80_alloc_draw_buffer(io_handle, draw_buffer_sz, draw_buf_alloc_caps);
    void *buf2 = esp_lcd_i80_alloc_draw_buffer(io_handle, draw_buffer_sz, draw_buf_alloc_caps);
    assert(buf1);
    assert(buf2);
    ESP_LOGI(TAG, "buf1@%p, buf2@%p", buf1, buf2);

    // initialize LVGL draw buffers
    lv_display_set_buffers(display, buf1, buf2, draw_buffer_sz, LV_DISPLAY_RENDER_MODE_PARTIAL);
    // associate the mipi panel handle to the display
    lv_display_set_user_data(display, panel_handle);
    // set color depth
    lv_display_set_color_format(display, LV_COLOR_FORMAT_RGB565);
    // set the callback which can copy the rendered image to an area of the display
    lv_display_set_flush_cb(display, example_lvgl_flush_cb);

    ESP_LOGI(TAG, "Install LVGL tick timer");
    // Tick interface for LVGL (using esp_timer to generate 2ms periodic event)
    const esp_timer_create_args_t lvgl_tick_timer_args = {
        .callback = &example_increase_lvgl_tick,
        .name = "lvgl_tick"
    };
    esp_timer_handle_t lvgl_tick_timer = NULL;
    ESP_ERROR_CHECK(esp_timer_create(&lvgl_tick_timer_args, &lvgl_tick_timer));
    ESP_ERROR_CHECK(esp_timer_start_periodic(lvgl_tick_timer, EXAMPLE_LVGL_TICK_PERIOD_MS * 1000));

    ESP_LOGI(TAG, "Register io panel event callback for LVGL flush ready notification");
    const esp_lcd_panel_io_callbacks_t cbs = {
        .on_color_trans_done = example_notify_lvgl_flush_ready,
    };
    /* Register done callback */
    ESP_ERROR_CHECK(esp_lcd_panel_io_register_event_callbacks(io_handle, &cbs, display));

    // ---- CST816 Touch Init ----
    ESP_LOGI(TAG, "Initialize CST816 touch");
    cst816_config_t touch_cfg = {
        .i2c_port = I2C_NUM_0,
        .pin_sda = CST816_PIN_SDA,
        .pin_scl = CST816_PIN_SCL,
        .pin_rst = CST816_PIN_RST,
        .pin_int = CST816_PIN_INT,
        .i2c_speed_hz = 400000,
    };
    esp_err_t touch_ret = cst816_init(&s_touch_handle, &touch_cfg);
    if (touch_ret == ESP_OK) {
        ESP_LOGI(TAG, "Register LVGL touch input device");
        lv_indev_t *indev = lv_indev_create();
        lv_indev_set_type(indev, LV_INDEV_TYPE_POINTER);
        lv_indev_set_read_cb(indev, example_lvgl_touch_cb);
    } else {
        ESP_LOGE(TAG, "CST816 init failed: %s", esp_err_to_name(touch_ret));
    }

    ESP_LOGI(TAG, "Create LVGL task");
    xTaskCreate(example_lvgl_port_task, "LVGL", EXAMPLE_LVGL_TASK_STACK_SIZE, NULL, EXAMPLE_LVGL_TASK_PRIORITY, NULL);

    ESP_LOGI(TAG, "Display LVGL animation");
    // Lock the mutex due to the LVGL APIs are not thread-safe
    _lock_acquire(&lvgl_api_lock);
    example_lvgl_demo_ui(display);
    example_lvgl_radio_scanner_update(s_scanner_rssi, EXAMPLE_SCANNER_CHANNEL_COUNT,
                                      EXAMPLE_SCANNER_MIN_CHANNEL, s_scanner_rssi[0], 0);
    example_lvgl_send_recv_update(s_send_recv_channel, s_send_recv_rssi, 0, 0, false);
    _lock_release(&lvgl_api_lock);

    if (radio_ready) {
        xTaskCreate(example_si446x_radio_task, "si446x_radio",
                    EXAMPLE_SI446X_RADIO_TASK_STACK_SIZE, NULL,
                    EXAMPLE_SI446X_RADIO_TASK_PRIORITY, NULL);
    }
}
