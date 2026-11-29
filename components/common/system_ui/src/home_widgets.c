/*
 * SPDX-FileCopyrightText: 2026 Espressif Systems (Shanghai) CO LTD
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#include "system_ui_private.h"

#include <string.h>

#include "esp_check.h"

#define EQ_BOX_W 16
#define EQ_BOX_H 14
#define EQ_BAR_W 4
#define EQ_BAR_STEP 6
#define EQ_BAR_MIN_H 4
#define EQ_BAR_RADIUS 2
#define EQ_ANIM_BASE_MS 240
#define EQ_ANIM_STEP_MS 90

#define WIFI_BAR_HEIGHT_STEP 4
#define WIFI_BAR_MIN_H 4

#define CAPTION_HIDE_MS 10000
#define CAPTION_PAD_PX 10
#define CAPTION_RADIUS_PX 14
#define CAPTION_BORDER_PX 2
#define CAPTION_WHO_GAP_PX 2
#define CAPTION_WHO_USER "ты"
#define CAPTION_WHO_AGENT "агент"

#define VOLUME_HIDE_MS 1500
#define VOLUME_W_PCT 72
#define VOLUME_BAR_H 8
#define VOLUME_PAD_X 14
#define VOLUME_PAD_Y 8
#define VOLUME_GAP_PX 10
#define VOLUME_RADIUS_PX 16
#define VOLUME_LABEL_W 44
#define VOLUME_MAX 100

static void eq_exec_cb(void *obj, int32_t value)
{
    lv_obj_set_height((lv_obj_t *)obj, value);
}

static lv_obj_t *widget_make_box(lv_obj_t *parent, int32_t w, int32_t h)
{
    lv_obj_t *box = lv_obj_create(parent);

    if (!box) {
        return NULL;
    }
    lv_obj_set_size(box, w, h);
    lv_obj_set_style_bg_opa(box, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(box, 0, 0);
    lv_obj_set_style_pad_all(box, 0, 0);
    lv_obj_clear_flag(box, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    return box;
}

static esp_err_t chip_add_bars_locked(system_ui_chip_t *chip, int32_t bar_h_step)
{
    chip->icon_box = widget_make_box(chip->obj, EQ_BOX_W, EQ_BOX_H);
    ESP_RETURN_ON_FALSE(chip->icon_box != NULL, ESP_ERR_NO_MEM, SYSTEM_UI_TAG, "create chip icon failed");
    lv_obj_move_to_index(chip->icon_box, 0);
    lv_obj_add_flag(chip->icon_box, LV_OBJ_FLAG_HIDDEN);

    for (int32_t i = 0; i < SYSTEM_UI_EQ_BARS; i++) {
        lv_obj_t *bar = lv_obj_create(chip->icon_box);

        ESP_RETURN_ON_FALSE(bar != NULL, ESP_ERR_NO_MEM, SYSTEM_UI_TAG, "create chip bar failed");
        lv_obj_set_size(bar, EQ_BAR_W, bar_h_step > 0 ? WIFI_BAR_MIN_H + i * bar_h_step : EQ_BAR_MIN_H);
        lv_obj_set_style_radius(bar, EQ_BAR_RADIUS, 0);
        lv_obj_set_style_border_width(bar, 0, 0);
        lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, 0);
        lv_obj_clear_flag(bar, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
        lv_obj_align(bar, LV_ALIGN_BOTTOM_LEFT, i * EQ_BAR_STEP, 0);
        chip->bars[i] = bar;
    }
    return ESP_OK;
}

esp_err_t system_ui_chip_add_eq_locked(system_ui_chip_t *chip)
{
    return chip_add_bars_locked(chip, 0);
}

void system_ui_chip_eq_set_locked(system_ui_chip_t *chip, bool active, uint32_t color)
{
    if (!chip || !chip->icon_box) {
        return;
    }
    for (int32_t i = 0; i < SYSTEM_UI_EQ_BARS; i++) {
        lv_anim_delete(chip->bars[i], eq_exec_cb);
    }
    if (!active) {
        lv_obj_add_flag(chip->icon_box, LV_OBJ_FLAG_HIDDEN);
        if (chip->dot) {
            lv_obj_remove_flag(chip->dot, LV_OBJ_FLAG_HIDDEN);
        }
        return;
    }
    lv_obj_remove_flag(chip->icon_box, LV_OBJ_FLAG_HIDDEN);
    if (chip->dot) {
        lv_obj_add_flag(chip->dot, LV_OBJ_FLAG_HIDDEN);
    }
    for (int32_t i = 0; i < SYSTEM_UI_EQ_BARS; i++) {
        lv_anim_t anim;

        lv_obj_set_style_bg_color(chip->bars[i], system_ui_color(color), 0);
        lv_anim_init(&anim);
        lv_anim_set_var(&anim, chip->bars[i]);
        lv_anim_set_exec_cb(&anim, eq_exec_cb);
        lv_anim_set_values(&anim, EQ_BAR_MIN_H, EQ_BOX_H);
        lv_anim_set_duration(&anim, EQ_ANIM_BASE_MS + i * EQ_ANIM_STEP_MS);
        lv_anim_set_reverse_duration(&anim, EQ_ANIM_BASE_MS + (SYSTEM_UI_EQ_BARS - i) * EQ_ANIM_STEP_MS);
        lv_anim_set_repeat_count(&anim, LV_ANIM_REPEAT_INFINITE);
        lv_anim_start(&anim);
    }
}

esp_err_t system_ui_chip_add_wifi_icon_locked(system_ui_chip_t *chip)
{
    ESP_RETURN_ON_ERROR(chip_add_bars_locked(chip, WIFI_BAR_HEIGHT_STEP), SYSTEM_UI_TAG, "wifi icon failed");
    lv_obj_remove_flag(chip->icon_box, LV_OBJ_FLAG_HIDDEN);
    return ESP_OK;
}

void system_ui_chip_wifi_icon_set_locked(system_ui_chip_t *chip, uint32_t color, int lit_bars)
{
    if (!chip || !chip->icon_box) {
        return;
    }
    for (int32_t i = 0; i < SYSTEM_UI_EQ_BARS; i++) {
        lv_obj_set_style_bg_color(chip->bars[i],
                                  system_ui_color(i < lit_bars ? color : SYSTEM_UI_COLOR_LINE), 0);
    }
}

/* ---------------------------------------------------------------- caption */

