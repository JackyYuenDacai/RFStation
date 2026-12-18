/* Exercise the production callbacks by inspecting the in-memory view state. */
#include "lvgl_demo_ui.c"

static bool available[2], holding, logging, media = true;
static uint8_t scan_radio, rx_radio, tx_radio, channel, mode = EXAMPLE_UI_MODE_SEND_RECV;
static uint8_t first, last = 63;
static uint16_t dwell = 80;
static uint32_t missed;
static uint32_t bases[2] = {433000000, 915000000};
static uint32_t steps[2] = {250000, 250000};
bool radio_app_usb_locked(void) { return false; }

bool example_radio_available(uint8_t index)
{
    assert(index <= 2);
    return index == 2 ? available[0] && available[1] : available[index];
}

void example_radio_set_ui_mode(uint8_t next) { mode = next; }

static bool supported(uint64_t hz)
{
    return (hz >= 119000000 && hz <= 159000000) || (hz >= 177000000 && hz <= 319000000) ||
           (hz >= 353000000 && hz <= 479000000) || (hz >= 705000000 && hz <= 960000000);
}

uint32_t example_radio_channel_hz(uint8_t radio, uint8_t ch)
{
    assert(radio < 2 && ch < 64);
    uint64_t hz = bases[radio] + (uint64_t)steps[radio] * ch;
    return supported(hz) ? (uint32_t)hz : 0;
}

uint8_t example_radio_last_channel(uint8_t radio)
{
    if (radio == 2) {
        uint8_t a = example_radio_last_channel(0), b = example_radio_last_channel(1);
        if (!steps[0]) return b;
        if (!steps[1]) return a;
        return a < b ? a : b;
    }
    if (!steps[radio]) return 0;
    uint8_t ch = 0;
    while (ch < 63 && example_radio_channel_hz(radio, ch + 1)) ch++;
    return ch;
}

void example_radio_get_frequency(uint8_t radio, uint32_t *base, uint32_t *step)
{
    assert(radio < 2);
    *base = bases[radio];
    *step = steps[radio];
}

bool example_radio_set_frequency(uint8_t radio, uint32_t base, uint32_t step)
{
    assert(mode == EXAMPLE_UI_MODE_HOME && radio < 2 && available[radio]);
    if (!supported(base) || step > 841000000) return false;
    bases[radio] = base;
    steps[radio] = step;
    channel = first = 0;
    last = example_radio_last_channel(scan_radio);
    return true;
}

void example_radio_set_send_recv_channel(uint8_t next)
{
    assert(next <= example_radio_last_channel(rx_radio));
    channel = next;
}
uint8_t example_radio_get_send_recv_channel(void) { return channel; }
void example_radio_set_scanner_radio(uint8_t next)
{
    scan_radio = next;
    if (last > example_radio_last_channel(next)) {
        first = 0;
        last = example_radio_last_channel(next);
    }
}
uint8_t example_radio_get_scanner_radio(void) { return scan_radio; }
void example_radio_set_send_recv_radio(uint8_t next)
{
    rx_radio = next;
    if (channel > example_radio_last_channel(next)) channel = 0;
}
uint8_t example_radio_get_send_recv_radio(void) { return rx_radio; }
void example_radio_set_dual_tx(uint8_t next) { tx_radio = next; }
uint8_t example_radio_get_dual_tx(void) { return tx_radio; }
void example_scanner_set_hold(bool enabled) { holding = enabled; }
bool example_scanner_get_hold(void) { return holding; }
bool scan_log_available(void) { return media; }
bool scan_log_enabled(void) { return logging; }
bool scan_log_set_enabled(bool enabled) { logging = media && enabled; return media; }
uint32_t scan_log_dropped(void) { return missed; }

bool example_scanner_set_range(uint8_t a, uint8_t b, uint16_t ms)
{
    assert(a <= b && b <= example_radio_last_channel(scan_radio));
    first = a;
    last = b;
    dwell = ms;
    return true;
}

void example_scanner_get_range(uint8_t *a, uint8_t *b, uint16_t *ms)
{
    *a = first;
    *b = last;
    *ms = dwell;
}

