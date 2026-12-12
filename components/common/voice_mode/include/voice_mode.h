/*
 * SPDX-FileCopyrightText: 2026 Espressif Systems (Shanghai) CO LTD
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#pragma once

#include <stdbool.h>

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    VOICE_MODE_STATE_IDLE = 0,
    VOICE_MODE_STATE_LISTENING,
    VOICE_MODE_STATE_TRANSCRIBING,
    VOICE_MODE_STATE_SPEAKING,
    VOICE_MODE_STATE_ERROR,
} voice_mode_state_t;

typedef void (*voice_mode_state_cb_t)(voice_mode_state_t state, const char *text, void *user_ctx);

typedef enum {
    VOICE_MODE_TEXT_USER = 0,   /* what the user said (recognised text) */
    VOICE_MODE_TEXT_AGENT,      /* what the agent answered (spoken text) */
} voice_mode_text_who_t;

typedef void (*voice_mode_text_cb_t)(voice_mode_text_who_t who, const char *text, void *user_ctx);

typedef struct {
    /** Active-low push-to-talk button GPIO (BOOT = 0). */
    int button_gpio;
    /** Groq API key used for speech-to-text. Copied. Empty disables recognition. */
    const char *groq_api_key;
    /** Gemini API key for natural speech synthesis. Empty falls back to Google Translate TTS. */
    const char *gemini_api_key;
    /** Optional state notification (called from the voice tasks). */
    voice_mode_state_cb_t state_cb;
    void *state_cb_ctx;
    /** Optional notification with the recognised and the spoken text. */
    voice_mode_text_cb_t text_cb;
    void *text_cb_ctx;
} voice_mode_config_t;

/**
 * Start push-to-talk voice mode: hold the button, speak, release. The text is
 * sent to the agent on the "voice" channel and the reply is spoken.
 */
esp_err_t voice_mode_start(const voice_mode_config_t *config);

/** True while a push-to-talk gesture is in progress (and shortly after). */
bool voice_mode_is_active(void);

#ifdef __cplusplus
}
#endif
