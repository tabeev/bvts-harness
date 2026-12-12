/*
 * SPDX-FileCopyrightText: 2026 Espressif Systems (Shanghai) CO LTD
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#include "voice_mode.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "audio_capture.h"
#include "audio_hub.h"
#include "cap_im_local.h"
#include "driver/gpio.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "voice_private.h"

#define VOICE_POLL_MS            20
#define VOICE_HOLD_START_MS      350
#define VOICE_MIN_RECORD_MS      700
#define VOICE_MAX_RECORD_MS      15000
#define VOICE_ACTIVE_TAIL_MS     500
#define VOICE_READ_TIMEOUT_MS    100
#define VOICE_FRAME_BYTES        640
#define VOICE_TEXT_MAX           512
#define VOICE_REPLY_QUEUE_LEN    6
#define VOICE_PTT_STACK          10240
#define VOICE_TTS_STACK          10240
#define VOICE_TASK_PRIO          5
#define VOICE_KEY_MAX            160
#define VOICE_PEAK_TARGET        24000
#define VOICE_GAIN_MAX           64
#define VOICE_SILENCE_PEAK       60
#define VOICE_ERROR_SHOW_MS      3000
#define VOICE_WORKING_REPLY_TAG  "snapping on it"
#define VOICE_REQUEST_MAX        (VOICE_TEXT_MAX + 256)
#define VOICE_STYLE_HINT \
    "\n\n[Голосовой режим: твой ответ будет озвучен. Отвечай по-русски, коротко (1-3 предложения), " \
    "простым текстом без markdown, списков, эмодзи, ссылок и без перевода или пояснений в скобках.]"

static const char *TAG = "voice_mode";

typedef struct {
    int button_gpio;
    char api_key[VOICE_KEY_MAX];
    voice_mode_state_cb_t state_cb;
    void *state_cb_ctx;
    voice_mode_text_cb_t text_cb;
    void *text_cb_ctx;
    QueueHandle_t reply_queue;
    volatile bool active;
    volatile int64_t active_until_us;
    bool started;
    bool error_pending;
} voice_mode_ctx_t;

static voice_mode_ctx_t s_voice;

static void voice_set_state(voice_mode_state_t state, const char *text)
{
    if (state == VOICE_MODE_STATE_ERROR) {
        s_voice.error_pending = true;
    }
    if (s_voice.state_cb) {
        s_voice.state_cb(state, text, s_voice.state_cb_ctx);
    }
}

static void voice_notify_text(voice_mode_text_who_t who, const char *text)
{
    if (s_voice.text_cb) {
        s_voice.text_cb(who, text, s_voice.text_cb_ctx);
    }
}

bool voice_mode_is_active(void)
{
    return s_voice.active || esp_timer_get_time() < s_voice.active_until_us;
}

static bool voice_button_pressed(void)
{
    return gpio_get_level((gpio_num_t)s_voice.button_gpio) == 0;
}

/* Remove the microphone DC offset, then scale the peak to VOICE_PEAK_TARGET
 * (INMP441 is quiet). Returns the peak before scaling, 0 when silent. */
static int voice_normalize(int16_t *pcm, size_t samples)
{
    int64_t sum = 0;
    int64_t sq = 0;
    int peak = 0;
    int mean;
    int gain;

    for (size_t i = 0; i < samples; i++) {
        sum += pcm[i];
    }
    mean = (int)(sum / (int64_t)samples);
    for (size_t i = 0; i < samples; i++) {
        int v = pcm[i] - mean;

        pcm[i] = (int16_t)v;
        sq += (int64_t)v * v;
        if (v < 0) {
            v = -v;
        }
        if (v > peak) {
            peak = v;
        }
    }
    ESP_LOGI(TAG, "recording samples=%u dc_mean=%d peak=%d rms=%d", (unsigned)samples, mean, peak,
             (int)sqrt((double)(sq / (int64_t)samples)));
    if (peak < VOICE_SILENCE_PEAK) {
        return 0;
    }
    gain = VOICE_PEAK_TARGET / peak;
    if (gain > VOICE_GAIN_MAX) {
        gain = VOICE_GAIN_MAX;
    }
    if (gain > 1) {
        for (size_t i = 0; i < samples; i++) {
            pcm[i] = (int16_t)(pcm[i] * gain);
        }
    }
    return peak;
}

/* Record while the button stays pressed. Returns samples recorded. */
static size_t voice_record(int16_t *pcm, size_t max_samples)
{
    audio_capture_handle_t capture = NULL;
    audio_capture_sub_handle_t sub = NULL;
    const audio_capture_sub_format_t fmt = {
        .sample_rate = VOICE_SAMPLE_RATE_HZ, .channels = VOICE_CHANNELS, .bits = VOICE_BITS,
    };
    size_t got_bytes = 0;
    const size_t max_bytes = max_samples * sizeof(int16_t);

    if (audio_hub_get_capture(&capture) != ESP_OK ||
            audio_capture_open_subscriber(capture, AUDIO_CAPTURE_SUB_APP, &fmt, "voice_mode", &sub) != ESP_OK) {
        ESP_LOGE(TAG, "microphone is busy or unavailable");
        return 0;
    }
    audio_capture_sub_flush(sub);
    while (voice_button_pressed() && got_bytes + VOICE_FRAME_BYTES <= max_bytes) {
        got_bytes += audio_capture_sub_read(sub, (uint8_t *)pcm + got_bytes, VOICE_FRAME_BYTES,
                                            VOICE_READ_TIMEOUT_MS);
    }
    audio_capture_close_subscriber(sub);
    return got_bytes / sizeof(int16_t);
}

