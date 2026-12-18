/*
 * SPDX-FileCopyrightText: 2021-2024 Espressif Systems (Shanghai) CO LTD
 *
 * SPDX-License-Identifier: CC0-1.0
 */

#include <stdint.h>
#include <stdio.h>
#include <stdbool.h>
#include <string.h>
#include "lvgl.h"
#include "radio_app.h"
#include "scan_log.h"

static lv_obj_t *s_status_label;
static lv_obj_t *s_summary_label;
static lv_obj_t *s_chart;
static lv_chart_series_t *s_rssi_series;
static lv_obj_t *s_scan_range_label;
static lv_obj_t *s_scan_first_label;
static lv_obj_t *s_scan_last_label;
static lv_obj_t *s_dwell_label;
static lv_obj_t *s_hold_label;
static lv_obj_t *s_log_label;
static lv_obj_t *s_log_status;
static uint32_t s_log_dropped;
static bool s_log_available;
static lv_obj_t *s_send_recv_radio_hint;
static lv_obj_t *s_channel_slider;
static lv_obj_t *s_bridge_frequency;
static lv_obj_t *s_dual_tx_selector;
static lv_obj_t *s_send_recv_rssi_title;
static lv_obj_t *s_send_recv_channel_value_label;
static lv_obj_t *s_send_recv_rssi_label;
static lv_obj_t *s_send_recv_rssi_bar;
static lv_obj_t *s_send_recv_tx_label;
static lv_obj_t *s_send_recv_rx_label;
static lv_obj_t *s_send_recv_drop_label;
static lv_obj_t *s_send_recv_usb_dot;
static lv_obj_t *s_send_recv_usb_label;
static example_ui_mode_t s_ui_mode;

static void example_lvgl_show_home(void);
static void example_lvgl_show_scanner(void);
static void example_lvgl_show_send_recv(void);
static void example_lvgl_show_pc(void);
static void select_tuning_radio(lv_event_t *e);
static uint8_t s_tuning_radio;

static bool any_radio_available(void)
{
    return example_radio_available(0) || example_radio_available(1);
}

/* Integer formatting preserves single-Hz requests even on builds with no float printf. */
static void format_frequency(char text[16], uint32_t hz, bool khz)
{
    uint32_t scale = khz ? 1000 : 1000000;
    snprintf(text, 16, "%lu.%0*lu", (unsigned long)(hz / scale), khz ? 3 : 6, (unsigned long)(hz % scale));
    size_t len = strlen(text);
    while (len && text[len - 1] == '0') text[--len] = '\0';
    if (len && text[len - 1] == '.') text[len - 1] = '\0';
}

