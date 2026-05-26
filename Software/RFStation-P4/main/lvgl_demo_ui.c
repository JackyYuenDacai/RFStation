/*
 * SPDX-FileCopyrightText: 2021-2024 Espressif Systems (Shanghai) CO LTD
 *
 * SPDX-License-Identifier: CC0-1.0
 */

#include <stdint.h>
#include <stdio.h>
#include <stdbool.h>
#include "lvgl.h"

extern void example_radio_set_ui_mode(uint8_t mode);
extern void example_radio_set_send_recv_channel(uint8_t channel);
extern uint8_t example_radio_get_send_recv_channel(void);
extern void example_radio_set_scanner_radio(uint8_t sel);
extern void example_radio_set_send_recv_radio(uint8_t sel);
extern uint8_t example_radio_get_scanner_radio(void);
extern uint8_t example_radio_get_send_recv_radio(void);

typedef enum {
    EXAMPLE_UI_MODE_HOME = 0,
    EXAMPLE_UI_MODE_SCANNER,
    EXAMPLE_UI_MODE_SEND_RECV,
} example_ui_mode_t;

static lv_obj_t *s_status_label;
static lv_obj_t *s_summary_label;
static lv_obj_t *s_chart;
static lv_chart_series_t *s_rssi_series;
static lv_obj_t *s_scanner_radio_btnmatrix;
static lv_obj_t *s_send_recv_channel_value_label;
static lv_obj_t *s_send_recv_rssi_label;
static lv_obj_t *s_send_recv_rssi_bar;
static lv_obj_t *s_send_recv_tx_label;
static lv_obj_t *s_send_recv_rx_label;
static lv_obj_t *s_send_recv_usb_dot;
static lv_obj_t *s_send_recv_usb_label;
static lv_obj_t *s_send_recv_radio_btnmatrix;
static example_ui_mode_t s_ui_mode;

static void example_lvgl_show_home(void);
static void example_lvgl_show_scanner(void);
static void example_lvgl_show_send_recv(void);

static void example_lvgl_prepare_root(lv_obj_t *scr)
{
    lv_obj_set_style_bg_color(scr, lv_color_hex(0x08141f), 0);
    lv_obj_set_style_bg_grad_color(scr, lv_color_hex(0x16324a), 0);
    lv_obj_set_style_bg_grad_dir(scr, LV_GRAD_DIR_VER, 0);
    lv_obj_set_style_pad_all(scr, 0, 0);
    lv_obj_clean(scr);

    s_status_label = NULL;
    s_summary_label = NULL;
    s_chart = NULL;
    s_rssi_series = NULL;
    s_send_recv_channel_value_label = NULL;
    s_send_recv_rssi_label = NULL;
    s_send_recv_rssi_bar = NULL;
    s_send_recv_tx_label = NULL;
    s_send_recv_rx_label = NULL;
    s_send_recv_usb_dot = NULL;
    s_send_recv_usb_label = NULL;
}