/* UTF-8 lead bytes of the Cyrillic block (U+0400..U+04FF). */
#define VOICE_CYRILLIC_LEAD_1 0xD0
#define VOICE_CYRILLIC_LEAD_2 0xD1

static bool voice_has_cyrillic(const char *text)
{
    for (const unsigned char *p = (const unsigned char *)text; *p; p++) {
        if (*p == VOICE_CYRILLIC_LEAD_1 || *p == VOICE_CYRILLIC_LEAD_2) {
            return true;
        }
    }
    return false;
}

/*
 * Phrases Whisper invents when it is fed silence or noise. The language is forced to
 * Russian, so a transcript without a single Cyrillic letter (English "subtitles",
 * "Thank you.", ...) is treated as noise too.
 */
static bool voice_is_hallucination(const char *text)
{
    static const char *const known[] = {
        "Продолжение следует", "Субтитры", "Спасибо за просмотр", "Редактор субтитров",
        "Корректор", "Дима Торжок", "Аминь",
        "Thanks for watching", "Thank you for watching", "Amara.org", "Subtitles",
    };

    if (!voice_has_cyrillic(text)) {
        return true;
    }
    for (size_t i = 0; i < sizeof(known) / sizeof(known[0]); i++) {
        if (strstr(text, known[i])) {
            return true;
        }
    }
    return false;
}

static void voice_handle_utterance(void)
{
    const size_t max_samples = (size_t)VOICE_SAMPLE_RATE_HZ * VOICE_MAX_RECORD_MS / 1000;
    const size_t min_samples = (size_t)VOICE_SAMPLE_RATE_HZ * VOICE_MIN_RECORD_MS / 1000;
    int16_t *pcm = heap_caps_malloc(max_samples * sizeof(int16_t), MALLOC_CAP_SPIRAM);
    char *text = malloc(VOICE_TEXT_MAX);
    size_t samples;
    esp_err_t err;

    if (!pcm || !text) {
        ESP_LOGE(TAG, "out of memory");
        goto done;
    }
    voice_tts_abort();                       /* barge-in: stop speaking */
    voice_set_state(VOICE_MODE_STATE_LISTENING, "Listening...");
    samples = voice_record(pcm, max_samples);
    if (samples < min_samples) {
        ESP_LOGI(TAG, "recording too short (%u samples), ignored", (unsigned)samples);
        voice_set_state(VOICE_MODE_STATE_IDLE, NULL);
        goto done;
    }
    if (voice_normalize(pcm, samples) == 0) {
        ESP_LOGW(TAG, "recording is silent, check microphone");
        voice_set_state(VOICE_MODE_STATE_IDLE, NULL);
        goto done;
    }
    if (!s_voice.api_key[0]) {
        ESP_LOGE(TAG, "Groq API key is not set (config field groq_api_key)");
        voice_set_state(VOICE_MODE_STATE_ERROR, "нет ключа Groq");
        goto done;
    }
    voice_set_state(VOICE_MODE_STATE_TRANSCRIBING, "Recognizing...");
    err = voice_stt_transcribe(s_voice.api_key, pcm, samples, text, VOICE_TEXT_MAX);
    if (err != ESP_OK || strlen(text) < 2) {
        ESP_LOGW(TAG, "speech not recognised (%s)", esp_err_to_name(err));
        voice_set_state(err == ESP_OK ? VOICE_MODE_STATE_IDLE : VOICE_MODE_STATE_ERROR,
                        err == ESP_OK ? NULL : "не расслышал");
        goto done;
    }
    ESP_LOGI(TAG, "heard: %s", text);
    if (voice_is_hallucination(text)) {
        ESP_LOGW(TAG, "ignored Whisper silence hallucination (microphone too quiet?)");
        voice_set_state(VOICE_MODE_STATE_IDLE, NULL);
        goto done;
    }
    voice_notify_text(VOICE_MODE_TEXT_USER, text);
    char *request = malloc(VOICE_REQUEST_MAX);

    if (!request) {
        ESP_LOGE(TAG, "out of memory");
        goto done;
    }
    snprintf(request, VOICE_REQUEST_MAX, "%s%s", text, VOICE_STYLE_HINT);
    err = cap_im_local_emit_text(VOICE_CHANNEL_NAME, VOICE_CHAT_ID, "voice_user", NULL, request);
    free(request);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "send to agent failed: %s", esp_err_to_name(err));
        voice_set_state(VOICE_MODE_STATE_ERROR, "агент недоступен");
    }

