/*
 * SPDX-FileCopyrightText: 2026 Espressif Systems (Shanghai) CO LTD
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#include "http_server_priv.h"

static esp_err_t status_handler(httpd_req_t *req)
{
    http_server_ctx_t *ctx = http_server_ctx();
    http_server_wifi_status_t status = {0};
    esp_err_t err = ctx->services.get_wifi_status(&status);
    if (err != ESP_OK) {
        return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Failed to read Wi-Fi status");
    }

    cJSON *root = cJSON_CreateObject();
    if (!root) {
        httpd_resp_send_500(req);
        return ESP_ERR_NO_MEM;
    }

    http_server_json_add_string(root, "boot_id", ctx->boot_id);
    cJSON_AddBoolToObject(root, "wifi_connected", status.wifi_connected);
    http_server_json_add_string(root, "ip", status.ip);
    http_server_json_add_string(root, "storage_base_path", ctx->storage_base_path);
    cJSON_AddBoolToObject(root, "ap_active", status.ap_active);
    http_server_json_add_string(root, "ap_ssid", status.ap_ssid);
    http_server_json_add_string(root, "ap_ip", status.ap_ip);
    http_server_json_add_string(root, "wifi_mode", status.wifi_mode);
    return http_server_send_json_response(req, root);
}

static esp_err_t restart_handler(httpd_req_t *req)
{
    http_server_ctx_t *ctx = http_server_ctx();
    esp_err_t err = ctx->services.restart_device ? ctx->services.restart_device() : ESP_ERR_NOT_SUPPORTED;
    if (err != ESP_OK) {
        return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Failed to restart device");
    }

    cJSON *root = cJSON_CreateObject();
    if (!root) {
        httpd_resp_send_500(req);
        return ESP_ERR_NO_MEM;
    }
    cJSON_AddBoolToObject(root, "ok", true);
    http_server_json_add_string(root, "message", "device restart scheduled");
    return http_server_send_json_response(req, root);
}

static esp_err_t wifi_networks_get_handler(httpd_req_t *req)
{
    http_server_ctx_t *ctx = http_server_ctx();
    http_server_wifi_network_t networks[HTTP_SERVER_WIFI_NETWORKS_MAX];
    size_t count = 0;
    cJSON *root;
    cJSON *items;

    if (!ctx->services.wifi_networks_list ||
        ctx->services.wifi_networks_list(networks, HTTP_SERVER_WIFI_NETWORKS_MAX, &count) != ESP_OK) {
        return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Failed to read Wi-Fi networks");
    }
    root = cJSON_CreateObject();
    items = root ? cJSON_AddArrayToObject(root, "networks") : NULL;
    if (!items) {
        cJSON_Delete(root);
        httpd_resp_send_500(req);
        return ESP_ERR_NO_MEM;
    }
    for (size_t i = 0; i < count; i++) {
        cJSON *item = cJSON_CreateObject();
        if (!item) {
            cJSON_Delete(root);
            httpd_resp_send_500(req);
            return ESP_ERR_NO_MEM;
        }
        http_server_json_add_string(item, "ssid", networks[i].ssid);
        cJSON_AddItemToArray(items, item);
    }
    return http_server_send_json_response(req, root);
}

static esp_err_t wifi_networks_change(httpd_req_t *req, bool add)
{
    http_server_ctx_t *ctx = http_server_ctx();
    char ssid[33] = {0};
    char password[65] = {0};
    cJSON *root = NULL;
    esp_err_t err;

    if (!(add ? (void *)ctx->services.wifi_network_add : (void *)ctx->services.wifi_network_remove)) {
        return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Wi-Fi networks not supported");
    }
    if (http_server_parse_json_body(req, &root) != ESP_OK) {
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid JSON body");
    }
    http_server_json_read_string(root, "ssid", ssid, sizeof(ssid));
    http_server_json_read_string(root, "password", password, sizeof(password));
    cJSON_Delete(root);

    err = add ? ctx->services.wifi_network_add(ssid, password) : ctx->services.wifi_network_remove(ssid);
    if (err == ESP_ERR_INVALID_ARG) {
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid SSID or password (min 8 chars)");
    }
    if (err == ESP_ERR_NO_MEM) {
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Network list is full");
    }
    if (err == ESP_ERR_NOT_FOUND) {
        return httpd_resp_send_err(req, HTTPD_404_NOT_FOUND, "Network not found");
    }
    if (err != ESP_OK) {
        return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Failed to update Wi-Fi networks");
    }
    return wifi_networks_get_handler(req);
}

static esp_err_t wifi_networks_add_handler(httpd_req_t *req)
{
    return wifi_networks_change(req, true);
}

static esp_err_t wifi_networks_remove_handler(httpd_req_t *req)
{
    return wifi_networks_change(req, false);
}

esp_err_t http_server_register_status_routes(httpd_handle_t server)
{
    const httpd_uri_t handlers[] = {
        { .uri = "/api/status", .method = HTTP_GET, .handler = status_handler },
        { .uri = "/api/restart", .method = HTTP_POST, .handler = restart_handler },
        { .uri = "/api/wifi/networks", .method = HTTP_GET, .handler = wifi_networks_get_handler },
        { .uri = "/api/wifi/networks", .method = HTTP_POST, .handler = wifi_networks_add_handler },
        { .uri = "/api/wifi/networks/remove", .method = HTTP_POST, .handler = wifi_networks_remove_handler },
    };

    for (size_t i = 0; i < sizeof(handlers) / sizeof(handlers[0]); i++) {
        esp_err_t err = http_server_register_guarded(server, &handlers[i]);
        if (err != ESP_OK) {
            return err;
        }
    }
    return ESP_OK;
}