static lv_obj_t *button(const char *caption)
{
    for (size_t i = 0; i < node_count; ++i) {
        if (strcmp(nodes[i].text, caption) == 0) return nodes[i].parent;
    }
    assert(!"Button label missing");
    return NULL;
}

static void dispatch(lv_obj_t *obj, int value)
{
    assert(obj && obj->callback);
    obj->value = value;
    lv_event_t e = {.target = obj, .user_data = obj->user_data};
    obj->callback(&e);
}

static void check_navigation(void)
{
    example_lvgl_demo_ui(NULL);
    assert(mode == EXAMPLE_UI_MODE_HOME);
    assert(button("Scanner")->state & LV_STATE_DISABLED);
    assert(button("Send & Recv")->state & LV_STATE_DISABLED);
    assert(button("Tuning")->state & LV_STATE_DISABLED);
    dispatch(button("Tuning"), 0);
    dispatch(button("Scanner"), 0);
    dispatch(button("Send & Recv"), 0);
    assert(mode == EXAMPLE_UI_MODE_HOME);
    assert(!(button("USB control")->state & LV_STATE_DISABLED));
    dispatch(button("USB control"), 0);
    assert(mode == EXAMPLE_UI_MODE_PC);
    dispatch(button("Back"), 0);
    assert(mode == EXAMPLE_UI_MODE_HOME);
}

static void check_send_recv(void)
{
    available[1] = true;
    scan_radio = rx_radio = 1;
    example_lvgl_demo_ui(NULL);
    dispatch(button("Tuning"), 0);
    assert(mode == EXAMPLE_UI_MODE_HOME && s_tuning_radio == 1);
    assert(matrices[0]->controls[0] & LV_BTNMATRIX_CTRL_DISABLED);
    dispatch(matrices[0], 0);
    assert(s_tuning_radio == 1);
    dispatch(button("Back"), 0);
    dispatch(button("Send & Recv"), 0);
    assert(mode == EXAMPLE_UI_MODE_SEND_RECV);
    assert(matrices[0]->controls[0] & LV_BTNMATRIX_CTRL_DISABLED);
    assert(matrices[0]->controls[1] & LV_BTNMATRIX_CTRL_CHECKED);
    assert(matrices[0]->controls[2] & LV_BTNMATRIX_CTRL_DISABLED);
    dispatch(matrices[0], 0);
    dispatch(matrices[0], 2);
    dispatch(matrices[0], 65535);
    assert(rx_radio == 1);
    example_lvgl_send_recv_update(0, INT16_MIN, 7, 12, true, 70000);
    assert(strcmp(s_send_recv_rssi_label->text, "-- dBm") == 0);
    assert(s_send_recv_rssi_bar->value == -130);
    assert(strstr(s_send_recv_drop_label->text, "70000 B"));
    dispatch(button("Back"), 0);
    assert(mode == EXAMPLE_UI_MODE_HOME);

    available[0] = true;
    dispatch(button("Send & Recv"), 0);
    assert(matrices[1]->state & LV_OBJ_FLAG_HIDDEN);
    dispatch(matrices[0], 2);
    assert(rx_radio == 2 && tx_radio == 0);
    assert(!(matrices[1]->state & LV_OBJ_FLAG_HIDDEN));
    dispatch(matrices[1], 1);
    dispatch(matrices[1], 65535);
    assert(tx_radio == 1 && strstr(s_send_recv_rssi_title->text, "R1"));
    example_lvgl_send_recv_update(2, -80, 7, 12, true, 0);
    assert(!strcmp(s_send_recv_rssi_label->text, "-80 dBm"));
    dispatch(matrices[0], 0);
    assert(rx_radio == 0 && (matrices[1]->state & LV_OBJ_FLAG_HIDDEN));
    assert(!strcmp(s_send_recv_rssi_label->text, "-- dBm"));
    dispatch(button("Back"), 0);
    assert(mode == EXAMPLE_UI_MODE_HOME);
}

static void scan_action(scan_action_t action)
{
    lv_event_t e = {.user_data = (void *)(uintptr_t)action};
    scan_control_event_cb(&e);
}

