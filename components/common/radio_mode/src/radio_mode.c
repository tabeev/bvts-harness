/* SPDX-FileCopyrightText: 2026 Espressif Systems (Shanghai) CO LTD
 * SPDX-License-Identifier: Apache-2.0 */
#include "radio_mode.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "audio_hub.h"
#include "audio_mixer.h"
#include "audio_playback.h"
#include "button_gpio.h"
#include "claw_paths.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "iot_button.h"

#define RADIO_STATION_FILE "radio/station.url"
#define RADIO_STATIONS_FILE "radio/stations.txt"
#define RADIO_STATIONS_MAX 24
#define RADIO_NAME_MAX 32
#define RADIO_DEFAULT_NAME "Radio"
#define RADIO_LINE_MAX 640
#define RADIO_URL_MAX 512
#define RADIO_TASK_STACK 6144
#define RADIO_TASK_PRIORITY 4
#define RADIO_MIXER_WRITE_MAX 4096

typedef enum { RADIO_TOGGLE, RADIO_NEXT, RADIO_EXIT } radio_command_t;

typedef struct {
    char name[RADIO_NAME_MAX];
    char url[RADIO_URL_MAX];
} radio_station_t;

struct radio_mode_t {
    button_handle_t button;
    button_handle_t next_button;
    radio_station_t *stations;  /* RADIO_STATIONS_MAX entries, owned. */
    size_t station_count;
    size_t station_index;
    QueueHandle_t commands;
    SemaphoreHandle_t exited;
    TaskHandle_t task;
    audio_mixer_track_handle_t track;
    audio_playback_handle_t player;
    radio_mode_state_cb_t state_cb;
    void *state_cb_ctx;
    bool (*next_click_cb)(void *user_ctx);
    void (*next_long_cb)(void *user_ctx);
    void *next_cb_ctx;
};

static const char *TAG = "radio_mode";

static bool url_is_valid(const char *url)
{
    return (strncmp(url, "http://", 7) == 0 || strncmp(url, "https://", 8) == 0) &&
           strpbrk(url, " \t") == NULL;
}

static char *trim(char *text)
{
    char *end;
    while (*text == ' ' || *text == '\t') {
        text++;
    }
    end = text + strlen(text);
    while (end > text && (end[-1] == ' ' || end[-1] == '\t' || end[-1] == '\r' || end[-1] == '\n')) {
        *--end = '\0';
    }
    return text;
}

/* One "name|url" or bare "url" line; returns false for blanks, comments and bad URLs. */
static bool parse_station_line(char *line, size_t index, radio_station_t *station)
{
    char *name = NULL;
    char *url = trim(line);
    char *bar;

    if (url[0] == '\0' || url[0] == '#') {
        return false;
    }
    bar = strchr(url, '|');
    if (bar) {
        *bar = '\0';
        name = trim(url);
        url = trim(bar + 1);
    }
    if (!url_is_valid(url) || strlen(url) >= sizeof(station->url)) {
        return false;
    }
    strlcpy(station->url, url, sizeof(station->url));
    if (name && name[0]) {
        strlcpy(station->name, name, sizeof(station->name));
    } else {
        snprintf(station->name, sizeof(station->name), "%s %u", RADIO_DEFAULT_NAME,
                 (unsigned)(index + 1));
    }
    return true;
}

static esp_err_t read_stations_from(claw_path_root_t root, const char *file_name,
                                    radio_mode_handle_t radio)
{
    char path[128];
    char *line;
    FILE *file;

    if (claw_paths_join(root, file_name, path, sizeof(path)) != ESP_OK) {
        return ESP_ERR_INVALID_SIZE;
    }
    file = fopen(path, "r");
    if (!file) {
        return ESP_ERR_NOT_FOUND;
    }
    line = malloc(RADIO_LINE_MAX);
    if (!line) {
        fclose(file);
        return ESP_ERR_NO_MEM;
    }
    radio->station_count = 0;
    while (radio->station_count < RADIO_STATIONS_MAX && fgets(line, RADIO_LINE_MAX, file)) {
        if (parse_station_line(line, radio->station_count,
                               &radio->stations[radio->station_count])) {
            radio->station_count++;
        }
    }
    free(line);
    fclose(file);
    return radio->station_count > 0 ? ESP_OK : ESP_ERR_INVALID_ARG;
}

