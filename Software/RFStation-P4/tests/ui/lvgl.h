#pragma once

/* Pure C test doubles. Keep the label, chart and callback state. Ignore styling. */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

typedef int lv_coord_t, lv_disp_t, lv_chart_series_t;
typedef uint32_t lv_color_t;
typedef struct mock_object lv_obj_t;
typedef struct {
    lv_obj_t *target;
    void *user_data;
} lv_event_t;
typedef void (*lv_event_cb_t)(lv_event_t *);

struct mock_object {
    lv_obj_t *parent;
    lv_event_cb_t callback;
    void *user_data;
    char text[128];
    unsigned controls[3], state;
    int value, maximum;
    const char *const *map;
};

enum {
    LV_BTNMATRIX_CTRL_DISABLED = 1, LV_BTNMATRIX_CTRL_CHECKABLE = 2,
    LV_BTNMATRIX_CTRL_CHECKED = 4, LV_BTNMATRIX_CTRL_CLICK_TRIG = 8,
    LV_BTNMATRIX_CTRL_NO_REPEAT = 16, LV_STATE_DISABLED = 32, LV_OBJ_FLAG_HIDDEN = 64,
};
#define LV_CHART_POINT_NONE INT32_MAX
#define LV_SYMBOL_UP ""
#define LV_SYMBOL_DOWN ""
#define LV_SYMBOL_BACKSPACE "<"

static lv_obj_t screen, nodes[64], *matrices[2];
static size_t node_count, matrix_count;
static int32_t mock_points[64];
static unsigned point_count;
static lv_chart_series_t series;

static lv_obj_t *lv_obj_create(lv_obj_t *parent)
{
    assert(node_count < sizeof nodes / sizeof nodes[0]);
    lv_obj_t *obj = &nodes[node_count++];
    *obj = (lv_obj_t){.parent = parent};
    return obj;
}

static lv_obj_t *lv_btnmatrix_create(lv_obj_t *parent)
{
    assert(matrix_count < 2);
    return matrices[matrix_count++] = lv_obj_create(parent);
}

static const char *lv_btnmatrix_get_btn_text(lv_obj_t *keys, unsigned id)
{
    for (size_t i = 0; keys->map[i][0]; ++i) {
        if (strcmp(keys->map[i], "\n") && id-- == 0) return keys->map[i];
    }
    assert(!"Unknown keypad button");
    return NULL;
}

static void lv_chart_set_all_value(lv_obj_t *obj, lv_chart_series_t *s, int32_t value)
{
    assert(obj && s == &series);
    for (unsigned i = 0; i < point_count; ++i) mock_points[i] = value;
}

#define lv_screen_active() (&screen)
#define lv_obj_clean(o) ((void)(o), node_count = matrix_count = 0)
#define lv_obj_get_parent(o) ((o)->parent)
#define lv_bar_create lv_obj_create
#define lv_button_create lv_obj_create
#define lv_chart_create lv_obj_create
#define lv_label_create lv_obj_create
#define lv_slider_create lv_obj_create
#define lv_label_set_text_fmt(o, ...) snprintf((o)->text, sizeof((o)->text), __VA_ARGS__)
#define lv_label_set_text(o, str) lv_label_set_text_fmt(o, "%s", str)
#define lv_event_get_target_obj(e) ((e)->target)
#define lv_event_get_user_data(e) ((e)->user_data)
#define lv_obj_add_event_cb(o, cb, event, data) ((o)->callback = (cb), (o)->user_data = (data))
#define lv_obj_add_state(o, bits) ((o)->state |= (bits))
#define lv_obj_add_flag lv_obj_add_state
#define lv_obj_remove_flag(o, bits) ((o)->state &= ~(bits))
#define lv_slider_get_value(o) ((o)->value)
#define lv_slider_set_value(o, v, anim) ((o)->value = (v))
#define lv_bar_set_value lv_slider_set_value
#define lv_btnmatrix_get_selected_btn lv_slider_get_value
#define lv_btnmatrix_set_btn_ctrl(o, i, bits) ((o)->controls[i] |= (bits))
#define lv_chart_add_series(...) (&series)
#define lv_chart_get_y_array(o, s) mock_points
#define lv_chart_get_point_count(o) point_count
#define lv_color_hex(c) (c)

#define lv_obj_align_to(o, ref, align, x, y) ((void)(o), (void)(ref), (void)(x), (void)(y))
#define lv_obj_align(o, align, x, y) ((void)(o), (void)(x), (void)(y))
#define lv_obj_set_size(o, w, h) ((void)(o), (void)(w), (void)(h))
#define lv_obj_set_style_border_color(o, c, part) ((void)(o), (void)(c))
#define lv_obj_set_style_text_color lv_obj_set_style_border_color
#define lv_obj_set_style_bg_color lv_obj_set_style_border_color
#define lv_obj_set_style_bg_grad_color(...) ((void)0)
#define lv_obj_set_style_bg_grad_dir(...) ((void)0)
#define lv_obj_set_style_bg_opa(...) ((void)0)
#define lv_obj_set_style_border_width(...) ((void)0)
#define lv_obj_set_style_line_color(...) ((void)0)
#define lv_obj_set_style_line_width(...) ((void)0)
#define lv_obj_set_style_pad_all(...) ((void)0)
#define lv_obj_set_style_pad_column(...) ((void)0)
#define lv_obj_set_style_pad_row(...) ((void)0)
#define lv_obj_set_style_radius(...) ((void)0)
#define lv_obj_set_style_shadow_color(...) ((void)0)
#define lv_obj_set_style_shadow_opa(...) ((void)0)
#define lv_obj_set_style_shadow_width(...) ((void)0)
#define lv_obj_set_style_text_line_space(...) ((void)0)
#define lv_obj_set_width(...) ((void)0)
#define lv_obj_center(...) ((void)0)
#define lv_obj_clear_flag(...) ((void)0)
#define lv_obj_set_scroll_dir(...) ((void)0)
#define lv_obj_set_scrollbar_mode(...) ((void)0)
#define lv_label_set_long_mode(...) ((void)0)
#define lv_bar_set_range(...) ((void)0)
#define lv_slider_set_range(o, min, max) (assert((max) > (min)), (o)->maximum = (max))
#define lv_btnmatrix_set_map(o, m) ((o)->map = (m))
#define lv_btnmatrix_set_btn_ctrl_all(...) ((void)0)
#define lv_btnmatrix_set_btn_width(...) ((void)0)
#define lv_btnmatrix_set_one_checked(...) ((void)0)
#define lv_chart_refresh(...) ((void)0)
#define lv_chart_set_div_line_count(...) ((void)0)
#define lv_chart_set_point_count(o, n) (point_count = (n), assert(point_count >= 2 && point_count <= 64))
#define lv_chart_set_range(...) ((void)0)
#define lv_chart_set_type(...) ((void)0)
