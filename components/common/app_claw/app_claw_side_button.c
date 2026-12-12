/*
 * SPDX-FileCopyrightText: 2026 Espressif Systems (Shanghai) CO LTD
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#include "app_claw_side_button.h"

#include "sdkconfig.h"

#include "audio_hub.h"
#include "audio_mixer.h"
#include "button_gpio.h"
#include "esp_check.h"
#include "esp_log.h"
#include "iot_button.h"
#include "system_ui.h"
#include "wifi_manager.h"

#define SIDE_BUTTON_ACTIVE_LEVEL 0
#define SIDE_BUTTON_LONG_PRESS_MS 1500
#define SIDE_WIFI_PICKER_TITLE "Сеть Wi-Fi"

/* Output volume steps in percent; one click moves to the next, the last wraps to the first. */
static const int s_volume_steps[] = { 20, 40, 60, 80, 100 };

static const char *TAG = "app_claw_side";

#if CONFIG_APP_CLAW_SIDE_BUTTON_GPIO >= 0
static button_handle_t s_side_button;

static int next_volume(int current)
{
    for (size_t i = 0; i < sizeof(s_volume_steps) / sizeof(s_volume_steps[0]); i++) {
        if (s_volume_steps[i] > current) {
            return s_volume_steps[i];
        }
    }
    return s_volume_steps[0];
}

static void cycle_volume(void)
{
    audio_mixer_handle_t mixer = NULL;
    int volume = 0;

    if (audio_hub_get_mixer(&mixer) != ESP_OK || audio_mixer_get_output_volume(mixer, &volume) != ESP_OK) {
        ESP_LOGW(TAG, "Volume unavailable: audio output is not running");
        return;
    }
    volume = next_volume(volume);
    if (audio_mixer_set_output_volume(mixer, volume) != ESP_OK) {
        return;
    }
    ESP_LOGI(TAG, "Volume %d%%", volume);
    (void)system_ui_show_volume(volume);
}

static void side_click_cb(void *button, void *user_ctx)
{
    (void)button;
    (void)user_ctx;
    if (system_ui_picker_is_open()) {
        (void)system_ui_navigate(SYSTEM_UI_NAV_NEXT);
        return;
    }
    cycle_volume();
}

static void side_long_cb(void *button, void *user_ctx)
{
    static char s_names[SYSTEM_UI_PICKER_MAX][33];
    const char *list[SYSTEM_UI_PICKER_MAX];
    size_t active = 0;
    size_t count;

    (void)button;
    (void)user_ctx;
    if (system_ui_picker_is_open()) {
        (void)system_ui_navigate(SYSTEM_UI_NAV_SELECT);
        return;
    }
    count = wifi_manager_get_networks(s_names, SYSTEM_UI_PICKER_MAX, &active);
    for (size_t i = 0; i < count; i++) {
        list[i] = s_names[i];
    }
    if (count > 0) {
        (void)system_ui_show_picker(SYSTEM_UI_PICKER_WIFI, SIDE_WIFI_PICKER_TITLE, list, count, active);
    }
}
#endif

esp_err_t app_claw_side_button_start(void)
{
#if CONFIG_APP_CLAW_SIDE_BUTTON_GPIO >= 0
    const button_config_t button_config = {
        .long_press_time = SIDE_BUTTON_LONG_PRESS_MS,
    };
    const button_gpio_config_t gpio_config = {
        .gpio_num = CONFIG_APP_CLAW_SIDE_BUTTON_GPIO,
        .active_level = SIDE_BUTTON_ACTIVE_LEVEL,
    };

    if (s_side_button) {
        return ESP_OK;
    }
    ESP_RETURN_ON_ERROR(iot_button_new_gpio_device(&button_config, &gpio_config, &s_side_button),
                        TAG, "create side button failed");
    ESP_RETURN_ON_ERROR(iot_button_register_cb(s_side_button, BUTTON_SINGLE_CLICK, NULL, side_click_cb, NULL),
                        TAG, "register click failed");
    ESP_RETURN_ON_ERROR(iot_button_register_cb(s_side_button, BUTTON_LONG_PRESS_START, NULL, side_long_cb, NULL),
                        TAG, "register long press failed");
    ESP_LOGI(TAG, "Side button on GPIO%d (click: volume, long press: Wi-Fi)", CONFIG_APP_CLAW_SIDE_BUTTON_GPIO);
#endif
    return ESP_OK;
}
