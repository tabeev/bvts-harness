/* SPDX-FileCopyrightText: 2026 Espressif Systems (Shanghai) CO LTD
 * SPDX-License-Identifier: Apache-2.0 */
#pragma once

#include <stdbool.h>

#include "esp_err.h"

typedef struct radio_mode_t *radio_mode_handle_t;

/**
 * Called from the radio task whenever playback starts (true) or stops (false).
 * station is the current station name (never NULL, valid only during the call).
 */
typedef void (*radio_mode_state_cb_t)(bool playing, const char *station, void *user_ctx);

typedef struct {
    int button_gpio;  /* Active-low play/stop button. */
    int next_button_gpio;  /* Active-low next-station button, -1 = none. */
    /* Optional hooks on the next-station button. A click the hook consumes (returns true) does not
     * switch the station; a long press only calls next_long_cb. Called from the button task. */
    bool (*next_click_cb)(void *user_ctx);
    void (*next_long_cb)(void *user_ctx);
    void *next_cb_ctx;
    radio_mode_state_cb_t state_cb;   /* Optional. */
    void *state_cb_ctx;
} radio_mode_config_t;

esp_err_t radio_mode_create(const radio_mode_config_t *config,
                            radio_mode_handle_t *ret_handle);
void radio_mode_delete(radio_mode_handle_t handle);