static void check_scanner(void)
{
    int16_t values[64];
    for (int i = 0; i < 64; ++i) values[i] = INT16_MIN;
    dispatch(button("Scanner"), 0);
    assert(mode == EXAMPLE_UI_MODE_SCANNER);
    example_lvgl_radio_scanner_update(values, 64, 9, INT16_MIN, 1);
    assert(strstr(s_summary_label->text, "--") && mock_points[9] == LV_CHART_POINT_NONE);
    values[9] = -77;
    example_lvgl_radio_scanner_update(values, 64, 9, -77, 2);
    assert(strstr(s_summary_label->text, "-77") && mock_points[9] == -77);
    dispatch(matrices[0], 0);
    dispatch(matrices[0], 65535);
    assert(scan_radio == 0 && mock_points[9] == LV_CHART_POINT_NONE);
    assert(strstr(s_summary_label->text, "--"));

    scan_action(SCAN_FIRST_DOWN);
    scan_action(SCAN_LAST_UP);
    assert(first == 0 && last == 63);
    scan_action(SCAN_FIRST_UP);
    scan_action(SCAN_LAST_DOWN);
    assert(first == 1 && last == 62);
    assert(point_count == 62);
    values[0] = -10;
    example_lvgl_radio_scanner_update(values, 64, 9, -77, 2);
    assert(mock_points[8] == -77 && strstr(s_summary_label->text, "-77"));
    for (int i = 0; i < 62; ++i) scan_action(SCAN_FIRST_UP);
    scan_action(SCAN_LAST_DOWN);
    assert(first == last);
    dispatch(s_dwell_label->parent, 0);
    assert(dwell == 200);
    dispatch(s_dwell_label->parent, 0);
    assert(dwell == 20);
    dispatch(s_dwell_label->parent, 0);
    assert(dwell == 80);
    dispatch(s_hold_label->parent, 0);
    dispatch(s_log_label->parent, 0);
    assert(holding && logging);
    values[last] = -35;
    example_lvgl_radio_scanner_update(values, 64, last, -70, 3);
    assert(point_count == 2 && mock_points[0] == -35 && mock_points[1] == -35);
    assert(strstr(s_status_label->text, "-70"));
    assert(strstr(s_summary_label->text, "-35"));
    media = logging = false;
    missed = 5;
    example_lvgl_radio_scanner_update(values, 64, last, -70, 3);
    assert(strstr(s_log_status->text, "5 missed"));
    assert(s_log_label->parent->state & LV_STATE_DISABLED);
    dispatch(button("Back"), 0);
    assert(mode == EXAMPLE_UI_MODE_HOME);
    dispatch(button("Scanner"), 0);
    assert(mock_points[0] == LV_CHART_POINT_NONE && mock_points[1] == LV_CHART_POINT_NONE);
    assert(strstr(s_summary_label->text, "--"));
}

static void key(const char *text)
{
    for (int i = 0; i < 15; i++) {
        if (!strcmp(lv_btnmatrix_get_btn_text(matrices[1], i), text)) {
            dispatch(matrices[1], i);
            return;
        }
    }
    assert(!"Missing tuning key");
}

static void enter(const char *text)
{
    for (; *text; text++) key((char[]){*text, 0});
}

