/*
 * SPDX-FileCopyrightText: 2026 Espressif Systems (Shanghai) CO LTD
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#include "system_ui_private.h"

#include "esp_check.h"
#include "esp_log.h"
#include "freertos/semphr.h"

#include <string.h>

#define PICKER_TIMEOUT_MS 20000
#define PICKER_RADIUS_PX 14
#define PICKER_BORDER_PX 2
#define PICKER_PAD_PX 8
#define PICKER_ROW_H 30
#define PICKER_ROW_RADIUS_PX 8
#define PICKER_TITLE_GAP_PX 6

#define PICKER_CANCEL_TEXT "Отмена"
#define PICKER_ACTIVE_WIFI "  (сейчас)"
#define PICKER_ACTIVE_RADIO "  (играет)"

typedef struct {
    char names[SYSTEM_UI_PICKER_MAX][SYSTEM_UI_PICKER_NAME_LEN];
} picker_names_t;

static lv_obj_t *s_root;
static lv_obj_t *s_list;
static lv_obj_t *s_rows[SYSTEM_UI_PICKER_MAX + 1];
static lv_timer_t *s_timer;
static picker_names_t s_names;          /* Live copy, touched under the display lock only. */
static picker_names_t s_pending;        /* Written by callers, read by the UI task. */
static SemaphoreHandle_t s_pending_lock;
static system_ui_picker_kind_t s_kind;
static char s_title[SYSTEM_UI_PICKER_TITLE_LEN];
static size_t s_count;
static size_t s_active;
static size_t s_cursor;
static volatile bool s_open;
static system_ui_picker_select_cb_t s_select_cb;
static void *s_select_ctx;

static void picker_timeout_cb(lv_timer_t *timer)
{
    (void)timer;
    s_timer = NULL;
    s_open = false;
    if (s_root) {
        lv_obj_add_flag(s_root, LV_OBJ_FLAG_HIDDEN);
    }
}

static void picker_arm_timeout(void)
{
    if (s_timer) {
        lv_timer_reset(s_timer);
        return;
    }
    s_timer = lv_timer_create(picker_timeout_cb, PICKER_TIMEOUT_MS, NULL);
    if (s_timer) {
        lv_timer_set_repeat_count(s_timer, 1);
    }
}

static void picker_close_locked(void)
{
    s_open = false;
    if (s_timer) {
        lv_timer_delete(s_timer);
        s_timer = NULL;
    }
    if (s_root) {
        lv_obj_add_flag(s_root, LV_OBJ_FLAG_HIDDEN);
    }
}