static void format_mhz(char text[16], uint32_t hz)
{
    format_frequency(text, hz, false);
}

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
    s_scan_range_label = NULL;
    s_scan_first_label = NULL;
    s_scan_last_label = NULL;
    s_dwell_label = NULL;
    s_hold_label = NULL;
    s_log_label = NULL;
    s_log_status = NULL;
    s_send_recv_radio_hint = NULL;
    s_channel_slider = NULL;
    s_bridge_frequency = NULL;
    s_dual_tx_selector = NULL;
    s_send_recv_rssi_title = NULL;
    s_send_recv_channel_value_label = NULL;
    s_send_recv_rssi_label = NULL;
    s_send_recv_rssi_bar = NULL;
    s_send_recv_tx_label = NULL;
    s_send_recv_rx_label = NULL;
    s_send_recv_drop_label = NULL;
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

    if ((target_mode == EXAMPLE_UI_MODE_SCANNER || target_mode == EXAMPLE_UI_MODE_SEND_RECV) &&
        !any_radio_available()) {
        return;
    }

    switch (target_mode) {
    case EXAMPLE_UI_MODE_SCANNER:
        example_lvgl_show_scanner();
        break;
    case EXAMPLE_UI_MODE_SEND_RECV:
        example_lvgl_show_send_recv();
        break;
    case EXAMPLE_UI_MODE_PC:
        example_lvgl_show_pc();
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
    if (target_mode != EXAMPLE_UI_MODE_PC && !any_radio_available()) {
        lv_obj_add_state(btn, LV_STATE_DISABLED);
    }
    lv_obj_set_style_pad_all(btn, 0, 0);
    lv_obj_set_size(btn, 202, 61);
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
    lv_obj_align(btn_title, LV_ALIGN_TOP_LEFT, 12, 9);

    lv_obj_t *btn_subtitle = lv_label_create(btn);
    lv_label_set_text(btn_subtitle, subtitle);
    lv_obj_set_width(btn_subtitle, 176);
    lv_obj_set_style_text_color(btn_subtitle, lv_color_hex(0x9fc2df), 0);
    lv_obj_align(btn_subtitle, LV_ALIGN_TOP_LEFT, 12, 32);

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

static void example_lvgl_show_rssi(int16_t rssi)
{
    const bool valid = rssi != INT16_MIN;
    char text[20];
    if (valid) {
        snprintf(text, sizeof(text), "%d dBm", rssi);
    }
    lv_label_set_text(s_send_recv_rssi_label, valid ? text : "-- dBm");
    lv_color_t color = lv_color_hex(!valid ? 0x9fc2df :
                                    rssi >= -70 ? 0x66e0b8 :
                                    rssi >= -85 ? 0xffb347 : 0xff5555);
    lv_obj_set_style_text_color(s_send_recv_rssi_label, color, 0);
    lv_bar_set_value(s_send_recv_rssi_bar, valid ? rssi : -130, LV_ANIM_OFF);
}

static void update_bridge_channel(uint8_t channel)
{
    uint8_t selected = example_radio_get_send_recv_radio();
    char first[16], second[16];
    lv_label_set_text_fmt(s_send_recv_channel_value_label, "CH %u", channel);
    if (selected == 2) {
        format_mhz(first, example_radio_channel_hz(0, channel));
        format_mhz(second, example_radio_channel_hz(1, channel));
        lv_label_set_text_fmt(s_bridge_frequency, "R0 %s MHz\nR1 %s MHz", first, second);
    } else {
        format_mhz(first, example_radio_channel_hz(selected, channel));
        lv_label_set_text_fmt(s_bridge_frequency, "R%u %s MHz", selected, first);
    }
}

static void example_lvgl_send_recv_channel_event_cb(lv_event_t *e)
{
    int32_t channel = lv_slider_get_value(lv_event_get_target_obj(e));
    if (channel < 0 || channel > example_radio_last_channel(example_radio_get_send_recv_radio())) return;
    example_radio_set_send_recv_channel(channel);
    update_bridge_channel(channel);
    example_lvgl_show_rssi(INT16_MIN);
}

static void example_lvgl_reset_scanner(void)
{
    lv_chart_set_all_value(s_chart, s_rssi_series, LV_CHART_POINT_NONE);
    lv_label_set_text(s_status_label, "Scanning...");
    lv_label_set_text(s_summary_label, "Peak   --");
}

typedef enum {
    SCAN_DWELL, SCAN_HOLD, SCAN_LOG,
    SCAN_FIRST_DOWN, SCAN_FIRST_UP, SCAN_LAST_DOWN, SCAN_LAST_UP,
} scan_action_t;

static void update_log_status(void)
{
    s_log_available = scan_log_available();
    s_log_dropped = scan_log_dropped();
    bool enabled = scan_log_enabled();
    lv_obj_t *button = lv_obj_get_parent(s_log_label);
    lv_label_set_text(s_log_label, !s_log_available ? "No SD" : enabled ? "Log on" : "Log off");
    lv_obj_set_style_bg_color(button, lv_color_hex(enabled ? 0x116352 : 0x173148), 0);
    if (!s_log_available) {
        lv_obj_add_state(button, LV_STATE_DISABLED);
    }
    lv_label_set_text_fmt(s_log_status, "%s   %lu missed", s_log_available ? "SCAN.CSV" : "Log offline",
                          (unsigned long)s_log_dropped);
    lv_obj_set_style_text_color(s_log_status, lv_color_hex(s_log_dropped ? 0xffb347 : 0x9fc2df), 0);
}

static void update_scan_controls(void)
{
    uint8_t first, last;
    uint16_t dwell_ms;
    example_scanner_get_range(&first, &last, &dwell_ms);
    /* LVGL needs two points for a line. A single channel draws a level line. */
    lv_chart_set_point_count(s_chart, first == last ? 2 : last - first + 1);
    uint8_t radio = example_radio_get_scanner_radio();
    char low[16], high[16];
    format_mhz(low, example_radio_channel_hz(radio, first));
    format_mhz(high, example_radio_channel_hz(radio, last));
    lv_label_set_text_fmt(s_scan_first_label, "First CH %u\n%s", first, low);
    lv_label_set_text_fmt(s_scan_last_label, "Last CH %u\n%s", last, high);
    lv_label_set_text(s_scan_range_label, "Range in MHz   " LV_SYMBOL_DOWN);
    lv_label_set_text_fmt(s_dwell_label, "%u ms", dwell_ms);
    bool hold = example_scanner_get_hold();
    lv_label_set_text(s_hold_label, hold ? "Hold on" : "Hold off");
    lv_obj_set_style_bg_color(lv_obj_get_parent(s_hold_label), lv_color_hex(hold ? 0x116352 : 0x173148), 0);
}

static void scan_control_event_cb(lv_event_t *e)
{
    scan_action_t action = (scan_action_t)(uintptr_t)lv_event_get_user_data(e);
    if (action == SCAN_LOG) {
        scan_log_set_enabled(!scan_log_enabled());
        update_log_status();
        return;
    }
    if (action == SCAN_HOLD) {
        example_scanner_set_hold(!example_scanner_get_hold());
    } else {
        uint8_t first, last;
        uint16_t dwell;
        example_scanner_get_range(&first, &last, &dwell);
        switch (action) {
        case SCAN_DWELL:
            dwell = dwell == 20 ? 80 : dwell == 80 ? 200 : 20;
            break;
        case SCAN_FIRST_DOWN:
            if (first == 0) return;
            first--;
            break;
        case SCAN_FIRST_UP:
            if (first >= last) return;
            first++;
            break;
        case SCAN_LAST_DOWN:
            if (last <= first) return;
            last--;
            break;
        case SCAN_LAST_UP:
            if (last >= example_radio_last_channel(example_radio_get_scanner_radio())) return;
            last++;
            break;
        default:
            return;
        }
        if (!example_scanner_set_range(first, last, dwell)) {
            return;
        }
    }
    update_scan_controls();
    example_lvgl_reset_scanner();
}

static lv_obj_t *scan_button(lv_obj_t *panel, int x, int y, int width, scan_action_t action, const char *text)
{
    lv_obj_t *button = lv_button_create(panel);
    lv_obj_set_size(button, width, 38);
    lv_obj_set_style_pad_all(button, 0, 0);
    lv_obj_set_style_bg_color(button, lv_color_hex(0x173148), 0);
    lv_obj_align_to(button, s_chart, LV_ALIGN_OUT_BOTTOM_LEFT, x, y);
    lv_obj_add_event_cb(button, scan_control_event_cb, LV_EVENT_CLICKED, (void *)(uintptr_t)action);
    if (action >= SCAN_FIRST_DOWN) {
        lv_obj_add_event_cb(button, scan_control_event_cb, LV_EVENT_LONG_PRESSED_REPEAT, (void *)(uintptr_t)action);
    }
    lv_obj_t *label = lv_label_create(button);
    lv_label_set_text(label, text);
    lv_obj_set_style_text_color(label, lv_color_hex(0xf4f8fb), 0);
    lv_obj_center(label);
    return label;
}

static lv_obj_t *scan_label(lv_obj_t *panel, int y)
{
    lv_obj_t *label = lv_label_create(panel);
    lv_obj_set_style_text_color(label, lv_color_hex(0x9fc2df), 0);
    lv_obj_align_to(label, s_chart, LV_ALIGN_OUT_BOTTOM_LEFT, 0, y);
    return label;
}

static void create_scan_controls(lv_obj_t *panel)
{
    s_dwell_label = scan_button(panel, 0, 4, 64, SCAN_DWELL, "");
    s_hold_label = scan_button(panel, 69, 4, 64, SCAN_HOLD, "");
    s_log_label = scan_button(panel, 138, 4, 64, SCAN_LOG, "");
    s_scan_range_label = scan_label(panel, 46);
    s_scan_first_label = scan_label(panel, 69);
    scan_button(panel, 104, 68, 46, SCAN_FIRST_DOWN, "-");
    scan_button(panel, 156, 68, 46, SCAN_FIRST_UP, "+");
    s_scan_last_label = scan_label(panel, 113);
    scan_button(panel, 104, 112, 46, SCAN_LAST_DOWN, "-");
    scan_button(panel, 156, 112, 46, SCAN_LAST_UP, "+");
    s_log_status = scan_label(panel, 160);
    lv_obj_set_width(s_log_status, 202);
    update_scan_controls();
    update_log_status();
}

static void example_lvgl_scanner_radio_event_cb(lv_event_t *e)
{
    lv_obj_t *btnm = lv_event_get_target_obj(e);
    uint32_t idx   = lv_btnmatrix_get_selected_btn(btnm);
    if (idx >= 2 || !example_radio_available((uint8_t)idx) || idx == example_radio_get_scanner_radio()) {
        return;
    }
    example_radio_set_scanner_radio((uint8_t)idx);
    update_scan_controls();
    example_lvgl_reset_scanner();
}

static void example_lvgl_update_radio_hint(void)
{
    uint8_t selected = example_radio_get_send_recv_radio();
    uint8_t last = example_radio_last_channel(selected);
    /* A zero-width LVGL slider range would divide by zero. Hide it for fixed tuning. */
    if (last) {
        lv_slider_set_range(s_channel_slider, 0, last);
        lv_slider_set_value(s_channel_slider, example_radio_get_send_recv_channel(), LV_ANIM_OFF);
        lv_obj_remove_flag(s_channel_slider, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(s_channel_slider, LV_OBJ_FLAG_HIDDEN);
    }
    update_bridge_channel(example_radio_get_send_recv_channel());
    if (selected == 2) {
        lv_obj_add_flag(s_send_recv_radio_hint, LV_OBJ_FLAG_HIDDEN);
        lv_obj_remove_flag(s_dual_tx_selector, LV_OBJ_FLAG_HIDDEN);
        selected = example_radio_get_dual_tx();
    } else {
        lv_obj_add_flag(s_dual_tx_selector, LV_OBJ_FLAG_HIDDEN);
        lv_obj_remove_flag(s_send_recv_radio_hint, LV_OBJ_FLAG_HIDDEN);
        lv_label_set_text(s_send_recv_radio_hint, selected == 1 ? "TX/RX   R1   2FSK" : "TX/RX   R0   OOK");
    }
    lv_label_set_text(s_send_recv_rssi_title, selected == 1 ? "R1 signal" : "R0 signal");
}

static void example_lvgl_dual_tx_event_cb(lv_event_t *e)
{
    uint32_t idx = lv_btnmatrix_get_selected_btn(lv_event_get_target_obj(e));
    if (idx >= 2 || !example_radio_available(2) || example_radio_get_send_recv_radio() != 2 ||
        idx == example_radio_get_dual_tx()) {
        return;
    }
    example_radio_set_dual_tx((uint8_t)idx);
    example_lvgl_update_radio_hint();
    example_lvgl_show_rssi(INT16_MIN);
}

static void example_lvgl_send_recv_radio_event_cb(lv_event_t *e)
{
    lv_obj_t *btnm = lv_event_get_target_obj(e);
    uint32_t idx   = lv_btnmatrix_get_selected_btn(btnm);
    if (idx >= 3 || !example_radio_available((uint8_t)idx) || idx == example_radio_get_send_recv_radio()) {
        return;
    }
    example_radio_set_send_recv_radio((uint8_t)idx);
    example_lvgl_update_radio_hint();
    example_lvgl_show_rssi(INT16_MIN);
}

typedef enum {
    SELECT_SCANNER,
    SELECT_SEND_RECV,
    SELECT_DUAL_TX,
    SELECT_TUNING,
} radio_selector_t;

static lv_obj_t *example_lvgl_radio_selector(lv_obj_t *panel, lv_obj_t *above, radio_selector_t kind)
{
    static const char * const scanner_map[] = {"R0 OOK", "R1 2FSK", ""};
    static const char * const send_recv_map[] = {"R0", "R1", "RX both", ""};
    static const char * const dual_tx_map[] = {"TX R0", "TX R1", ""};
    static const char * const tuning_map[] = {"R0", "R1", ""};
    const char * const *map = scanner_map;
    uint8_t selected = example_radio_get_scanner_radio();
    lv_event_cb_t on_change = example_lvgl_scanner_radio_event_cb;
    if (kind == SELECT_SEND_RECV) {
        map = send_recv_map;
        selected = example_radio_get_send_recv_radio();
        on_change = example_lvgl_send_recv_radio_event_cb;
    } else if (kind == SELECT_DUAL_TX) {
        map = dual_tx_map;
        selected = example_radio_get_dual_tx();
        on_change = example_lvgl_dual_tx_event_cb;
    } else if (kind == SELECT_TUNING) {
        map = tuning_map;
        selected = s_tuning_radio;
        on_change = select_tuning_radio;
    }
    lv_obj_t *selector = lv_btnmatrix_create(panel);
    if (kind == SELECT_TUNING) {
        lv_obj_set_size(selector, 122, 34);
        lv_obj_align(selector, LV_ALIGN_TOP_LEFT, 0, 0);
    } else {
        lv_obj_set_size(selector, 202, kind == SELECT_SCANNER ? 40 : 36);
        lv_obj_align_to(selector, above, LV_ALIGN_OUT_BOTTOM_LEFT, 0, 4);
    }
    lv_obj_set_style_pad_all(selector, 2, 0);
    lv_obj_set_style_pad_column(selector, 4, 0);
    lv_btnmatrix_set_map(selector, map);
    lv_btnmatrix_set_one_checked(selector, true);
    for (uint8_t i = 0; map[i][0] != '\0'; i++) {
        if (!example_radio_available(i)) {
            lv_btnmatrix_set_btn_ctrl(selector, i, LV_BTNMATRIX_CTRL_DISABLED);
            continue;
        }
        lv_btnmatrix_set_btn_ctrl(selector, i, LV_BTNMATRIX_CTRL_CHECKABLE | LV_BTNMATRIX_CTRL_CLICK_TRIG |
                                              LV_BTNMATRIX_CTRL_NO_REPEAT);
        if (i == selected) {
            lv_btnmatrix_set_btn_ctrl(selector, i, LV_BTNMATRIX_CTRL_CHECKED);
        }
    }
    lv_obj_set_style_bg_color(selector, lv_color_hex(0x0b1824), 0);
    lv_obj_set_style_border_color(selector, lv_color_hex(0x27465e), 0);
    lv_obj_set_style_text_color(selector, lv_color_hex(0x9fc2df), 0);
    lv_obj_set_style_bg_color(selector, lv_color_hex(kind == SELECT_SEND_RECV ? 0x4fb3ff : 0x66e0b8),
                              LV_PART_ITEMS | LV_STATE_CHECKED);
    lv_obj_set_style_text_color(selector, lv_color_hex(0x0b1824), LV_PART_ITEMS | LV_STATE_CHECKED);
    lv_obj_set_style_text_color(selector, lv_color_hex(0x6f8ca6), LV_PART_ITEMS | LV_STATE_DISABLED);
    lv_obj_add_event_cb(selector, on_change, LV_EVENT_VALUE_CHANGED, NULL);
    return selector;
}

void example_lvgl_radio_scanner_update(const int16_t *values, uint16_t count,
                                       uint16_t active_channel, int16_t active_rssi,
                                       uint32_t sweep_count)
{
    if (s_ui_mode != EXAMPLE_UI_MODE_SCANNER || !s_chart || !s_rssi_series || !values) {
        return;
    }

    uint8_t first, last;
    uint16_t dwell_ms;
    example_scanner_get_range(&first, &last, &dwell_ms);
    if (last >= count || active_channel < first || active_channel > last ||
        lv_chart_get_point_count(s_chart) != (first == last ? 2u : last - first + 1u)) {
        return;
    }

    /* Scale the chart to the chosen range. Show held peaks in the series and live RSSI above it. */
    int32_t *points = lv_chart_get_y_array(s_chart, s_rssi_series);
    if (!points) return;
    int16_t max_rssi = INT16_MIN;
    uint16_t max_channel = first;
    for (uint16_t i = first; i <= last; i++) {
        points[i - first] = values[i] == INT16_MIN ? LV_CHART_POINT_NONE : values[i];
        if (values[i] > max_rssi) {
            max_rssi = values[i];
            max_channel = i;
        }
    }
    if (first == last) points[1] = points[0];
    lv_chart_refresh(s_chart);
    if (s_log_available != scan_log_available() || s_log_dropped != scan_log_dropped()) {
        update_log_status();
    }

    char status_text[96], mhz[16], signal[20] = "-- dBm";
    format_mhz(mhz, example_radio_channel_hz(example_radio_get_scanner_radio(), active_channel));
    if (active_rssi != INT16_MIN) snprintf(signal, sizeof(signal), "%d dBm", active_rssi);
    snprintf(status_text, sizeof(status_text), "CH %u   %s MHz\n%s   Sweep %lu",
             active_channel, mhz, signal, (unsigned long)sweep_count);
    lv_label_set_text(s_status_label, status_text);

    char summary_text[96];
    if (max_rssi == INT16_MIN) {
        lv_label_set_text(s_summary_label, "Peak   --");
    } else {
        snprintf(summary_text, sizeof(summary_text), "Peak   CH %u   %d dBm", max_channel, max_rssi);
        lv_label_set_text(s_summary_label, summary_text);
    }
}

/* This editor is a subpage of Home. No radio starts while the user types. */
enum { TUNE_BASE, TUNE_STEP };
static struct {
    lv_obj_t *value[2], *hint;
    char text[2][16];
    uint8_t field;
    bool replace;
} tuning;

static void show_tuning_values(const char *error)
{
    for (unsigned i = 0; i < 2; ++i) {
        lv_obj_set_style_bg_color(lv_obj_get_parent(tuning.value[i]),
                                  lv_color_hex(tuning.field == i ? 0x116352 : 0x173148), 0);
        lv_label_set_text(tuning.value[i], tuning.text[i][0] ? tuning.text[i] : "_");
    }
    lv_label_set_text(tuning.hint, error ? error : "Step 0 = fixed frequency");
    lv_obj_set_style_text_color(tuning.hint, lv_color_hex(error ? 0xffb347 : 0x9fc2df), 0);
}

static void load_tuning(uint8_t radio, bool reset)
{
    uint32_t base = radio ? 915000000u : 433000000u, step = 250000u;
    if (!reset) example_radio_get_frequency(radio, &base, &step);
    s_tuning_radio = radio;
    format_mhz(tuning.text[TUNE_BASE], base);
    format_frequency(tuning.text[TUNE_STEP], step, true);
    tuning.field = TUNE_BASE;
    tuning.replace = true;
    show_tuning_values(NULL);
}

static void select_tuning_radio(lv_event_t *e)
{
    uint32_t radio = lv_btnmatrix_get_selected_btn(lv_event_get_target_obj(e));
    if (radio < 2 && radio != s_tuning_radio && example_radio_available(radio)) {
        load_tuning(radio, false);
    }
}

static void select_tuning_field(lv_event_t *e)
{
    tuning.field = (uintptr_t)lv_event_get_user_data(e);
    tuning.replace = true;
    show_tuning_values(NULL);
}

/* Six places for MHz, three for kHz. Reject excess precision rather than rounding. */
static bool tuning_hz(uint8_t field, uint32_t *hz)
{
    const char *p = tuning.text[field];
    if (!*p || strlen(p) > 10) return false;
    uint32_t scale = field == TUNE_BASE ? 1000000 : 1000;
    uint32_t digits = 0;
    bool decimal = false;
    for (; *p; ++p) {
        if (*p == '.') {
            if (decimal) return false;
            decimal = true;
            continue;
        }
        if (decimal) scale /= 10;
        if (!scale || *p < '0' || *p > '9' || digits > 99999999) return false;
        digits = digits * 10 + (*p - '0');
    }
    if (digits > 999999999u / scale) return false;
    *hz = digits * scale;
    return true;
}

static void tuning_key(lv_event_t *e)
{
    lv_obj_t *keys = lv_event_get_target_obj(e);
    uint32_t id = lv_btnmatrix_get_selected_btn(keys);
    if (id >= 15) return;
    const char *key = lv_btnmatrix_get_btn_text(keys, id);
    char *text = tuning.text[tuning.field];
    if (!strcmp(key, "Apply")) {
        uint32_t base, step;
        if (!tuning_hz(TUNE_BASE, &base)) {
            show_tuning_values("Check base MHz");
        } else if (!tuning_hz(TUNE_STEP, &step) || step > 841000000u) {
            show_tuning_values("Step 0-841000 kHz");
        } else if (!example_radio_set_frequency(s_tuning_radio, base, step)) {
            show_tuning_values("Unsupported frequency");
        } else {
            example_lvgl_show_home();
        }
        return;
    }
    if (!strcmp(key, "Reset")) {
        load_tuning(s_tuning_radio, true);
        return;
    }
    if (!strcmp(key, "Clear")) {
        text[0] = '\0';
    } else if (!strcmp(key, LV_SYMBOL_BACKSPACE)) {
        if (*text) text[strlen(text) - 1] = '\0';
    } else {
        if (tuning.replace) text[0] = '\0';
        if (*key == '.' && strchr(text, '.')) return;
        if (*key == '.' && !*text) strcpy(text, "0");
        size_t n = strlen(text);
        /* Retain an eleventh character as invalid input. Apply must never
         * silently accept the prefix of an over-precise frequency. */
        if (n >= 11) {
            show_tuning_values("Maximum 10 characters");
            return;
        }
        text[n] = *key;
        text[n + 1] = '\0';
    }
    tuning.replace = false;
    show_tuning_values(strlen(text) > 10 ? "Maximum 10 characters" : NULL);
}

static void open_tuning(lv_event_t *e)
{
    (void)e;
    if (!any_radio_available()) return;
    if (!example_radio_available(s_tuning_radio)) s_tuning_radio = example_radio_available(0) ? 0 : 1;
    lv_obj_t *scr = lv_screen_active();
    example_lvgl_prepare_root(scr);
    lv_obj_t *panel = example_lvgl_create_panel(scr);
    example_lvgl_create_back_button(panel);
    example_lvgl_radio_selector(panel, NULL, SELECT_TUNING);
    for (unsigned i = 0; i < 2; ++i) {
        lv_obj_t *field = lv_button_create(panel);
        lv_obj_set_size(field, 202, 36);
        lv_obj_set_style_pad_all(field, 7, 0);
        lv_obj_align(field, LV_ALIGN_TOP_LEFT, 0, 38 + i * 40);
        lv_obj_add_event_cb(field, select_tuning_field, LV_EVENT_CLICKED, (void *)(uintptr_t)i);
        lv_obj_t *label = lv_label_create(field);
        lv_label_set_text(label, i == TUNE_BASE ? "Base MHz" : "Step kHz");
        lv_obj_align(label, LV_ALIGN_LEFT_MID, 0, 0);
        tuning.value[i] = lv_label_create(field);
        lv_obj_align(tuning.value[i], LV_ALIGN_RIGHT_MID, 0, 0);
    }
    tuning.hint = lv_label_create(panel);
    lv_obj_align(tuning.hint, LV_ALIGN_TOP_LEFT, 0, 118);
    static const char * const keymap[] = {
        "1", "2", "3", LV_SYMBOL_BACKSPACE, "\n",
        "4", "5", "6", "Clear", "\n",
        "7", "8", "9", "Reset", "\n",
        ".", "0", "Apply", ""
    };
    lv_obj_t *keys = lv_btnmatrix_create(panel);
    lv_obj_set_size(keys, 202, 144);
    lv_obj_align(keys, LV_ALIGN_TOP_LEFT, 0, 138);
    lv_obj_set_style_pad_all(keys, 0, 0);
    lv_obj_set_style_pad_column(keys, 3, 0);
    lv_obj_set_style_pad_row(keys, 3, 0);
    lv_obj_set_style_pad_all(keys, 0, LV_PART_ITEMS);
    lv_obj_set_style_bg_color(keys, lv_color_hex(0x0b1824), 0);
    lv_btnmatrix_set_map(keys, keymap);
    lv_btnmatrix_set_btn_ctrl_all(keys, LV_BTNMATRIX_CTRL_CLICK_TRIG | LV_BTNMATRIX_CTRL_NO_REPEAT);
    lv_btnmatrix_set_btn_width(keys, 14, 2);
    lv_obj_add_event_cb(keys, tuning_key, LV_EVENT_VALUE_CHANGED, NULL);
    load_tuning(s_tuning_radio, false);

    lv_obj_t *ranges = lv_label_create(panel);
    lv_obj_set_style_text_color(ranges, lv_color_hex(0x9fc2df), 0);
    lv_obj_set_width(ranges, 202);
    lv_label_set_text(ranges, "MHz  119-159, 177-319,\n353-479, 705-960\nSettings last until reboot.");
    lv_obj_align(ranges, LV_ALIGN_TOP_LEFT, 0, 290);
}

static void example_lvgl_show_home(void)
{
    lv_obj_t *scr = lv_screen_active();
    s_ui_mode = EXAMPLE_UI_MODE_HOME;
    example_radio_set_ui_mode(EXAMPLE_UI_MODE_HOME);
    example_lvgl_prepare_root(scr);

    lv_obj_t *panel = example_lvgl_create_panel(scr);

    lv_obj_t *eyebrow = lv_label_create(panel);
    lv_label_set_text(eyebrow, "RFStation P4");
    lv_obj_set_style_text_color(eyebrow, lv_color_hex(0x66e0b8), 0);
    lv_obj_align(eyebrow, LV_ALIGN_TOP_LEFT, 0, 8);

    lv_obj_t *tune = lv_button_create(panel);
    lv_obj_set_size(tune, 84, 34);
    lv_obj_set_style_pad_all(tune, 0, 0);
    lv_obj_set_style_bg_color(tune, lv_color_hex(0x116352), 0);
    lv_obj_align(tune, LV_ALIGN_TOP_RIGHT, 0, 0);
    if (!any_radio_available()) lv_obj_add_state(tune, LV_STATE_DISABLED);
    lv_obj_add_event_cb(tune, open_tuning, LV_EVENT_CLICKED, NULL);
    lv_obj_t *label = lv_label_create(tune);
    lv_label_set_text(label, "Tuning");
    lv_obj_center(label);

    lv_obj_t *title = lv_label_create(panel);
    char mhz[2][16] = { "--", "--" };
    for (unsigned i = 0; i < 2; ++i) {
        if (example_radio_available(i)) format_mhz(mhz[i], example_radio_channel_hz(i, 0));
    }
    if (any_radio_available()) lv_label_set_text_fmt(title, "R0   %s MHz\nR1   %s MHz", mhz[0], mhz[1]);
    else lv_label_set_text(title, "No radios detected");
    lv_obj_set_style_text_color(title, lv_color_hex(any_radio_available() ? 0x9fc2df : 0xffb347), 0);
    lv_obj_align(title, LV_ALIGN_TOP_LEFT, 0, 36);

    example_lvgl_create_mode_button(panel, "Scanner",
                                    "Sweep, hold and log.",
                                    78, EXAMPLE_UI_MODE_SCANNER, lv_color_hex(0xffb347));
    example_lvgl_create_mode_button(panel, "Send & Recv",
                                    "Bridge USB and radio.",
                                    148, EXAMPLE_UI_MODE_SEND_RECV, lv_color_hex(0x66e0b8));
    example_lvgl_create_mode_button(panel, "USB control",
                                    "Connect a PC client.",
                                    218, EXAMPLE_UI_MODE_PC, lv_color_hex(0x4fb3ff));
}

static void example_lvgl_show_pc(void)
{
    lv_obj_t *scr = lv_screen_active();
    s_ui_mode = EXAMPLE_UI_MODE_PC;
    example_radio_set_ui_mode(EXAMPLE_UI_MODE_PC);
    example_lvgl_prepare_root(scr);
    lv_obj_t *panel = example_lvgl_create_panel(scr);
    example_lvgl_create_back_button(panel);

    lv_obj_t *title = lv_label_create(panel);
    lv_label_set_text(title, "USB control");
    lv_obj_set_style_text_color(title, lv_color_hex(0xf4f8fb), 0);
    lv_obj_align(title, LV_ALIGN_TOP_LEFT, 0, 0);

    lv_obj_t *instructions = lv_label_create(panel);
    lv_obj_set_width(instructions, 202);
    lv_label_set_text(instructions, "Open the USB serial port.\nSend one command per line with CR or LF.");
    lv_obj_set_style_text_color(instructions, lv_color_hex(0x9fc2df), 0);
    lv_obj_align_to(instructions, title, LV_ALIGN_OUT_BOTTOM_LEFT, 0, 22);

    lv_obj_t *examples = lv_label_create(panel);
    lv_label_set_text(examples, "HELP\nSTATUS\nSCAN 0 0 63 80 1\nRX 2 0\nSTOP");
    lv_obj_set_style_text_color(examples, lv_color_hex(0x66e0b8), 0);
    lv_obj_set_style_text_line_space(examples, 5, 0);
    lv_obj_align_to(examples, instructions, LV_ALIGN_OUT_BOTTOM_LEFT, 0, 14);

    lv_obj_t *note = lv_label_create(panel);
    lv_obj_set_width(note, 202);
    lv_label_set_text(note, "Back stops USB control.");
    lv_obj_set_style_text_color(note, lv_color_hex(0x9fc2df), 0);
    lv_obj_align_to(note, examples, LV_ALIGN_OUT_BOTTOM_LEFT, 0, 14);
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
    lv_label_set_text(s_status_label, "Scanning...");
    lv_obj_set_size(s_status_label, 202, 36);
    lv_label_set_long_mode(s_status_label, LV_LABEL_LONG_CLIP);
    lv_obj_set_style_text_color(s_status_label, lv_color_hex(0x9fc2df), 0);
    lv_obj_align_to(s_status_label, title, LV_ALIGN_OUT_BOTTOM_LEFT, 0, 16);

    s_summary_label = lv_label_create(panel);
    lv_label_set_text(s_summary_label, "Peak   --");
    lv_obj_set_width(s_summary_label, 200);
    lv_obj_set_style_text_color(s_summary_label, lv_color_hex(0x66e0b8), 0);
    lv_obj_align_to(s_summary_label, s_status_label, LV_ALIGN_OUT_BOTTOM_LEFT, 0, 6);

    lv_obj_t *selector = example_lvgl_radio_selector(panel, s_summary_label, SELECT_SCANNER);

    s_chart = lv_chart_create(panel);
    lv_obj_set_size(s_chart, 202, 100);
    lv_obj_align_to(s_chart, selector, LV_ALIGN_OUT_BOTTOM_LEFT, 0, 4);
    lv_obj_set_style_pad_all(s_chart, 5, 0);
    lv_obj_set_style_radius(s_chart, 10, 0);
    lv_obj_set_style_border_width(s_chart, 1, 0);
    lv_obj_set_style_border_color(s_chart, lv_color_hex(0x27465e), 0);
    lv_obj_set_style_bg_color(s_chart, lv_color_hex(0x0b1824), 0);
    lv_obj_set_style_line_color(s_chart, lv_color_hex(0x1d3446), LV_PART_MAIN);
    lv_obj_set_style_line_width(s_chart, 1, LV_PART_MAIN);
    lv_chart_set_type(s_chart, LV_CHART_TYPE_LINE);
    lv_chart_set_div_line_count(s_chart, 5, 8);
    lv_chart_set_range(s_chart, LV_CHART_AXIS_PRIMARY_Y, -130, -20);
    s_rssi_series = lv_chart_add_series(s_chart, lv_color_hex(0xffb347), LV_CHART_AXIS_PRIMARY_Y);
    create_scan_controls(panel);
    example_lvgl_reset_scanner();
}

void example_lvgl_send_recv_update(uint16_t channel, int16_t rssi,
                                   uint32_t tx_bytes, uint32_t rx_bytes,
                                   bool usb_ok, uint32_t dropped)
{
    if (s_ui_mode != EXAMPLE_UI_MODE_SEND_RECV) {
        return;
    }

    /* Channel label */
    update_bridge_channel(channel);

    example_lvgl_show_rssi(rssi);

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
    if (s_send_recv_drop_label != NULL) {
        char drop_text[32];
        snprintf(drop_text, sizeof(drop_text), "Dropped   %lu B", (unsigned long)dropped);
        lv_label_set_text(s_send_recv_drop_label, drop_text);
        lv_obj_set_style_text_color(s_send_recv_drop_label, lv_color_hex(dropped ? 0xff5555 : 0x9fc2df), 0);
    }

    /* USB status dot + text */
    bool locked = radio_app_usb_locked();
    lv_color_t usb_color = lv_color_hex(locked ? 0xffb347 : usb_ok ? 0x66e0b8 : 0xff5555);
    if (s_send_recv_usb_dot != NULL) {
        lv_obj_set_style_bg_color(s_send_recv_usb_dot, usb_color, 0);
    }
    if (s_send_recv_usb_label != NULL) {
        lv_label_set_text(s_send_recv_usb_label, locked ? "Reopen port" : usb_ok ? "USB ready" : "USB No Link");
        lv_obj_set_style_text_color(s_send_recv_usb_label, usb_color, 0);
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
    lv_obj_set_size(usb_row, 128, 18);
    lv_obj_align_to(usb_row, title, LV_ALIGN_OUT_BOTTOM_LEFT, 0, 2);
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

    lv_obj_t *selector = example_lvgl_radio_selector(panel, usb_row, SELECT_SEND_RECV);
    s_dual_tx_selector = example_lvgl_radio_selector(panel, selector, SELECT_DUAL_TX);
    s_send_recv_radio_hint = lv_label_create(panel);
    lv_obj_set_width(s_send_recv_radio_hint, 202);
    lv_obj_set_style_text_color(s_send_recv_radio_hint, lv_color_hex(0x9fc2df), 0);
    lv_obj_align_to(s_send_recv_radio_hint, selector, LV_ALIGN_OUT_BOTTOM_LEFT, 0, 16);

    /* ---- Channel card ---- */
    lv_obj_t *channel_card = lv_obj_create(panel);
    lv_obj_set_size(channel_card, 202, 62);
    lv_obj_align_to(channel_card, s_dual_tx_selector, LV_ALIGN_OUT_BOTTOM_LEFT, 0, 4);
    lv_obj_set_style_radius(channel_card, 14, 0);
    lv_obj_set_style_bg_color(channel_card, lv_color_hex(0x12283a), 0);
    lv_obj_set_style_border_width(channel_card, 1, 0);
    lv_obj_set_style_border_color(channel_card, lv_color_hex(0x66e0b8), 0);
    lv_obj_set_style_pad_all(channel_card, 5, 0);
    lv_obj_clear_flag(channel_card, LV_OBJ_FLAG_SCROLLABLE);

    s_bridge_frequency = lv_label_create(channel_card);
    lv_obj_set_style_text_color(s_bridge_frequency, lv_color_hex(0x9fc2df), 0);
    lv_obj_align(s_bridge_frequency, LV_ALIGN_TOP_LEFT, 0, 0);

    s_send_recv_channel_value_label = lv_label_create(channel_card);
    lv_label_set_text(s_send_recv_channel_value_label, "CH 0");
    lv_obj_set_style_text_color(s_send_recv_channel_value_label, lv_color_hex(0x66e0b8), 0);
    lv_obj_align(s_send_recv_channel_value_label, LV_ALIGN_TOP_RIGHT, 0, 0);

    s_channel_slider = lv_slider_create(channel_card);
    lv_obj_set_size(s_channel_slider, 166, 10);
    lv_obj_align(s_channel_slider, LV_ALIGN_BOTTOM_MID, 0, -2);
    lv_obj_add_event_cb(s_channel_slider, example_lvgl_send_recv_channel_event_cb,
                        LV_EVENT_VALUE_CHANGED, NULL);

    /* ---- RSSI card ---- */
    lv_obj_t *rssi_card = lv_obj_create(panel);
    lv_obj_set_size(rssi_card, 202, 37);
    lv_obj_align_to(rssi_card, channel_card, LV_ALIGN_OUT_BOTTOM_MID, 0, 3);
    lv_obj_set_style_radius(rssi_card, 14, 0);
    lv_obj_set_style_bg_color(rssi_card, lv_color_hex(0x12283a), 0);
    lv_obj_set_style_border_width(rssi_card, 1, 0);
    lv_obj_set_style_border_color(rssi_card, lv_color_hex(0xffb347), 0);
    lv_obj_set_style_pad_all(rssi_card, 4, 0);
    lv_obj_clear_flag(rssi_card, LV_OBJ_FLAG_SCROLLABLE);

    s_send_recv_rssi_title = lv_label_create(rssi_card);
    lv_obj_set_style_text_color(s_send_recv_rssi_title, lv_color_hex(0x9fc2df), 0);
    lv_obj_align(s_send_recv_rssi_title, LV_ALIGN_TOP_LEFT, 0, 0);
    example_lvgl_update_radio_hint();

    s_send_recv_rssi_label = lv_label_create(rssi_card);
    lv_label_set_text(s_send_recv_rssi_label, "-- dBm");
    lv_obj_set_style_text_color(s_send_recv_rssi_label, lv_color_hex(0xff5555), 0);
    lv_obj_align(s_send_recv_rssi_label, LV_ALIGN_TOP_RIGHT, 0, 0);

    s_send_recv_rssi_bar = lv_bar_create(rssi_card);
    lv_obj_set_size(s_send_recv_rssi_bar, 186, 8);
    lv_obj_align(s_send_recv_rssi_bar, LV_ALIGN_BOTTOM_MID, 0, 0);
    lv_bar_set_range(s_send_recv_rssi_bar, -130, -30);
    lv_bar_set_value(s_send_recv_rssi_bar, -130, LV_ANIM_OFF);
    lv_obj_set_style_bg_color(s_send_recv_rssi_bar, lv_color_hex(0x1d3446), 0);
    lv_obj_set_style_bg_color(s_send_recv_rssi_bar, lv_color_hex(0xffb347), LV_PART_INDICATOR);
    lv_obj_set_style_radius(s_send_recv_rssi_bar, 6, 0);
    lv_obj_set_style_radius(s_send_recv_rssi_bar, 6, LV_PART_INDICATOR);

    /* ---- TX / RX stats card ---- */
    lv_obj_t *stats_card = lv_obj_create(panel);
    lv_obj_set_size(stats_card, 202, 56);
    lv_obj_align_to(stats_card, rssi_card, LV_ALIGN_OUT_BOTTOM_MID, 0, 3);
    lv_obj_set_style_radius(stats_card, 14, 0);
    lv_obj_set_style_bg_color(stats_card, lv_color_hex(0x12283a), 0);
    lv_obj_set_style_border_width(stats_card, 1, 0);
    lv_obj_set_style_border_color(stats_card, lv_color_hex(0x4fb3ff), 0);
    lv_obj_set_style_pad_all(stats_card, 3, 0);
    lv_obj_clear_flag(stats_card, LV_OBJ_FLAG_SCROLLABLE);

    /* TX label — top row, full width */
    s_send_recv_tx_label = lv_label_create(stats_card);
    lv_label_set_text(s_send_recv_tx_label, LV_SYMBOL_UP "  TX   0 B");
    lv_obj_set_style_text_color(s_send_recv_tx_label, lv_color_hex(0x66e0b8), 0);
    lv_obj_align(s_send_recv_tx_label, LV_ALIGN_TOP_LEFT, 0, 0);

    /* RX label — middle row, full width */
    s_send_recv_rx_label = lv_label_create(stats_card);
    lv_label_set_text(s_send_recv_rx_label, LV_SYMBOL_DOWN "  RX   0 B");
    lv_obj_set_style_text_color(s_send_recv_rx_label, lv_color_hex(0xffb347), 0);
    lv_obj_align(s_send_recv_rx_label, LV_ALIGN_LEFT_MID, 0, 0);

    s_send_recv_drop_label = lv_label_create(stats_card);
    lv_obj_align(s_send_recv_drop_label, LV_ALIGN_BOTTOM_LEFT, 0, 0);

    example_lvgl_send_recv_update(example_radio_get_send_recv_channel(), INT16_MIN, 0, 0, false, 0);
}

void example_lvgl_demo_ui(lv_disp_t *disp)
{
    (void)disp;
    example_lvgl_show_home();
}
