/* SPDX-FileCopyrightText: 2026 Espressif Systems (Shanghai) CO LTD
 * SPDX-License-Identifier: Apache-2.0 */
#pragma once

#include <stdbool.h>
#include <stddef.h>

#include "esp_err.h"

#define RADIO_MODE_NAME_MAX 32
#define RADIO_MODE_NO_STATION ((size_t)-1)

typedef struct radio_mode_t *radio_mode_handle_t;

/**
 * Called from the radio task whenever playback starts (true) or stops (false).
 * station is the current station name (never NULL, valid only during the call).
 */
typedef void (*radio_mode_state_cb_t)(bool playing, const char *station, void *user_ctx);

typedef struct {
    int button_gpio;  /* Active-low play/stop button. */
    /* Optional hooks on that button, called from the button task. A click the hook consumes
     * (returns true) does not toggle the radio; a long press only calls long_cb. */
    bool (*click_cb)(void *user_ctx);
    void (*long_cb)(void *user_ctx);
    void *cb_ctx;
    radio_mode_state_cb_t state_cb;   /* Optional. */
    void *state_cb_ctx;
} radio_mode_config_t;

esp_err_t radio_mode_create(const radio_mode_config_t *config,
                            radio_mode_handle_t *ret_handle);
void radio_mode_delete(radio_mode_handle_t handle);

/**
 * Read the station list (names only) fresh from storage. Returns how many names were written;
 * *playing receives the index of the playing station or RADIO_MODE_NO_STATION when stopped.
 */
size_t radio_mode_list_stations(radio_mode_handle_t handle,
                                char names[][RADIO_MODE_NAME_MAX],
                                size_t max,
                                size_t *playing);
/** Switch to (and start) the station at index of radio_mode_list_stations(). Non-blocking. */
esp_err_t radio_mode_play_station(radio_mode_handle_t handle, size_t index);
