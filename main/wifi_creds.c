#include <string.h>
#include "wifi_creds.h"

#include "esp_wifi.h"
#include "esp_check.h"
#include "esp_log.h"
#include "nvs.h"

#define NVS_NS  "app"
#define NVS_KEY "provisioned"

static const char *TAG = "creds";

static bool marker_get(void)
{
    uint8_t marker = 0;
    nvs_handle_t nvs;

    if (nvs_open(NVS_NS, NVS_READONLY, &nvs) != ESP_OK) {
        return false;
    }
    bool set = nvs_get_u8(nvs, NVS_KEY, &marker) == ESP_OK && marker == 1;
    nvs_close(nvs);
    return set;
}

static void marker_set(bool on)
{
    nvs_handle_t nvs;

    if (nvs_open(NVS_NS, NVS_READWRITE, &nvs) != ESP_OK) {
        return;
    }
    nvs_set_u8(nvs, NVS_KEY, on ? 1 : 0);
    nvs_commit(nvs);
    nvs_close(nvs);
}

static bool ssid_get(wifi_config_t *cfg)
{
    memset(cfg, 0, sizeof(*cfg));
    return esp_wifi_get_config(WIFI_IF_STA, cfg) == ESP_OK && cfg->sta.ssid[0] != '\0';
}

bool wifi_creds_present(void)
{
    wifi_config_t cfg;

    return marker_get() && ssid_get(&cfg);
}

esp_err_t wifi_creds_save(const char *ssid, const char *psk)
{
    wifi_config_t cfg = {0};
    size_t ssid_len = strlen(ssid);
    size_t psk_len = strlen(psk);

    if (ssid_len == 0 || ssid_len > sizeof(cfg.sta.ssid) || psk_len > sizeof(cfg.sta.password)) {
        return ESP_ERR_INVALID_ARG;
    }
    memcpy(cfg.sta.ssid, ssid, ssid_len);
    memcpy(cfg.sta.password, psk, psk_len);
    cfg.sta.threshold.authmode = psk_len ? WIFI_AUTH_WPA2_PSK : WIFI_AUTH_OPEN;
    ESP_RETURN_ON_ERROR(esp_wifi_set_config(WIFI_IF_STA, &cfg), TAG, "store config");
    marker_set(true);
    return ESP_OK;
}

esp_err_t wifi_creds_erase(void)
{
    wifi_config_t cfg = {0};

    ESP_RETURN_ON_ERROR(esp_wifi_set_config(WIFI_IF_STA, &cfg), TAG, "clear config");
    marker_set(false);
    return ESP_OK;
}

void wifi_creds_migrate(void)
{
    wifi_config_t cfg;

    if (marker_get() || !ssid_get(&cfg)) {
        return;
    }
    ESP_LOGW(TAG, "dropping stale credentials for \"%s\"", (const char *)cfg.sta.ssid);
    wifi_creds_erase();
}