done:
    if (s_voice.error_pending) {
        /* Keep the error visible briefly, then return the indicator to idle. */
        s_voice.error_pending = false;
        vTaskDelay(pdMS_TO_TICKS(VOICE_ERROR_SHOW_MS));
        voice_set_state(VOICE_MODE_STATE_IDLE, NULL);
    }
    free(pcm);
    free(text);
}

static void voice_ptt_task(void *arg)
{
    int held_ms = 0;
    bool last_pressed = false;

    (void)arg;
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(VOICE_POLL_MS));
        const bool pressed = voice_button_pressed();

        if (pressed != last_pressed) {
            ESP_LOGI(TAG, "GPIO%d %s", s_voice.button_gpio, pressed ? "pressed" : "released");
            last_pressed = pressed;
        }
        if (!pressed) {
            held_ms = 0;
            continue;
        }
        held_ms += VOICE_POLL_MS;
        if (held_ms < VOICE_HOLD_START_MS) {
            continue;
        }
        s_voice.active = true;
        voice_handle_utterance();
        s_voice.active_until_us = esp_timer_get_time() + (int64_t)VOICE_ACTIVE_TAIL_MS * 1000;
        s_voice.active = false;
        while (voice_button_pressed()) {            /* wait for release */
            vTaskDelay(pdMS_TO_TICKS(VOICE_POLL_MS));
        }
        held_ms = 0;
    }
}

static void voice_tts_task(void *arg)
{
    char *reply = NULL;

    (void)arg;
    for (;;) {
        if (xQueueReceive(s_voice.reply_queue, &reply, portMAX_DELAY) != pdTRUE || !reply) {
            continue;
        }
        voice_notify_text(VOICE_MODE_TEXT_AGENT, reply);
        voice_set_state(VOICE_MODE_STATE_SPEAKING, "Speaking...");
        if (voice_tts_speak(reply) != ESP_OK) {
            ESP_LOGW(TAG, "speech playback failed");
        }
        free(reply);
        reply = NULL;
        if (uxQueueMessagesWaiting(s_voice.reply_queue) == 0) {
            voice_set_state(VOICE_MODE_STATE_IDLE, NULL);
        }
    }
}

/* Outbound sink for the "voice" channel: queue agent replies for speaking. */
static esp_err_t voice_reply_sink(const cap_im_local_message_t *message, void *user_ctx)
{
    char *copy;

    (void)user_ctx;
    if (!message || !message->text || !message->text[0] ||
            strstr(message->text, VOICE_WORKING_REPLY_TAG)) {
        return ESP_OK;
    }
    copy = strdup(message->text);
    if (!copy) {
        return ESP_ERR_NO_MEM;
    }
    if (xQueueSend(s_voice.reply_queue, &copy, 0) != pdTRUE) {
        ESP_LOGW(TAG, "reply queue full, dropping reply");
        free(copy);
    }
    return ESP_OK;
}

esp_err_t voice_mode_start(const voice_mode_config_t *config)
{
    const gpio_config_t io = {
        .pin_bit_mask = 1ULL << (config ? config->button_gpio : 0),
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
    };
    esp_err_t err;

    if (!config || config->button_gpio < 0) {
        return ESP_ERR_INVALID_ARG;
    }
    if (s_voice.started) {
        return ESP_OK;
    }
    s_voice.button_gpio = config->button_gpio;
    strlcpy(s_voice.api_key, config->groq_api_key ? config->groq_api_key : "", sizeof(s_voice.api_key));
    voice_tts_set_gemini_key(config->gemini_api_key);
    s_voice.state_cb = config->state_cb;
    s_voice.state_cb_ctx = config->state_cb_ctx;
    s_voice.text_cb = config->text_cb;
    s_voice.text_cb_ctx = config->text_cb_ctx;

    err = gpio_config(&io);
    if (err != ESP_OK) {
        return err;
    }
    s_voice.reply_queue = xQueueCreate(VOICE_REPLY_QUEUE_LEN, sizeof(char *));
    if (!s_voice.reply_queue) {
        return ESP_ERR_NO_MEM;
    }
    err = cap_im_local_set_channel_sink(VOICE_CHANNEL_NAME, voice_reply_sink, NULL);
    if (err != ESP_OK) {
        return err;
    }
    if (xTaskCreate(voice_tts_task, "voice_tts", VOICE_TTS_STACK, NULL, VOICE_TASK_PRIO, NULL) != pdPASS ||
            xTaskCreate(voice_ptt_task, "voice_ptt", VOICE_PTT_STACK, NULL, VOICE_TASK_PRIO, NULL) != pdPASS) {
        return ESP_ERR_NO_MEM;
    }
    s_voice.started = true;
    ESP_LOGI(TAG, "push-to-talk ready on GPIO%d (hold %d ms, speak, release)",
             s_voice.button_gpio, VOICE_HOLD_START_MS);
    return ESP_OK;
}
