/*
 * SPDX-FileCopyrightText: 2026 Espressif Systems (Shanghai) CO LTD
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#pragma once

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Start the side button (no-op unless APP_CLAW_SIDE_BUTTON_GPIO >= 0): a click cycles the output
 * volume, or moves the cursor of an open picker; a long press opens the Wi-Fi picker, or confirms
 * the highlighted entry of an open picker.
 */
esp_err_t app_claw_side_button_start(void);

#ifdef __cplusplus
}
#endif