static void picker_style_rows_locked(void)
{
    for (size_t i = 0; i <= s_count; i++) {
        lv_obj_t *row = s_rows[i];
        lv_obj_t *label = row ? lv_obj_get_child(row, 0) : NULL;
        const bool focused = (i == s_cursor);
        const bool active = (i == s_active && i < s_count);

        if (!row || !label) {
            continue;
        }
        lv_obj_set_style_bg_color(row, system_ui_color(SYSTEM_UI_COLOR_ACCENT), 0);
        lv_obj_set_style_bg_opa(row, focused ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
        lv_obj_set_style_text_color(label,
                                    focused ? system_ui_color(SYSTEM_UI_COLOR_BG)
                                            : system_ui_color(active ? SYSTEM_UI_COLOR_OK : SYSTEM_UI_COLOR_TEXT),
                                    0);
    }
    if (s_cursor <= s_count && s_rows[s_cursor]) {
        lv_obj_scroll_to_view(s_rows[s_cursor], LV_ANIM_OFF);
    }
}

static esp_err_t picker_build_locked(void)
{
    lv_obj_t *title;
    const char *active_suffix = s_kind == SYSTEM_UI_PICKER_RADIO ? PICKER_ACTIVE_RADIO : PICKER_ACTIVE_WIFI;

    if (s_root) {
        lv_obj_delete(s_root);
        s_root = NULL;
        s_list = NULL;
        memset(s_rows, 0, sizeof(s_rows));
    }
    s_root = lv_obj_create(lv_layer_top());
    ESP_RETURN_ON_FALSE(s_root != NULL, ESP_ERR_NO_MEM, SYSTEM_UI_TAG, "create picker failed");
    lv_obj_set_size(s_root, (int32_t)s_ui.width, (int32_t)s_ui.height);
    lv_obj_align(s_root, LV_ALIGN_CENTER, 0, 0);
    lv_obj_set_style_radius(s_root, PICKER_RADIUS_PX, 0);
    lv_obj_set_style_bg_color(s_root, system_ui_color(SYSTEM_UI_COLOR_BG), 0);
    lv_obj_set_style_bg_opa(s_root, LV_OPA_COVER, 0);
    lv_obj_set_style_border_color(s_root, system_ui_color(SYSTEM_UI_COLOR_NEON_PINK), 0);
    lv_obj_set_style_border_width(s_root, PICKER_BORDER_PX, 0);
    lv_obj_set_style_pad_all(s_root, PICKER_PAD_PX, 0);
    lv_obj_set_flex_flow(s_root, LV_FLEX_FLOW_COLUMN);
    lv_obj_clear_flag(s_root, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);

    title = lv_label_create(s_root);
    ESP_RETURN_ON_FALSE(title != NULL, ESP_ERR_NO_MEM, SYSTEM_UI_TAG, "create picker title failed");
    lv_label_set_text(title, s_title);
    lv_obj_set_style_text_color(title, system_ui_color(SYSTEM_UI_COLOR_NEON_PINK), 0);
    lv_obj_set_style_pad_bottom(title, PICKER_TITLE_GAP_PX, 0);
    system_ui_apply_tagline_font(title);

    /* The list scrolls: a radio playlist is longer than the 240 px screen. */
    s_list = lv_obj_create(s_root);
    ESP_RETURN_ON_FALSE(s_list != NULL, ESP_ERR_NO_MEM, SYSTEM_UI_TAG, "create picker list failed");
    lv_obj_set_width(s_list, lv_pct(100));
    lv_obj_set_flex_grow(s_list, 1);
    lv_obj_set_style_bg_opa(s_list, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(s_list, 0, 0);
    lv_obj_set_style_pad_all(s_list, 0, 0);
    lv_obj_set_flex_flow(s_list, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_scrollbar_mode(s_list, LV_SCROLLBAR_MODE_OFF);
    lv_obj_clear_flag(s_list, LV_OBJ_FLAG_CLICKABLE);

    for (size_t i = 0; i <= s_count; i++) {
        lv_obj_t *row = lv_obj_create(s_list);
        lv_obj_t *label;

        ESP_RETURN_ON_FALSE(row != NULL, ESP_ERR_NO_MEM, SYSTEM_UI_TAG, "create picker row failed");
        lv_obj_set_size(row, lv_pct(100), PICKER_ROW_H);
        lv_obj_set_style_radius(row, PICKER_ROW_RADIUS_PX, 0);
        lv_obj_set_style_border_width(row, 0, 0);
        lv_obj_set_style_pad_hor(row, PICKER_PAD_PX, 0);
        lv_obj_set_style_pad_ver(row, 0, 0);
        lv_obj_clear_flag(row, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
        label = lv_label_create(row);
        ESP_RETURN_ON_FALSE(label != NULL, ESP_ERR_NO_MEM, SYSTEM_UI_TAG, "create picker label failed");
        lv_obj_align(label, LV_ALIGN_LEFT_MID, 0, 0);
        lv_label_set_long_mode(label, LV_LABEL_LONG_DOT);
        lv_obj_set_width(label, lv_pct(100));
        system_ui_apply_tagline_font(label);
        if (i < s_count) {
            lv_label_set_text_fmt(label, "%s%s", s_names.names[i], i == s_active ? active_suffix : "");
        } else {
            lv_label_set_text(label, PICKER_CANCEL_TEXT);
        }
        s_rows[i] = row;
    }
    return ESP_OK;
}

void system_ui_picker_show_locked(const system_ui_work_event_t *event)
{
    size_t count = event->picker.count;

    if (count > SYSTEM_UI_PICKER_MAX) {
        count = SYSTEM_UI_PICKER_MAX;
    }
    if (count == 0 || !s_pending_lock) {
        return;
    }
    xSemaphoreTake(s_pending_lock, portMAX_DELAY);
    memcpy(&s_names, &s_pending, sizeof(s_names));
    xSemaphoreGive(s_pending_lock);
    s_kind = event->picker.kind;
    strlcpy(s_title, event->picker.title, sizeof(s_title));
    s_count = count;
    s_active = event->picker.active;
    s_cursor = s_active < count ? s_active : 0;
    if (picker_build_locked() != ESP_OK) {
        return;
    }
    picker_style_rows_locked();
    s_open = true;
    picker_arm_timeout();
}

int system_ui_picker_navigate_locked(system_ui_nav_t nav)
{
    if (!s_open || !s_root) {
        return SYSTEM_UI_PICKER_NOT_HANDLED;
    }
    picker_arm_timeout();
    if (nav == SYSTEM_UI_NAV_NEXT) {
        s_cursor = (s_cursor + 1) % (s_count + 1);
        picker_style_rows_locked();
        return SYSTEM_UI_PICKER_HANDLED;
    }
    {
        const size_t chosen = s_cursor;

        picker_close_locked();
        return chosen < s_count ? (int)chosen : SYSTEM_UI_PICKER_HANDLED;
    }
}

void system_ui_picker_delete_locked(void)
{
    if (s_timer) {
        lv_timer_delete(s_timer);
        s_timer = NULL;
    }
    if (s_root) {
        lv_obj_delete(s_root);
    }
    s_root = NULL;
    s_list = NULL;
    memset(s_rows, 0, sizeof(s_rows));
    s_open = false;
}

void system_ui_picker_call_select(size_t index)
{
    if (s_select_cb) {
        s_select_cb(s_kind, index, s_select_ctx);
    }
}

esp_err_t system_ui_post_picker(system_ui_picker_kind_t kind, const char *title,
                                const char *const *names, size_t count, size_t active)
{
    system_ui_work_event_t event = {
        .type = SYSTEM_UI_WORK_EVENT_PICKER,
    };

    ESP_RETURN_ON_FALSE(s_ui.started, ESP_ERR_INVALID_STATE, SYSTEM_UI_TAG, "runtime not started");
    ESP_RETURN_ON_FALSE(names && count > 0, ESP_ERR_INVALID_ARG, SYSTEM_UI_TAG, "no entries");
    if (!s_pending_lock) {
        s_pending_lock = xSemaphoreCreateMutex();
        ESP_RETURN_ON_FALSE(s_pending_lock != NULL, ESP_ERR_NO_MEM, SYSTEM_UI_TAG, "picker lock failed");
    }
    event.generation = s_ui.generation;
    event.picker.kind = kind;
    event.picker.count = count > SYSTEM_UI_PICKER_MAX ? SYSTEM_UI_PICKER_MAX : count;
    event.picker.active = active;
    strlcpy(event.picker.title, title ? title : "", sizeof(event.picker.title));
    xSemaphoreTake(s_pending_lock, portMAX_DELAY);
    for (size_t i = 0; i < event.picker.count; i++) {
        strlcpy(s_pending.names[i], names[i] ? names[i] : "", SYSTEM_UI_PICKER_NAME_LEN);
    }
    xSemaphoreGive(s_pending_lock);
    return system_ui_post_work_event(&event, 0);
}

bool system_ui_picker_is_open(void)
{
    return s_open;
}

esp_err_t system_ui_set_picker_callback(system_ui_picker_select_cb_t cb, void *user_ctx)
{
    s_select_cb = cb;
    s_select_ctx = user_ctx;
    return ESP_OK;
}
