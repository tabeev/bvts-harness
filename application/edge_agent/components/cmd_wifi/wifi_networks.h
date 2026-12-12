/*
 * SPDX-FileCopyrightText: 2026 Espressif Systems (Shanghai) CO LTD
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#pragma once

#include <stddef.h>

#include "esp_err.h"
#include "wifi_manager.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * Load the extra known networks from DATA/wifi/networks.txt ("ssid|password" per line,
 * '#' comments) and hand them to wifi_manager as fallbacks. A missing file is not an error.
 */
esp_err_t wifi_networks_load(void);

/** Add (or update the password of) a known network, persist the file and reload it. */
esp_err_t wifi_networks_add(const char *ssid, const char *password);

/** Copy up to max saved networks (read fresh from the file) into out; count receives how many. */
esp_err_t wifi_networks_list(wifi_manager_network_t *out, size_t max, size_t *count);

/** Remove a known network by SSID; ESP_ERR_NOT_FOUND when it is not in the list. */
esp_err_t wifi_networks_remove(const char *ssid);

#ifdef __cplusplus
}
#endif