static lv_obj_t *example_lvgl_create_panel(lv_obj_t *scr)
{
    lv_obj_t *panel = lv_obj_create(scr);
    lv_obj_set_size(panel, 228, 308);
    lv_obj_align(panel, LV_ALIGN_CENTER, 0, 0);
    lv_obj_set_style_radius(panel, 18, 0);
    lv_obj_set_style_border_width(panel, 1, 0);
    lv_obj_set_style_border_color(panel, lv_color_hex(0x4fb3ff), 0);
    lv_obj_set_style_bg_color(panel, lv_color_hex(0x102131), 0);
    lv_obj_set_style_bg_opa(panel, LV_OPA_90, 0);
    lv_obj_set_style_pad_all(panel, 12, 0);
    /* Allow scrolling so content taller than the panel can be reached */
    lv_obj_set_scroll_dir(panel, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(panel, LV_SCROLLBAR_MODE_AUTO);
    return panel;
}

static void example_lvgl_nav_event_cb(lv_event_t *e)
{
    example_ui_mode_t target_mode = (example_ui_mode_t)(uintptr_t)lv_event_get_user_data(e);

    switch (target_mode) {
    case EXAMPLE_UI_MODE_SCANNER:
        example_lvgl_show_scanner();
        break;
    case EXAMPLE_UI_MODE_SEND_RECV:
        example_lvgl_show_send_recv();
        break;
    case EXAMPLE_UI_MODE_HOME:
    default:
        example_lvgl_show_home();
        break;
    }
}

static lv_obj_t *example_lvgl_create_mode_button(lv_obj_t *parent, const char *title,
                                                 const char *subtitle, lv_coord_t y,
                                                 example_ui_mode_t target_mode,
                                                 lv_color_t accent)
{
    lv_obj_t *btn = lv_button_create(parent);
    lv_obj_set_size(btn, 204, 90);
    lv_obj_align(btn, LV_ALIGN_TOP_MID, 0, y);
    lv_obj_set_style_radius(btn, 16, 0);
    lv_obj_set_style_bg_color(btn, lv_color_hex(0x11293d), 0);
    lv_obj_set_style_bg_grad_color(btn, lv_color_hex(0x183b56), 0);
    lv_obj_set_style_bg_grad_dir(btn, LV_GRAD_DIR_HOR, 0);
    lv_obj_set_style_border_width(btn, 1, 0);
    lv_obj_set_style_border_color(btn, accent, 0);
    lv_obj_set_style_shadow_color(btn, accent, 0);
    lv_obj_set_style_shadow_width(btn, 14, 0);
    lv_obj_set_style_shadow_opa(btn, LV_OPA_20, 0);
    lv_obj_add_event_cb(btn, example_lvgl_nav_event_cb, LV_EVENT_CLICKED, (void *)(uintptr_t)target_mode);

    lv_obj_t *btn_title = lv_label_create(btn);
    lv_label_set_text(btn_title, title);
    lv_obj_set_style_text_color(btn_title, lv_color_hex(0xf4f8fb), 0);
    lv_obj_align(btn_title, LV_ALIGN_TOP_LEFT, 14, 10);

    lv_obj_t *btn_subtitle = lv_label_create(btn);
    lv_label_set_text(btn_subtitle, subtitle);
    lv_obj_set_width(btn_subtitle, 170);
    lv_obj_set_style_text_color(btn_subtitle, lv_color_hex(0x9fc2df), 0);
    lv_obj_align(btn_subtitle, LV_ALIGN_TOP_LEFT, 14, 34);

    return btn;
}

static void example_lvgl_create_back_button(lv_obj_t *panel)
{
    lv_obj_t *back = lv_button_create(panel);
    lv_obj_set_size(back, 72, 30);
    lv_obj_align(back, LV_ALIGN_TOP_RIGHT, 0, 0);
    lv_obj_set_style_radius(back, 14, 0);
    lv_obj_set_style_bg_color(back, lv_color_hex(0x173148), 0);
    lv_obj_set_style_border_width(back, 1, 0);
    lv_obj_set_style_border_color(back, lv_color_hex(0x4fb3ff), 0);
    lv_obj_add_event_cb(back, example_lvgl_nav_event_cb, LV_EVENT_CLICKED,
                        (void *)(uintptr_t)EXAMPLE_UI_MODE_HOME);

    lv_obj_t *label = lv_label_create(back);
    lv_label_set_text(label, "Back");
    lv_obj_center(label);
}

static void example_lvgl_send_recv_channel_event_cb(lv_event_t *e)
{
    lv_obj_t *slider = lv_event_get_target_obj(e);
    uint8_t channel = (uint8_t)lv_slider_get_value(slider);
    char channel_text[24];

    snprintf(channel_text, sizeof(channel_text), "Channel %u", channel);
    if (s_send_recv_channel_value_label != NULL) {
        lv_label_set_text(s_send_recv_channel_value_label, channel_text);
    }

    example_radio_set_send_recv_channel(channel);
}

/* Scanner radio selector: "Radio 0" / "Radio 1" */
static void example_lvgl_scanner_radio_event_cb(lv_event_t *e)
{
    lv_obj_t *btnm = lv_event_get_target_obj(e);
    uint32_t idx   = lv_btnmatrix_get_selected_btn(btnm);
    example_radio_set_scanner_radio((uint8_t)idx);
}

/* Send&Recv radio selector: "R0" / "R1" / "Div" */
static void example_lvgl_send_recv_radio_event_cb(lv_event_t *e)
{
    lv_obj_t *btnm = lv_event_get_target_obj(e);
    uint32_t idx   = lv_btnmatrix_get_selected_btn(btnm);
    example_radio_set_send_recv_radio((uint8_t)idx);
}

static void example_lvgl_radio_scanner_set_defaults(uint16_t count)
{
    for (uint16_t i = 0; i < count; i++) {
        lv_chart_set_value_by_id(s_chart, s_rssi_series, i, -130);
    }
    lv_chart_refresh(s_chart);
}

void example_lvgl_radio_scanner_update(const int16_t *values, uint16_t count,
                                       uint16_t active_channel, int16_t active_rssi,
                                       uint32_t sweep_count)
{
    if (s_ui_mode != EXAMPLE_UI_MODE_SCANNER || s_chart == NULL || s_rssi_series == NULL || values == NULL) {
        return;
    }

    /* Only update the one data point that changed. The full values[] array is used
     * solely to compute peak — no need to rewrite all 64 chart points each call. */
    if (active_channel < count) {
        lv_chart_set_value_by_id(s_chart, s_rssi_series, active_channel, active_rssi);
        lv_chart_refresh(s_chart);
    }

    int16_t max_rssi = values[0];
    uint16_t max_channel = 0;

    for (uint16_t i = 0; i < count; i++) {
        if (values[i] > max_rssi) {
            max_rssi = values[i];
            max_channel = i;
        }
    }

    char status_text[96];
    snprintf(status_text, sizeof(status_text),
             "Sweep %lu   CH %u   RSSI %d dBm",
             (unsigned long)sweep_count, active_channel, active_rssi);
    lv_label_set_text(s_status_label, status_text);

    char summary_text[96];
    snprintf(summary_text, sizeof(summary_text),
             "Peak channel %u   Peak RSSI %d dBm",
             max_channel, max_rssi);
    lv_label_set_text(s_summary_label, summary_text);
}

static void example_lvgl_show_home(void)
{
    lv_obj_t *scr = lv_screen_active();
    s_ui_mode = EXAMPLE_UI_MODE_HOME;
    example_lvgl_prepare_root(scr);

    lv_obj_t *panel = example_lvgl_create_panel(scr);

    lv_obj_t *eyebrow = lv_label_create(panel);
    lv_label_set_text(eyebrow, "RFStation P4");
    lv_obj_set_style_text_color(eyebrow, lv_color_hex(0x66e0b8), 0);
    lv_obj_align(eyebrow, LV_ALIGN_TOP_LEFT, 0, 2);

    lv_obj_t *title = lv_label_create(panel);
    lv_label_set_text(title, "Select Radio Mode");
    lv_obj_set_style_text_color(title, lv_color_hex(0xf4f8fb), 0);
    lv_obj_align_to(title, eyebrow, LV_ALIGN_OUT_BOTTOM_LEFT, 0, 8);

    example_lvgl_create_mode_button(panel, "Scanner",
                                    "View live RSSI sweep across channels 0-63.",
                                    58, EXAMPLE_UI_MODE_SCANNER, lv_color_hex(0xffb347));
    example_lvgl_create_mode_button(panel, "Send & Recv",
                                    "Open packet test mode for TX and RX workflow.",
                                    160, EXAMPLE_UI_MODE_SEND_RECV, lv_color_hex(0x66e0b8));

    lv_obj_t *footer = lv_label_create(panel);
    lv_label_set_text(footer, "Touch a card to enter the selected mode.");
    lv_obj_set_width(footer, 200);
    lv_obj_set_style_text_color(footer, lv_color_hex(0x6f8ca6), 0);
    lv_obj_align(footer, LV_ALIGN_BOTTOM_LEFT, 0, 0);
}

static void example_lvgl_show_scanner(void)
{
    lv_obj_t *scr = lv_screen_active();
    s_ui_mode = EXAMPLE_UI_MODE_SCANNER;
    example_radio_set_ui_mode(EXAMPLE_UI_MODE_SCANNER);
    example_lvgl_prepare_root(scr);

    lv_obj_t *panel = example_lvgl_create_panel(scr);
    example_lvgl_create_back_button(panel);

    lv_obj_t *title = lv_label_create(panel);
    lv_label_set_text(title, "Scanner Mode");
    lv_obj_set_style_text_color(title, lv_color_hex(0xf4f8fb), 0);
    lv_obj_align(title, LV_ALIGN_TOP_LEFT, 0, 0);

    s_status_label = lv_label_create(panel);
    lv_label_set_text(s_status_label, "Sweep 0   CH 0   RSSI -130 dBm");
    lv_obj_set_width(s_status_label, 200);
    lv_obj_set_style_text_color(s_status_label, lv_color_hex(0x9fc2df), 0);
    lv_obj_align_to(s_status_label, title, LV_ALIGN_OUT_BOTTOM_LEFT, 0, 10);

    s_summary_label = lv_label_create(panel);
    lv_label_set_text(s_summary_label, "Peak channel 0   Peak RSSI -130 dBm");
    lv_obj_set_width(s_summary_label, 200);
    lv_obj_set_style_text_color(s_summary_label, lv_color_hex(0x66e0b8), 0);
    lv_obj_align_to(s_summary_label, s_status_label, LV_ALIGN_OUT_BOTTOM_LEFT, 0, 6);

    /* Radio selector: Radio 0 / Radio 1 */
    static const char * const scanner_radio_map[] = {"Radio 0", "Radio 1", ""};
    s_scanner_radio_btnmatrix = lv_btnmatrix_create(panel);
    lv_obj_set_size(s_scanner_radio_btnmatrix, 204, 44);
    lv_obj_align_to(s_scanner_radio_btnmatrix, s_summary_label, LV_ALIGN_OUT_BOTTOM_LEFT, 0, 8);
    lv_btnmatrix_set_map(s_scanner_radio_btnmatrix, scanner_radio_map);
    lv_btnmatrix_set_btn_ctrl(s_scanner_radio_btnmatrix, 0, LV_BTNMATRIX_CTRL_CHECKABLE);
    lv_btnmatrix_set_btn_ctrl(s_scanner_radio_btnmatrix, 1, LV_BTNMATRIX_CTRL_CHECKABLE);
    lv_btnmatrix_set_one_checked(s_scanner_radio_btnmatrix, true);
    lv_btnmatrix_set_btn_ctrl(s_scanner_radio_btnmatrix, (uint16_t)example_radio_get_scanner_radio(),
                              LV_BTNMATRIX_CTRL_CHECKED);
    lv_obj_set_style_bg_color(s_scanner_radio_btnmatrix, lv_color_hex(0x0b1824), 0);
    lv_obj_set_style_border_color(s_scanner_radio_btnmatrix, lv_color_hex(0x27465e), 0);
    lv_obj_set_style_text_color(s_scanner_radio_btnmatrix, lv_color_hex(0x9fc2df), 0);
    lv_obj_set_style_bg_color(s_scanner_radio_btnmatrix, lv_color_hex(0x66e0b8), LV_PART_ITEMS | LV_STATE_CHECKED);
    lv_obj_set_style_text_color(s_scanner_radio_btnmatrix, lv_color_hex(0x0b1824), LV_PART_ITEMS | LV_STATE_CHECKED);
    lv_obj_add_event_cb(s_scanner_radio_btnmatrix, example_lvgl_scanner_radio_event_cb,
                        LV_EVENT_VALUE_CHANGED, NULL);

    s_chart = lv_chart_create(panel);
    lv_obj_set_size(s_chart, 204, 188);
    lv_obj_align_to(s_chart, s_summary_label, LV_ALIGN_OUT_BOTTOM_MID, 0, 52);
    lv_obj_set_style_radius(s_chart, 10, 0);
    lv_obj_set_style_border_width(s_chart, 1, 0);
    lv_obj_set_style_border_color(s_chart, lv_color_hex(0x27465e), 0);
    lv_obj_set_style_bg_color(s_chart, lv_color_hex(0x0b1824), 0);
    lv_obj_set_style_line_color(s_chart, lv_color_hex(0x1d3446), LV_PART_MAIN);
    lv_obj_set_style_line_width(s_chart, 1, LV_PART_MAIN);
    lv_chart_set_type(s_chart, LV_CHART_TYPE_LINE);
    lv_chart_set_point_count(s_chart, 64);
    lv_chart_set_div_line_count(s_chart, 5, 8);
    lv_chart_set_range(s_chart, LV_CHART_AXIS_PRIMARY_Y, -130, -20);
    s_rssi_series = lv_chart_add_series(s_chart, lv_color_hex(0xffb347), LV_CHART_AXIS_PRIMARY_Y);
    example_lvgl_radio_scanner_set_defaults(64);

    lv_obj_t *hint = lv_label_create(panel);
    lv_label_set_text(hint, "Channel 0-63   Refresh on every sampled channel");
    lv_obj_set_width(hint, 200);
    lv_obj_set_style_text_color(hint, lv_color_hex(0x6f8ca6), 0);
    lv_obj_align_to(hint, s_chart, LV_ALIGN_OUT_BOTTOM_LEFT, 0, 8);
}

void example_lvgl_send_recv_update(uint16_t channel, int16_t rssi,
                                   uint32_t tx_bytes, uint32_t rx_bytes,
                                   bool usb_ok)
{
    if (s_ui_mode != EXAMPLE_UI_MODE_SEND_RECV) {
        return;
    }

    /* Channel label */
    if (s_send_recv_channel_value_label != NULL) {
        char ch_text[16];
        snprintf(ch_text, sizeof(ch_text), "CH %u", channel);
        lv_label_set_text(s_send_recv_channel_value_label, ch_text);
    }

    /* RSSI label with dynamic colour: green >= -70, yellow >= -85, red < -85 */
    if (s_send_recv_rssi_label != NULL) {
        char rssi_text[20];
        snprintf(rssi_text, sizeof(rssi_text), "%d dBm", rssi);
        lv_label_set_text(s_send_recv_rssi_label, rssi_text);
        lv_color_t rssi_color;
        if (rssi >= -70) {
            rssi_color = lv_color_hex(0x66e0b8);
        } else if (rssi >= -85) {
            rssi_color = lv_color_hex(0xffb347);
        } else {
            rssi_color = lv_color_hex(0xff5555);
        }
        lv_obj_set_style_text_color(s_send_recv_rssi_label, rssi_color, 0);
    }

    /* RSSI bar */
    if (s_send_recv_rssi_bar != NULL) {
        lv_bar_set_value(s_send_recv_rssi_bar, rssi, LV_ANIM_OFF);
    }

    /* TX / RX byte counters */
    if (s_send_recv_tx_label != NULL) {
        char tx_text[32];
        if (tx_bytes < 1024u) {
            snprintf(tx_text, sizeof(tx_text), LV_SYMBOL_UP "  TX   %lu B", (unsigned long)tx_bytes);
        } else {
            snprintf(tx_text, sizeof(tx_text), LV_SYMBOL_UP "  TX   %.1f kB", tx_bytes / 1024.0f);
        }
        lv_label_set_text(s_send_recv_tx_label, tx_text);
    }
    if (s_send_recv_rx_label != NULL) {
        char rx_text[32];
        if (rx_bytes < 1024u) {
            snprintf(rx_text, sizeof(rx_text), LV_SYMBOL_DOWN "  RX   %lu B", (unsigned long)rx_bytes);
        } else {
            snprintf(rx_text, sizeof(rx_text), LV_SYMBOL_DOWN "  RX   %.1f kB", rx_bytes / 1024.0f);
        }
        lv_label_set_text(s_send_recv_rx_label, rx_text);
    }

    /* USB status dot + text */
    if (s_send_recv_usb_dot != NULL) {
        lv_obj_set_style_bg_color(s_send_recv_usb_dot,
                                  usb_ok ? lv_color_hex(0x66e0b8) : lv_color_hex(0xff5555), 0);
    }
    if (s_send_recv_usb_label != NULL) {
        lv_label_set_text(s_send_recv_usb_label, usb_ok ? "USB Connected" : "USB No Link");
        lv_obj_set_style_text_color(s_send_recv_usb_label,
                                    usb_ok ? lv_color_hex(0x66e0b8) : lv_color_hex(0xff5555), 0);
    }
}

static void example_lvgl_show_send_recv(void)
{
    lv_obj_t *scr = lv_screen_active();
    s_ui_mode = EXAMPLE_UI_MODE_SEND_RECV;
    example_radio_set_ui_mode(EXAMPLE_UI_MODE_SEND_RECV);
    example_lvgl_prepare_root(scr);

    lv_obj_t *panel = example_lvgl_create_panel(scr);
    example_lvgl_create_back_button(panel);

    /* ---- Title ---- */
    lv_obj_t *title = lv_label_create(panel);
    lv_label_set_text(title, "Send & Recv");
    lv_obj_set_style_text_color(title, lv_color_hex(0xf4f8fb), 0);
    lv_obj_align(title, LV_ALIGN_TOP_LEFT, 0, 0);

    /* ---- USB status row: dot + label ---- */
    lv_obj_t *usb_row = lv_obj_create(panel);
    lv_obj_set_size(usb_row, 204, 22);
    lv_obj_align_to(usb_row, title, LV_ALIGN_OUT_BOTTOM_LEFT, 0, 6);
    lv_obj_set_style_bg_opa(usb_row, LV_OPA_0, 0);
    lv_obj_set_style_border_width(usb_row, 0, 0);
    lv_obj_set_style_pad_all(usb_row, 0, 0);
    lv_obj_clear_flag(usb_row, LV_OBJ_FLAG_SCROLLABLE);

    s_send_recv_usb_dot = lv_obj_create(usb_row);
    lv_obj_set_size(s_send_recv_usb_dot, 10, 10);
    lv_obj_align(s_send_recv_usb_dot, LV_ALIGN_LEFT_MID, 0, 0);
    lv_obj_set_style_radius(s_send_recv_usb_dot, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(s_send_recv_usb_dot, lv_color_hex(0xff5555), 0);
    lv_obj_set_style_border_width(s_send_recv_usb_dot, 0, 0);

    s_send_recv_usb_label = lv_label_create(usb_row);
    lv_label_set_text(s_send_recv_usb_label, "USB No Link");
    lv_obj_set_style_text_color(s_send_recv_usb_label, lv_color_hex(0xff5555), 0);
    lv_obj_align(s_send_recv_usb_label, LV_ALIGN_LEFT_MID, 16, 0);

    /* ---- Radio selector: R0 / R1 / Div ---- */
    static const char * const send_recv_radio_map[] = {"R0", "R1", "Div", ""};
    s_send_recv_radio_btnmatrix = lv_btnmatrix_create(panel);
    lv_obj_set_size(s_send_recv_radio_btnmatrix, 204, 44);
    lv_obj_align_to(s_send_recv_radio_btnmatrix, usb_row, LV_ALIGN_OUT_BOTTOM_LEFT, 0, 6);
    lv_btnmatrix_set_map(s_send_recv_radio_btnmatrix, send_recv_radio_map);
    for (uint8_t i = 0; i < 3; i++) {
        lv_btnmatrix_set_btn_ctrl(s_send_recv_radio_btnmatrix, i, LV_BTNMATRIX_CTRL_CHECKABLE);
    }
    lv_btnmatrix_set_one_checked(s_send_recv_radio_btnmatrix, true);
    lv_btnmatrix_set_btn_ctrl(s_send_recv_radio_btnmatrix,
                              (uint16_t)example_radio_get_send_recv_radio(),
                              LV_BTNMATRIX_CTRL_CHECKED);
    lv_obj_set_style_bg_color(s_send_recv_radio_btnmatrix, lv_color_hex(0x0b1824), 0);
    lv_obj_set_style_border_color(s_send_recv_radio_btnmatrix, lv_color_hex(0x27465e), 0);
    lv_obj_set_style_text_color(s_send_recv_radio_btnmatrix, lv_color_hex(0x9fc2df), 0);
    lv_obj_set_style_bg_color(s_send_recv_radio_btnmatrix, lv_color_hex(0x4fb3ff),
                              LV_PART_ITEMS | LV_STATE_CHECKED);
    lv_obj_set_style_text_color(s_send_recv_radio_btnmatrix, lv_color_hex(0x0b1824),
                                LV_PART_ITEMS | LV_STATE_CHECKED);
    lv_obj_add_event_cb(s_send_recv_radio_btnmatrix, example_lvgl_send_recv_radio_event_cb,
                        LV_EVENT_VALUE_CHANGED, NULL);

    /* ---- Channel card ---- */
    lv_obj_t *channel_card = lv_obj_create(panel);
    lv_obj_set_size(channel_card, 204, 76);
    lv_obj_align_to(channel_card, s_send_recv_radio_btnmatrix, LV_ALIGN_OUT_BOTTOM_MID, 0, 4);
    lv_obj_set_style_radius(channel_card, 14, 0);
    lv_obj_set_style_bg_color(channel_card, lv_color_hex(0x12283a), 0);
    lv_obj_set_style_border_width(channel_card, 1, 0);
    lv_obj_set_style_border_color(channel_card, lv_color_hex(0x66e0b8), 0);
    lv_obj_set_style_pad_all(channel_card, 8, 0);
    lv_obj_clear_flag(channel_card, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *channel_title = lv_label_create(channel_card);
    lv_label_set_text(channel_title, "Channel");
    lv_obj_set_style_text_color(channel_title, lv_color_hex(0x9fc2df), 0);
    lv_obj_align(channel_title, LV_ALIGN_TOP_LEFT, 0, 0);

    s_send_recv_channel_value_label = lv_label_create(channel_card);
    lv_label_set_text(s_send_recv_channel_value_label, "CH 0");
    lv_obj_set_style_text_color(s_send_recv_channel_value_label, lv_color_hex(0x66e0b8), 0);
    lv_obj_align(s_send_recv_channel_value_label, LV_ALIGN_TOP_RIGHT, 0, 0);

    lv_obj_t *channel_slider = lv_slider_create(channel_card);
    lv_obj_set_size(channel_slider, 186, 14);
    lv_obj_align(channel_slider, LV_ALIGN_BOTTOM_MID, 0, 0);
    lv_slider_set_range(channel_slider, 0, 63);
    lv_slider_set_value(channel_slider, example_radio_get_send_recv_channel(), LV_ANIM_OFF);
    lv_obj_add_event_cb(channel_slider, example_lvgl_send_recv_channel_event_cb,
                        LV_EVENT_VALUE_CHANGED, NULL);

    /* ---- RSSI card ---- */
    lv_obj_t *rssi_card = lv_obj_create(panel);
    lv_obj_set_size(rssi_card, 204, 68);
    lv_obj_align_to(rssi_card, channel_card, LV_ALIGN_OUT_BOTTOM_MID, 0, 6);
    lv_obj_set_style_radius(rssi_card, 14, 0);
    lv_obj_set_style_bg_color(rssi_card, lv_color_hex(0x12283a), 0);
    lv_obj_set_style_border_width(rssi_card, 1, 0);
    lv_obj_set_style_border_color(rssi_card, lv_color_hex(0xffb347), 0);
    lv_obj_set_style_pad_all(rssi_card, 8, 0);
    lv_obj_clear_flag(rssi_card, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *rssi_title = lv_label_create(rssi_card);
    lv_label_set_text(rssi_title, "Signal");
    lv_obj_set_style_text_color(rssi_title, lv_color_hex(0x9fc2df), 0);
    lv_obj_align(rssi_title, LV_ALIGN_TOP_LEFT, 0, 0);

    s_send_recv_rssi_label = lv_label_create(rssi_card);
    lv_label_set_text(s_send_recv_rssi_label, "-130 dBm");
    lv_obj_set_style_text_color(s_send_recv_rssi_label, lv_color_hex(0xff5555), 0);
    lv_obj_align(s_send_recv_rssi_label, LV_ALIGN_TOP_RIGHT, 0, 0);

    s_send_recv_rssi_bar = lv_bar_create(rssi_card);
    lv_obj_set_size(s_send_recv_rssi_bar, 186, 14);
    lv_obj_align(s_send_recv_rssi_bar, LV_ALIGN_BOTTOM_MID, 0, 0);
    lv_bar_set_range(s_send_recv_rssi_bar, -130, -30);
    lv_bar_set_value(s_send_recv_rssi_bar, -130, LV_ANIM_OFF);
    lv_obj_set_style_bg_color(s_send_recv_rssi_bar, lv_color_hex(0x1d3446), 0);
    lv_obj_set_style_bg_color(s_send_recv_rssi_bar, lv_color_hex(0xffb347), LV_PART_INDICATOR);
    lv_obj_set_style_radius(s_send_recv_rssi_bar, 6, 0);
    lv_obj_set_style_radius(s_send_recv_rssi_bar, 6, LV_PART_INDICATOR);

    /* ---- TX / RX stats card ---- */
    lv_obj_t *stats_card = lv_obj_create(panel);
    lv_obj_set_size(stats_card, 204, 62);
    lv_obj_align_to(stats_card, rssi_card, LV_ALIGN_OUT_BOTTOM_MID, 0, 8);
    lv_obj_set_style_radius(stats_card, 14, 0);
    lv_obj_set_style_bg_color(stats_card, lv_color_hex(0x12283a), 0);
    lv_obj_set_style_border_width(stats_card, 1, 0);
    lv_obj_set_style_border_color(stats_card, lv_color_hex(0x4fb3ff), 0);
    lv_obj_set_style_pad_all(stats_card, 8, 0);
    lv_obj_clear_flag(stats_card, LV_OBJ_FLAG_SCROLLABLE);

    /* TX label — top row, full width */
    s_send_recv_tx_label = lv_label_create(stats_card);
    lv_label_set_text(s_send_recv_tx_label, LV_SYMBOL_UP "  TX   0 B");
    lv_obj_set_style_text_color(s_send_recv_tx_label, lv_color_hex(0x66e0b8), 0);
    lv_obj_align(s_send_recv_tx_label, LV_ALIGN_TOP_LEFT, 0, 0);

    /* RX label — bottom row, full width */
    s_send_recv_rx_label = lv_label_create(stats_card);
    lv_label_set_text(s_send_recv_rx_label, LV_SYMBOL_DOWN "  RX   0 B");
    lv_obj_set_style_text_color(s_send_recv_rx_label, lv_color_hex(0xffb347), 0);
    lv_obj_align(s_send_recv_rx_label, LV_ALIGN_BOTTOM_LEFT, 0, 0);

    example_lvgl_send_recv_update(example_radio_get_send_recv_channel(), -130, 0, 0, false);
}

void example_lvgl_demo_ui(lv_disp_t *disp)
{
    (void)disp;
    example_lvgl_show_home();
}