/* DATA overrides SYSTEM; stations.txt wins over the single-URL station.url. */
static esp_err_t load_stations(radio_mode_handle_t radio)
{
    static const claw_path_root_t roots[] = { CLAW_PATH_DATA, CLAW_PATH_SYSTEM };
    static const char *const files[] = { RADIO_STATIONS_FILE, RADIO_STATION_FILE };
    esp_err_t err = ESP_ERR_NOT_FOUND;

    for (size_t f = 0; f < 2; f++) {
        for (size_t r = 0; r < 2; r++) {
            err = read_stations_from(roots[r], files[f], radio);
            if (err != ESP_ERR_NOT_FOUND) {
                goto done;
            }
        }
    }
done:
    if (err != ESP_OK) {
        radio->station_count = 0;
    } else if (radio->station_index >= radio->station_count) {
        radio->station_index = 0;
    }
    return err;
}

static esp_err_t write_pcm(const void *data, size_t bytes, void *ctx)
{
    radio_mode_handle_t radio = ctx;
    const uint8_t *cursor = data;
    while (bytes > 0) {
        size_t chunk = bytes > RADIO_MIXER_WRITE_MAX ? RADIO_MIXER_WRITE_MAX : bytes;
        size_t written = audio_mixer_track_write(radio->track, cursor, chunk);
        if (written == 0) {
            return ESP_FAIL;
        }
        cursor += written;
        bytes -= written;
    }
    return ESP_OK;
}

static void radio_notify(radio_mode_handle_t radio, bool playing)
{
    if (radio->state_cb) {
        const char *name = radio->station_count > 0 ?
                           radio->stations[radio->station_index].name : RADIO_DEFAULT_NAME;
        radio->state_cb(playing, name, radio->state_cb_ctx);
    }
}

static void stop_radio(radio_mode_handle_t radio)
{
    const bool was_active = radio->player != NULL || radio->track != NULL;

    if (radio->player) {
        audio_playback_delete(radio->player);
        radio->player = NULL;
    }
    if (radio->track) {
        audio_mixer_close_track(radio->track);
        radio->track = NULL;
    }
    if (was_active) {
        radio_notify(radio, false);
    }
}

static esp_err_t start_radio(radio_mode_handle_t radio)
{
    const char *url;
    audio_mixer_handle_t mixer = NULL;
    uint32_t rate = 0;
    uint8_t channels = 0;
    uint8_t bits = 0;
    esp_err_t err = load_stations(radio);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "No valid stations in DATA or SYSTEM %s / %s: %s",
                 RADIO_STATIONS_FILE, RADIO_STATION_FILE, esp_err_to_name(err));
        return err;
    }
    url = radio->stations[radio->station_index].url;
    err = audio_hub_get_mixer(&mixer);
    if (err == ESP_OK) {
        err = audio_mixer_open_track(mixer, AUDIO_MIXER_TRACK_APP,
                                     "radio_mode", &radio->track);
    }
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Open radio output failed: %s", esp_err_to_name(err));
        return err;
    }
    err = audio_mixer_track_info(radio->track, &rate, &channels, &bits);
    if (err == ESP_OK) {
        const audio_playback_config_t config = {
            .output_format = { .sample_rate = rate, .channels = channels, .bits = bits },
            .write = write_pcm,
            .write_ctx = radio,
        };
        err = audio_playback_create(&config, &radio->player);
    }
    if (err == ESP_OK) {
        err = audio_playback_play(radio->player, url, 0, false);
    }
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Start radio failed: %s", esp_err_to_name(err));
        stop_radio(radio);
        return err;
    }
    ESP_LOGI(TAG, "Playing %s (%s)", radio->stations[radio->station_index].name, url);
    radio_notify(radio, true);
    return ESP_OK;
}

static void radio_button_cb(void *button, void *user_ctx)
{
    radio_mode_handle_t radio = user_ctx;
    const radio_command_t command = RADIO_TOGGLE;
    (void)button;
    (void)xQueueSend(radio->commands, &command, 0);
}

static void radio_next_button_cb(void *button, void *user_ctx)
{
    radio_mode_handle_t radio = user_ctx;
    const radio_command_t command = RADIO_NEXT;
    (void)button;
    if (radio->next_click_cb && radio->next_click_cb(radio->next_cb_ctx)) {
        return;
    }
    (void)xQueueSend(radio->commands, &command, 0);
}

static void radio_next_long_cb(void *button, void *user_ctx)
{
    radio_mode_handle_t radio = user_ctx;
    (void)button;
    if (radio->next_long_cb) {
        radio->next_long_cb(radio->next_cb_ctx);
    }
}

static void radio_next_station(radio_mode_handle_t radio)
{
    stop_radio(radio);
    (void)load_stations(radio);
    if (radio->station_count > 0) {
        radio->station_index = (radio->station_index + 1) % radio->station_count;
    }
    (void)start_radio(radio);
}

