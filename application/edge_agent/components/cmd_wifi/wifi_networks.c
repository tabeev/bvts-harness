/*
 * SPDX-FileCopyrightText: 2026 Espressif Systems (Shanghai) CO LTD
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#include "wifi_networks.h"

#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

#include "claw_paths.h"
#include "esp_log.h"
#include "wifi_manager.h"

#define WIFI_NETWORKS_DIR  "wifi"
#define WIFI_NETWORKS_FILE "wifi/networks.txt"
#define WIFI_LINE_MAX      128
#define WIFI_PASSWORD_MIN  8

static const char *TAG = "wifi_networks";

static wifi_manager_network_t s_networks[WIFI_MANAGER_FALLBACK_MAX];
static size_t s_count;

static bool parse_line(char *line, wifi_manager_network_t *net)
{
    char *bar;
    size_t len = strcspn(line, "\r\n");

    line[len] = '\0';
    if (line[0] == '\0' || line[0] == '#') {
        return false;
    }
    bar = strchr(line, '|');
    if (bar) {
        *bar = '\0';
    }
    if (line[0] == '\0' || strlen(line) >= sizeof(net->ssid)) {
        return false;
    }
    strlcpy(net->ssid, line, sizeof(net->ssid));
    strlcpy(net->password, bar ? bar + 1 : "", sizeof(net->password));
    return true;
}

static esp_err_t networks_path(char *path, size_t size, bool create_dir)
{
    if (create_dir) {
        char dir[96];
        if (claw_paths_join(CLAW_PATH_DATA, WIFI_NETWORKS_DIR, dir, sizeof(dir)) != ESP_OK) {
            return ESP_ERR_INVALID_SIZE;
        }
        if (mkdir(dir, 0775) != 0 && errno != EEXIST) {
            return ESP_FAIL;
        }
    }
    return claw_paths_join(CLAW_PATH_DATA, WIFI_NETWORKS_FILE, path, size);
}

static esp_err_t read_file(void)
{
    char path[128];
    char line[WIFI_LINE_MAX];
    FILE *file;

    s_count = 0;
    if (networks_path(path, sizeof(path), false) != ESP_OK) {
        return ESP_ERR_INVALID_SIZE;
    }
    file = fopen(path, "r");
    if (!file) {
        return ESP_ERR_NOT_FOUND;
    }
    while (s_count < WIFI_MANAGER_FALLBACK_MAX && fgets(line, sizeof(line), file)) {
        if (parse_line(line, &s_networks[s_count])) {
            s_count++;
        }
    }
    fclose(file);
    return ESP_OK;
}

esp_err_t wifi_networks_load(void)
{
    esp_err_t err = read_file();

    if (err == ESP_ERR_NOT_FOUND) {
        s_count = 0;
    } else if (err != ESP_OK) {
        return err;
    }
    ESP_LOGI(TAG, "%u extra known network(s)", (unsigned)s_count);
    return wifi_manager_set_fallback_networks(s_networks, s_count);
}

static esp_err_t write_file(void)
{
    char path[128];
    FILE *file;
    esp_err_t err = networks_path(path, sizeof(path), true);

    if (err != ESP_OK) {
        return err;
    }
    file = fopen(path, "w");
    if (!file) {
        return ESP_FAIL;
    }
    fputs("# ssid|password (extra networks tried when the main one is unreachable)\n", file);
    for (size_t i = 0; i < s_count; i++) {
        fprintf(file, "%s|%s\n", s_networks[i].ssid, s_networks[i].password);
    }
    return fclose(file) == 0 ? ESP_OK : ESP_FAIL;
}

esp_err_t wifi_networks_add(const char *ssid, const char *password)
{
    size_t index = s_count;
    esp_err_t err;

    if (!ssid || ssid[0] == '\0' || strlen(ssid) >= sizeof(s_networks[0].ssid) ||
        strpbrk(ssid, "|\r\n") != NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    if (!password) {
        password = "";
    }
    if (strpbrk(password, "\r\n") != NULL || strlen(password) >= sizeof(s_networks[0].password) ||
        (password[0] != '\0' && strlen(password) < WIFI_PASSWORD_MIN)) {
        return ESP_ERR_INVALID_ARG;
    }
    err = read_file();
    if (err != ESP_OK && err != ESP_ERR_NOT_FOUND) {
        return err;
    }
    for (size_t i = 0; i < s_count; i++) {
        if (strcmp(s_networks[i].ssid, ssid) == 0) {
            index = i;
            break;
        }
    }
    if (index == s_count) {
        if (s_count >= WIFI_MANAGER_FALLBACK_MAX) {
            return ESP_ERR_NO_MEM;
        }
        s_count++;
    }
    strlcpy(s_networks[index].ssid, ssid, sizeof(s_networks[index].ssid));
    strlcpy(s_networks[index].password, password, sizeof(s_networks[index].password));
    err = write_file();
    if (err != ESP_OK) {
        return err;
    }
    return wifi_manager_set_fallback_networks(s_networks, s_count);
}

esp_err_t wifi_networks_remove(const char *ssid)
{
    esp_err_t err;

    if (!ssid || ssid[0] == '\0') {
        return ESP_ERR_INVALID_ARG;
    }
    err = read_file();
    if (err != ESP_OK) {
        return err;
    }
    for (size_t i = 0; i < s_count; i++) {
        if (strcmp(s_networks[i].ssid, ssid) == 0) {
            memmove(&s_networks[i], &s_networks[i + 1], (s_count - i - 1) * sizeof(s_networks[0]));
            s_count--;
            err = write_file();
            return err != ESP_OK ? err : wifi_manager_set_fallback_networks(s_networks, s_count);
        }
    }
    return ESP_ERR_NOT_FOUND;
}

esp_err_t wifi_networks_list(wifi_manager_network_t *out, size_t max, size_t *count)
{
    esp_err_t err;

    if (!out || !count) {
        return ESP_ERR_INVALID_ARG;
    }
    err = read_file();
    if (err == ESP_ERR_NOT_FOUND) {
        *count = 0;
        return ESP_OK;
    }
    if (err != ESP_OK) {
        return err;
    }
    *count = s_count < max ? s_count : max;
    memcpy(out, s_networks, *count * sizeof(out[0]));
    return ESP_OK;
}
