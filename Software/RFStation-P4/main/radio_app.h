#pragma once

#include <stdbool.h>
#include <stdint.h>

typedef enum {
    EXAMPLE_UI_MODE_HOME = 0,
    EXAMPLE_UI_MODE_SCANNER,
    EXAMPLE_UI_MODE_SEND_RECV,
    EXAMPLE_UI_MODE_PC,
} example_ui_mode_t;

bool example_radio_available(uint8_t index);
// Standalone settings. Enter USB control for a separate, temporary pair of plans.
bool example_radio_set_frequency(uint8_t radio, uint32_t base_hz, uint32_t step_hz);
void example_radio_get_frequency(uint8_t radio, uint32_t *base_hz, uint32_t *step_hz);
uint32_t example_radio_channel_hz(uint8_t radio, uint8_t channel);
uint8_t example_radio_last_channel(uint8_t radio);
void example_radio_set_ui_mode(uint8_t mode);
void example_radio_set_send_recv_channel(uint8_t channel);
uint8_t example_radio_get_send_recv_channel(void);
void example_radio_set_scanner_radio(uint8_t sel);
void example_radio_set_send_recv_radio(uint8_t sel);
uint8_t example_radio_get_scanner_radio(void);
uint8_t example_radio_get_send_recv_radio(void);
void example_radio_set_dual_tx(uint8_t index);
uint8_t example_radio_get_dual_tx(void);
bool example_scanner_set_range(uint8_t first, uint8_t last, uint16_t dwell_ms);
void example_scanner_get_range(uint8_t *first, uint8_t *last, uint16_t *dwell_ms);
void example_scanner_set_hold(bool enabled);
bool example_scanner_get_hold(void);

void example_lvgl_radio_scanner_update(const int16_t *values, uint16_t count,
                                      uint16_t active_channel, int16_t active_rssi,
                                      uint32_t sweep_count);
void example_lvgl_send_recv_update(uint16_t channel, int16_t rssi,
                                   uint32_t tx_bytes, uint32_t rx_bytes,
                                   bool usb_ok, uint32_t dropped);

void radio_app_init(void);
void radio_app_usb_disconnected(void);
void radio_app_usb_dtr(bool open);
void radio_app_usb_baud(uint32_t rate);
// Reopen at a bridge rate (e.g. 115200) before switching to raw passthrough.
bool radio_app_usb_locked(void);
void radio_app_task(void *arg);
void radio_app_ui_lock(void);
void radio_app_ui_unlock(void);