static void radio_task(void *arg)
{
    radio_mode_handle_t radio = arg;
    radio_command_t command;
    for (;;) {
        if (xQueueReceive(radio->commands, &command, pdMS_TO_TICKS(1000)) == pdTRUE) {
            if (command == RADIO_EXIT) {
                break;
            }
            if (command == RADIO_NEXT) {
                radio_next_station(radio);
            } else if (radio->player) {
                stop_radio(radio);
                ESP_LOGI(TAG, "Stopped");
            } else {
                (void)start_radio(radio);
            }
        } else if (radio->player) {
            audio_playback_status_t status;
            if (audio_playback_get_status(radio->player, &status) == ESP_OK &&
                (status.state == AUDIO_PLAYER_ERROR ||
                 status.state == AUDIO_PLAYER_FINISHED ||
                 status.state == AUDIO_PLAYER_STOPPED)) {
                ESP_LOGW(TAG, "Stream ended: %s", audio_playback_state_name(status.state));
                stop_radio(radio);
            }
        }
    }
    stop_radio(radio);
    xSemaphoreGive(radio->exited);
    vTaskDelete(NULL);
}

esp_err_t radio_mode_create(const radio_mode_config_t *config,
                            radio_mode_handle_t *ret_handle)
{
    radio_mode_handle_t radio;
    button_config_t button_config = {0};
    button_gpio_config_t gpio_config = {0};
    esp_err_t err;

    if (!config || !ret_handle || config->button_gpio < 0 || config->button_gpio > 48) {
        return ESP_ERR_INVALID_ARG;
    }
    *ret_handle = NULL;
    radio = calloc(1, sizeof(*radio));
    if (!radio) {
        return ESP_ERR_NO_MEM;
    }
    radio->next_click_cb = config->next_click_cb;
    radio->next_long_cb = config->next_long_cb;
    radio->next_cb_ctx = config->next_cb_ctx;
    radio->state_cb = config->state_cb;
    radio->state_cb_ctx = config->state_cb_ctx;
    radio->stations = calloc(RADIO_STATIONS_MAX, sizeof(*radio->stations));
    radio->commands = xQueueCreate(4, sizeof(radio_command_t));
    radio->exited = xSemaphoreCreateBinary();
    if (!radio->stations || !radio->commands || !radio->exited) {
        radio_mode_delete(radio);
        return ESP_ERR_NO_MEM;
    }
    button_config.long_press_time = 1500;
    gpio_config.gpio_num = config->button_gpio;
    gpio_config.active_level = 0;
    err = iot_button_new_gpio_device(&button_config, &gpio_config, &radio->button);
    if (err == ESP_OK) {
        err = iot_button_register_cb(radio->button, BUTTON_SINGLE_CLICK, NULL,
                                     radio_button_cb, radio);
    }
    if (err == ESP_OK && config->next_button_gpio >= 0 && config->next_button_gpio <= 48) {
        button_gpio_config_t next_gpio = {
            .gpio_num = config->next_button_gpio,
            .active_level = 0,
        };
        err = iot_button_new_gpio_device(&button_config, &next_gpio, &radio->next_button);
        if (err == ESP_OK) {
            err = iot_button_register_cb(radio->next_button, BUTTON_SINGLE_CLICK, NULL,
                                         radio_next_button_cb, radio);
        }
        if (err == ESP_OK && radio->next_long_cb) {
            err = iot_button_register_cb(radio->next_button, BUTTON_LONG_PRESS_START, NULL,
                                         radio_next_long_cb, radio);
        }
    }
    if (err != ESP_OK ||
        xTaskCreate(radio_task, "radio_mode", RADIO_TASK_STACK,
                    radio, RADIO_TASK_PRIORITY, &radio->task) != pdPASS) {
        radio_mode_delete(radio);
        return err != ESP_OK ? err : ESP_ERR_NO_MEM;
    }
    *ret_handle = radio;
    ESP_LOGI(TAG, "Radio button on GPIO%d", config->button_gpio);
    return ESP_OK;
}

void radio_mode_delete(radio_mode_handle_t radio)
{
    if (!radio) {
        return;
    }
    if (radio->button) {
        iot_button_delete(radio->button);
    }
    if (radio->next_button) {
        iot_button_delete(radio->next_button);
    }
    if (radio->task) {
        const radio_command_t command = RADIO_EXIT;
        (void)xQueueSend(radio->commands, &command, portMAX_DELAY);
        (void)xSemaphoreTake(radio->exited, portMAX_DELAY);
    }
    if (radio->exited) {
        vSemaphoreDelete(radio->exited);
    }
    if (radio->commands) {
        vQueueDelete(radio->commands);
    }
    free(radio->stations);
    free(radio);
}
