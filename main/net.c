#include "net.h"
#include "wifi_creds.h"

#include <stdlib.h>
#include <string.h>
#include "esp_log.h"
#include "esp_check.h"
#include "esp_wifi.h"
#include "esp_event.h"
#include "esp_netif.h"
#include "esp_hosted.h"
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"

static const char *TAG = "wifi";

#define NET_CONNECTED_BIT BIT0
#define NET_FAIL_BIT      BIT1
#define NET_MAX_RETRY     3

static EventGroupHandle_t s_events;
static int s_retry;
static bool s_connected;

static void wifi_event_handler(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        wifi_event_sta_disconnected_t *ev = (wifi_event_sta_disconnected_t *)data;
        s_connected = false;
        if (s_retry++ < NET_MAX_RETRY) {
            ESP_LOGD(TAG, "disconnected (reason %d), retry %d", ev->reason, s_retry);
            esp_wifi_connect();
        } else {
            ESP_LOGW(TAG, "disconnected (reason %d), giving up", ev->reason);
            xEventGroupSetBits(s_events, NET_FAIL_BIT);
        }
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        ip_event_got_ip_t *event = (ip_event_got_ip_t *)data;
        wifi_config_t cfg = {0};
        wifi_ap_record_t ap = {0};

        esp_wifi_get_config(WIFI_IF_STA, &cfg);
        ESP_LOGI(TAG, "connected to '%s', ip " IPSTR, (const char *)cfg.sta.ssid, IP2STR(&event->ip_info.ip));
        if (esp_wifi_sta_get_ap_info(&ap) == ESP_OK) {
            ESP_LOGD(TAG, "bssid %02X:%02X:%02X:%02X:%02X:%02X, channel %u, rssi %d dBm",
                     ap.bssid[0], ap.bssid[1], ap.bssid[2], ap.bssid[3], ap.bssid[4], ap.bssid[5],
                     ap.primary, ap.rssi);
        }
        s_retry = 0;
        s_connected = true;
        xEventGroupSetBits(s_events, NET_CONNECTED_BIT);
    }
}

esp_err_t net_init(void)
{
    if (esp_hosted_init() != 0) {
        ESP_LOGE("net", "esp_hosted_init failed");
        return ESP_FAIL;
    }
    if (esp_hosted_connect_to_slave() != 0) {
        ESP_LOGE("net", "no link to ESP32-C6 co-processor");
        return ESP_FAIL;
    }
    ESP_LOGI("net", "co-processor link up");

    esp_log_level_set("eh_wifi", ESP_LOG_WARN);
    esp_log_level_set("eh_host_feat_rpc", ESP_LOG_WARN);
    esp_log_level_set("esp_wifi_remote", ESP_LOG_WARN);
    esp_log_level_set("eh_rx_guard", ESP_LOG_WARN);

    s_events = xEventGroupCreate();
    if (!s_events) {
        return ESP_ERR_NO_MEM;
    }

    ESP_RETURN_ON_ERROR(esp_netif_init(), TAG, "netif");
    esp_netif_create_default_wifi_sta();
    esp_netif_t *ap = esp_netif_create_default_wifi_ap();
    if (ap) {
        /* Point the AP DHCP clients at us so the captive portal resolves every name. */
        esp_ip4_addr_t dns = {.addr = ESP_IP4TOADDR(192, 168, 4, 1)};
        esp_netif_dhcps_option(ap, ESP_NETIF_OP_SET, ESP_NETIF_DOMAIN_NAME_SERVER, &dns, sizeof(dns));
    }

    wifi_init_config_t init_cfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_RETURN_ON_ERROR(esp_wifi_init(&init_cfg), TAG, "wifi init");
    ESP_RETURN_ON_ERROR(esp_event_handler_instance_register(WIFI_EVENT, ESP_EVENT_ANY_ID,
                                                            wifi_event_handler, NULL, NULL), TAG, "wifi evt");
    ESP_RETURN_ON_ERROR(esp_event_handler_instance_register(IP_EVENT, IP_EVENT_STA_GOT_IP,
                                                            wifi_event_handler, NULL, NULL), TAG, "ip evt");
    return ESP_OK;
}

esp_err_t net_connect(uint32_t timeout_ms)
{
    if (!wifi_creds_present()) {
        return ESP_ERR_NOT_FOUND;
    }

    wifi_config_t cfg = {0};
    esp_wifi_get_config(WIFI_IF_STA, &cfg);
    ESP_LOGI(TAG, "connecting to '%s'", (const char *)cfg.sta.ssid);
    ESP_RETURN_ON_ERROR(esp_wifi_set_mode(WIFI_MODE_STA), TAG, "mode");
    ESP_RETURN_ON_ERROR(esp_wifi_start(), TAG, "start");
    ESP_RETURN_ON_ERROR(esp_wifi_connect(), TAG, "connect");

    EventBits_t bits = xEventGroupWaitBits(s_events, NET_CONNECTED_BIT | NET_FAIL_BIT,
                                           pdFALSE, pdFALSE, pdMS_TO_TICKS(timeout_ms));
    if (bits & NET_CONNECTED_BIT) {
        return ESP_OK;
    }
    ESP_LOGW(TAG, "no ip after %u ms", (unsigned)timeout_ms);
    return ESP_FAIL;
}

esp_err_t net_scan_ssids(char ssids[][33], int max, int *count)
{
    wifi_scan_config_t scan_cfg = {
        .show_hidden = false,
    };
    ESP_RETURN_ON_ERROR(esp_wifi_scan_start(&scan_cfg, true), TAG, "scan");

    uint16_t found = 0;
    ESP_RETURN_ON_ERROR(esp_wifi_scan_get_ap_num(&found), TAG, "ap num");
    if (found == 0) {
        *count = 0;
        return ESP_OK;
    }

    wifi_ap_record_t *records = calloc(found, sizeof(wifi_ap_record_t));
    if (!records) {
        return ESP_ERR_NO_MEM;
    }
    ESP_RETURN_ON_ERROR(esp_wifi_scan_get_ap_records(&found, records), TAG, "ap records");

    int n = found < max ? found : max;
    for (int i = 0; i < n; i++) {
        strlcpy(ssids[i], (const char *)records[i].ssid, 33);
    }
    *count = n;
    free(records);
    return ESP_OK;
}