static void check_tuning(void)
{
    dispatch(button("Back"), 0);
    dispatch(button("Tuning"), 0);
    dispatch(matrices[0], 0);
    assert(s_tuning_radio == 0 && !strcmp(tuning.value[0]->text, "433"));
    assert(!strcmp(tuning.value[1]->text, "250"));
    dispatch(matrices[1], 65535);
    enter("500");
    key("Apply");
    assert(strstr(tuning.hint->text, "Unsupported") && bases[0] == 433000000);
    key("Clear");
    enter("433.9200012");
    key("Apply");
    assert(strstr(tuning.hint->text, "MHz") && bases[0] == 433000000);
    key(LV_SYMBOL_BACKSPACE);
    dispatch(button("Step kHz"), 0);
    enter("12.5005");
    key("Apply");
    assert(strstr(tuning.hint->text, "kHz") && bases[0] == 433000000);
    key("Clear");
    key("Apply");
    assert(strstr(tuning.hint->text, "kHz"));
    enter("12.5");
    key("Apply");
    assert(mode == EXAMPLE_UI_MODE_HOME && bases[0] == 433920001 && steps[0] == 12500);
    assert(bases[1] == 915000000 && steps[1] == 250000);

    dispatch(button("Tuning"), 0);
    assert(!strcmp(tuning.value[0]->text, "433.920001") && !strcmp(tuning.value[1]->text, "12.5"));
    key("Reset");
    assert(!strcmp(tuning.value[0]->text, "433"));
    dispatch(button("Back"), 0);
    assert(bases[0] == 433920001 && steps[0] == 12500);
    dispatch(button("Tuning"), 0);
    dispatch(matrices[0], 1);
    enter("433.920");
    dispatch(button("Step kHz"), 0);
    enter("0");
    key("Apply");
    assert(bases[1] == 433920000 && steps[1] == 0);
    dispatch(button("Send & Recv"), 0);
    dispatch(matrices[0], 0);
    dispatch(s_channel_slider, 4);
    assert(channel == 4 && strstr(s_bridge_frequency->text, "433.970001 MHz"));
    dispatch(matrices[0], 2);
    assert(channel == 4 && !(s_channel_slider->state & LV_OBJ_FLAG_HIDDEN));
    assert(strstr(s_bridge_frequency->text, "R0 433.970001 MHz"));
    assert(strstr(s_bridge_frequency->text, "R1 433.92 MHz"));
    dispatch(s_channel_slider, 1);
    assert(channel == 1 && strstr(s_bridge_frequency->text, "R1 433.92 MHz"));
    dispatch(matrices[0], 1);
    assert(channel == 0 && (s_channel_slider->state & LV_OBJ_FLAG_HIDDEN));
    dispatch(s_channel_slider, 1);
    assert(channel == 0);
    dispatch(matrices[0], 0);
    assert(!(s_channel_slider->state & LV_OBJ_FLAG_HIDDEN));
    dispatch(button("Back"), 0);

    dispatch(button("Scanner"), 0);
    assert(scan_radio == 0 && point_count == 64);
    assert(strstr(s_scan_first_label->text, "433.920001"));
    dispatch(matrices[0], 1);
    scan_action(SCAN_LAST_UP);
    assert(first == 0 && last == 0 && point_count == 2);
    int16_t values[] = {-65};
    example_lvgl_radio_scanner_update(values, 1, 0, -65, 2);
    assert(strstr(s_status_label->text, "433.92 MHz"));
    dispatch(button("Back"), 0);

    dispatch(button("Tuning"), 0);
    enter("959.5");
    dispatch(button("Step kHz"), 0);
    enter("250");
    key("Apply");
    assert(bases[1] == 959500000 && steps[1] == 250000 && last == 2);
    dispatch(button("Send & Recv"), 0);
    dispatch(matrices[0], 2);
    assert(s_channel_slider->maximum == 2);
    dispatch(s_channel_slider, 2);
    assert(channel == 2 && strstr(s_bridge_frequency->text, "960 MHz"));
    dispatch(button("Back"), 0);
    dispatch(button("Tuning"), 0);
    key("Reset");
    key("Apply");
    assert(bases[1] == 915000000 && steps[1] == 250000);
    for (int radio = 0; radio < 2; radio++) {
        dispatch(button("Tuning"), 0);
        dispatch(matrices[0], radio);
        dispatch(button("Step kHz"), 0);
        enter("0");
        key("Apply");
    }
    dispatch(button("Send & Recv"), 0);
    assert(rx_radio == 2 && (s_channel_slider->state & LV_OBJ_FLAG_HIDDEN));
    assert(strstr(s_bridge_frequency->text, "R0 433.920001 MHz"));
    assert(strstr(s_bridge_frequency->text, "R1 915 MHz"));
}

int main(void)
{
    check_navigation();
    check_send_recv();
    check_scanner();
    check_tuning();
    puts("PASS UI modes, per-radio frequency keypad, channel limits, scanner controls, peak hold and log status");
    return 0;
}