static void caption_timer_cb(lv_timer_t *timer)
{
    (void)timer;
    s_ui.caption_timer = NULL;
    if (s_ui.caption_panel) {
        lv_obj_add_flag(s_ui.caption_panel, LV_OBJ_FLAG_HIDDEN);
    }
}

static esp_err_t caption_ensure_locked(void)
{
    int32_t y = 0;
    int32_t h = 0;
    int32_t inner_w;

    if (s_ui.caption_panel) {
        return ESP_OK;
    }
    ESP_RETURN_ON_FALSE(s_ui.home_tile != NULL, ESP_ERR_INVALID_STATE, SYSTEM_UI_TAG, "no home tile");
    system_ui_home_content_area(&y, &h);
    inner_w = (int32_t)s_ui.width - system_ui_clamp_i32((int32_t)s_ui.width / 16, 14, 30) * 2 - CAPTION_PAD_PX * 2;

    s_ui.caption_panel = lv_obj_create(s_ui.home_tile);
    ESP_RETURN_ON_FALSE(s_ui.caption_panel != NULL, ESP_ERR_NO_MEM, SYSTEM_UI_TAG, "create caption failed");
    lv_obj_set_size(s_ui.caption_panel, inner_w + CAPTION_PAD_PX * 2, h);
    lv_obj_align(s_ui.caption_panel, LV_ALIGN_TOP_MID, 0, y);
    lv_obj_set_style_radius(s_ui.caption_panel, CAPTION_RADIUS_PX, 0);
    lv_obj_set_style_bg_color(s_ui.caption_panel, system_ui_color(SYSTEM_UI_COLOR_SURFACE), 0);
    lv_obj_set_style_bg_opa(s_ui.caption_panel, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(s_ui.caption_panel, CAPTION_BORDER_PX, 0);
    lv_obj_set_style_pad_all(s_ui.caption_panel, CAPTION_PAD_PX, 0);
    lv_obj_clear_flag(s_ui.caption_panel, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);

    s_ui.caption_who_label = lv_label_create(s_ui.caption_panel);
    ESP_RETURN_ON_FALSE(s_ui.caption_who_label != NULL, ESP_ERR_NO_MEM, SYSTEM_UI_TAG, "create caption who failed");
    system_ui_apply_tagline_font(s_ui.caption_who_label);
    lv_obj_align(s_ui.caption_who_label, LV_ALIGN_TOP_LEFT, 0, 0);

    s_ui.caption_text_label = lv_label_create(s_ui.caption_panel);
    ESP_RETURN_ON_FALSE(s_ui.caption_text_label != NULL, ESP_ERR_NO_MEM, SYSTEM_UI_TAG, "create caption text failed");
    system_ui_apply_tagline_font(s_ui.caption_text_label);
    lv_obj_set_style_text_color(s_ui.caption_text_label, system_ui_color(SYSTEM_UI_COLOR_TEXT), 0);
    lv_label_set_long_mode(s_ui.caption_text_label, LV_LABEL_LONG_DOT);
    lv_obj_set_size(s_ui.caption_text_label, inner_w,
                    h - CAPTION_PAD_PX * 2 - (int32_t)lv_font_get_line_height(
                        s_ui.tagline_font ? s_ui.tagline_font : s_ui.font) - CAPTION_WHO_GAP_PX);
    lv_obj_align(s_ui.caption_text_label, LV_ALIGN_BOTTOM_LEFT, 0, 0);
    lv_obj_add_flag(s_ui.caption_panel, LV_OBJ_FLAG_HIDDEN);
    return ESP_OK;
}

void system_ui_caption_show_locked(system_ui_caption_who_t who, const char *text)
{
    uint32_t color = who == SYSTEM_UI_CAPTION_USER ? SYSTEM_UI_COLOR_ACCENT : SYSTEM_UI_COLOR_NEON_PINK;

    if (!text || !text[0] || caption_ensure_locked() != ESP_OK) {
        return;
    }
    lv_label_set_text(s_ui.caption_who_label, who == SYSTEM_UI_CAPTION_USER ? CAPTION_WHO_USER : CAPTION_WHO_AGENT);
    lv_obj_set_style_text_color(s_ui.caption_who_label, system_ui_color(color), 0);
    lv_obj_set_style_border_color(s_ui.caption_panel, system_ui_color(color), 0);
    lv_label_set_text(s_ui.caption_text_label, text);
    lv_obj_remove_flag(s_ui.caption_panel, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(s_ui.caption_panel);

    if (s_ui.caption_timer) {
        lv_timer_delete(s_ui.caption_timer);
    }
    s_ui.caption_timer = lv_timer_create(caption_timer_cb, CAPTION_HIDE_MS, NULL);
    if (s_ui.caption_timer) {
        lv_timer_set_repeat_count(s_ui.caption_timer, 1);
    }
}

/* ----------------------------------------------------------------- volume */

static void volume_timer_cb(lv_timer_t *timer)
{
    (void)timer;
    s_ui.volume_timer = NULL;
    if (s_ui.volume_root) {
        lv_obj_add_flag(s_ui.volume_root, LV_OBJ_FLAG_HIDDEN);
    }
}

static esp_err_t volume_ensure_locked(void)
{
    if (s_ui.volume_root) {
        return ESP_OK;
    }
    s_ui.volume_root = lv_obj_create(lv_layer_top());
    ESP_RETURN_ON_FALSE(s_ui.volume_root != NULL, ESP_ERR_NO_MEM, SYSTEM_UI_TAG, "create volume failed");
    lv_obj_set_size(s_ui.volume_root, (int32_t)s_ui.width * VOLUME_W_PCT / 100, LV_SIZE_CONTENT);
    lv_obj_align(s_ui.volume_root, LV_ALIGN_BOTTOM_MID, 0, -system_ui_home_bottom_inset());
    lv_obj_set_style_radius(s_ui.volume_root, VOLUME_RADIUS_PX, 0);
    lv_obj_set_style_bg_color(s_ui.volume_root, system_ui_color(SYSTEM_UI_COLOR_SURFACE), 0);
    lv_obj_set_style_bg_opa(s_ui.volume_root, LV_OPA_COVER, 0);
    lv_obj_set_style_border_color(s_ui.volume_root, system_ui_color(SYSTEM_UI_COLOR_NEON_PINK), 0);
    lv_obj_set_style_border_width(s_ui.volume_root, 2, 0);
    lv_obj_set_style_pad_hor(s_ui.volume_root, VOLUME_PAD_X, 0);
    lv_obj_set_style_pad_ver(s_ui.volume_root, VOLUME_PAD_Y, 0);
    lv_obj_set_style_pad_column(s_ui.volume_root, VOLUME_GAP_PX, 0);
    lv_obj_set_flex_flow(s_ui.volume_root, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(s_ui.volume_root, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_clear_flag(s_ui.volume_root, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);

    s_ui.volume_bar = lv_bar_create(s_ui.volume_root);
    ESP_RETURN_ON_FALSE(s_ui.volume_bar != NULL, ESP_ERR_NO_MEM, SYSTEM_UI_TAG, "create volume bar failed");
    lv_bar_set_range(s_ui.volume_bar, 0, VOLUME_MAX);
    lv_obj_set_height(s_ui.volume_bar, VOLUME_BAR_H);
    lv_obj_set_flex_grow(s_ui.volume_bar, 1);
    lv_obj_set_style_bg_color(s_ui.volume_bar, system_ui_color(SYSTEM_UI_COLOR_LINE), 0);
    lv_obj_set_style_bg_color(s_ui.volume_bar, system_ui_color(SYSTEM_UI_COLOR_NEON_PINK), LV_PART_INDICATOR);

    s_ui.volume_label = lv_label_create(s_ui.volume_root);
    ESP_RETURN_ON_FALSE(s_ui.volume_label != NULL, ESP_ERR_NO_MEM, SYSTEM_UI_TAG, "create volume label failed");
    lv_obj_set_width(s_ui.volume_label, VOLUME_LABEL_W);
    lv_obj_set_style_text_align(s_ui.volume_label, LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_set_style_text_color(s_ui.volume_label, system_ui_color(SYSTEM_UI_COLOR_TEXT), 0);
    system_ui_apply_tagline_font(s_ui.volume_label);
    lv_obj_add_flag(s_ui.volume_root, LV_OBJ_FLAG_HIDDEN);
    return ESP_OK;
}

void system_ui_volume_show_locked(int percent)
{
    if (volume_ensure_locked() != ESP_OK) {
        return;
    }
    percent = (int)system_ui_clamp_i32(percent, 0, VOLUME_MAX);
    lv_bar_set_value(s_ui.volume_bar, percent, LV_ANIM_OFF);
    lv_label_set_text_fmt(s_ui.volume_label, "%d%%", percent);
    lv_obj_remove_flag(s_ui.volume_root, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(s_ui.volume_root);

    if (s_ui.volume_timer) {
        lv_timer_delete(s_ui.volume_timer);
    }
    s_ui.volume_timer = lv_timer_create(volume_timer_cb, VOLUME_HIDE_MS, NULL);
    if (s_ui.volume_timer) {
        lv_timer_set_repeat_count(s_ui.volume_timer, 1);
    }
}

/* -------------------------------------------------------------- lifecycle */

/* Called when the home screen objects are deleted; the caption lives on the home tile. */
void system_ui_widgets_home_deleted_locked(void)
{
    if (s_ui.caption_timer) {
        lv_timer_delete(s_ui.caption_timer);
        s_ui.caption_timer = NULL;
    }
    s_ui.caption_panel = NULL;
    s_ui.caption_who_label = NULL;
    s_ui.caption_text_label = NULL;
}

void system_ui_widgets_delete_locked(void)
{
    if (s_ui.volume_timer) {
        lv_timer_delete(s_ui.volume_timer);
        s_ui.volume_timer = NULL;
    }
    if (s_ui.volume_root) {
        lv_obj_delete(s_ui.volume_root);
    }
    s_ui.volume_root = NULL;
    s_ui.volume_bar = NULL;
    s_ui.volume_label = NULL;
}

esp_err_t system_ui_post_caption(system_ui_caption_who_t who, const char *text)
{
    system_ui_work_event_t event = {
        .type = SYSTEM_UI_WORK_EVENT_CAPTION,
    };

    ESP_RETURN_ON_FALSE(s_ui.started, ESP_ERR_INVALID_STATE, SYSTEM_UI_TAG, "runtime not started");
    event.generation = s_ui.generation;
    event.caption.who = who;
    strlcpy(event.caption.text, text ? text : "", sizeof(event.caption.text));
    return system_ui_post_work_event(&event, 0);
}

esp_err_t system_ui_post_radio(bool playing, const char *station)
{
    system_ui_work_event_t event = {
        .type = SYSTEM_UI_WORK_EVENT_RADIO,
    };

    ESP_RETURN_ON_FALSE(s_ui.started, ESP_ERR_INVALID_STATE, SYSTEM_UI_TAG, "runtime not started");
    event.generation = s_ui.generation;
    event.radio.playing = playing;
    strlcpy(event.radio.station, station ? station : "", sizeof(event.radio.station));
    return system_ui_post_work_event(&event, 0);
}

esp_err_t system_ui_post_volume(int percent)
{
    system_ui_work_event_t event = {
        .type = SYSTEM_UI_WORK_EVENT_VOLUME,
    };

    ESP_RETURN_ON_FALSE(s_ui.started, ESP_ERR_INVALID_STATE, SYSTEM_UI_TAG, "runtime not started");
    event.generation = s_ui.generation;
    event.volume_percent = percent;
    return system_ui_post_work_event(&event, 0);
}
