/*
 * SPDX-FileCopyrightText: 2026 Espressif Systems (Shanghai) CO LTD
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#pragma once

#include <stdbool.h>

#include "esp_err.h"
#include "system_ui_types.h"

#ifdef __cplusplus
extern "C" {
#endif

esp_err_t system_ui_start(const system_ui_config_t *config);
void system_ui_stop(void);
bool system_ui_is_started(void);

esp_err_t system_ui_show_home(void);
/* Reload immediately or defer until the exclusive display session exits. */
esp_err_t system_ui_reload_home(void);
esp_err_t system_ui_set_callbacks(const system_ui_callbacks_t *callbacks, void *user_ctx);
esp_err_t system_ui_update_network(const system_ui_network_state_t *state);
esp_err_t system_ui_set_activity(bool active);
/* Show the agent state under the date. text may be NULL to use the default label. */
esp_err_t system_ui_set_agent_state(system_ui_agent_state_t state, const char *text);
/* Status chip next to the Wi-Fi chip, e.g. ("TG", true). NULL or "" name hides it. */
esp_err_t system_ui_set_service_status(const char *name, bool ok);
esp_err_t system_ui_show_task_panel(bool visible);
esp_err_t system_ui_refresh_tasks(void);
/* Voice caption card (what the user said / what the agent answered); hides itself after a while. */
esp_err_t system_ui_show_caption(system_ui_caption_who_t who, const char *text);
/* "Now playing" chip in the status bar. station may be NULL; playing=false hides the chip. */
esp_err_t system_ui_set_radio(bool playing, const char *station);
/* Short volume toast (0..100). */
esp_err_t system_ui_show_volume(int percent);
/* Button-style navigation for boards without touch. Non-blocking. */
esp_err_t system_ui_navigate(system_ui_nav_t nav);
/* Full-screen list chooser: NEXT moves the cursor, SELECT confirms (the last row cancels).
 * active marks the current entry (>= count marks none). Names are copied. */
esp_err_t system_ui_show_picker(system_ui_picker_kind_t kind, const char *title,
                                const char *const *names, size_t count, size_t active);
bool system_ui_picker_is_open(void);
esp_err_t system_ui_set_picker_callback(system_ui_picker_select_cb_t cb, void *user_ctx);
void system_ui_click_feedback(void);

#ifdef __cplusplus
}
#endif
