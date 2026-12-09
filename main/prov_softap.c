#include "prov_softap.h"

#include "esp_log.h"
#include "esp_check.h"
#include "esp_wifi.h"
#include "esp_mac.h"
#include "stdio.h"
#include "esp_event.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "network_provisioning/manager.h"
#include "network_provisioning/scheme_softap.h"
#include "esp_http_server.h"
#include "prov_web.h"
#include "prov_dns.h"

static const char *TAG = "prov";

/* protocomm dereferences the stored pointer as `httpd_handle_t *`, so the address
 * of a long lived handle has to be handed over, not the handle value. */
static httpd_handle_t s_httpd;

static void service_name(char *out, size_t len)
{
    uint8_t mac[6] = {0};
    uint32_t tail = 0;

    if (esp_wifi_get_mac(WIFI_IF_STA, mac) == ESP_OK) {
        tail = ((uint32_t)mac[3] << 16) | ((uint32_t)mac[4] << 8) | mac[5];
    }
    if (tail == 0 && esp_read_mac(mac, ESP_MAC_WIFI_STA) == ESP_OK) {
        tail = ((uint32_t)mac[3] << 16) | ((uint32_t)mac[4] << 8) | mac[5];
    }
    snprintf(out, len, "%s-%06x", CONFIG_APP_PROV_NAME_PREFIX, (unsigned)tail);
}

static void prov_event_handler(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    if (base != NETWORK_PROV_EVENT) {
        return;
    }
    switch (id) {
    case NETWORK_PROV_START:
        ESP_LOGI(TAG, "softap provisioning started");
        break;
    case NETWORK_PROV_WIFI_CRED_RECV: {
        wifi_sta_config_t *cfg = (wifi_sta_config_t *)data;
        ESP_LOGI(TAG, "credentials received for \"%s\"", (const char *)cfg->ssid);
        break;
    }
    case NETWORK_PROV_WIFI_CRED_SUCCESS:
        ESP_LOGI(TAG, "station connected with received credentials");
        break;
    case NETWORK_PROV_WIFI_CRED_FAIL:
        ESP_LOGW(TAG, "station could not connect with received credentials");
        break;
    case NETWORK_PROV_END:
        ESP_LOGI(TAG, "provisioning finished, restarting");
        vTaskDelay(pdMS_TO_TICKS(500));
        esp_restart();
        break;
    default:
        break;
    }
}

esp_err_t prov_softap_start(void)
{
    network_prov_mgr_config_t cfg = {
        .scheme = network_prov_scheme_softap,
        .scheme_event_handler = NETWORK_PROV_EVENT_HANDLER_NONE,
        .app_event_handler = NETWORK_PROV_EVENT_HANDLER_NONE,
    };
    ESP_RETURN_ON_ERROR(network_prov_mgr_init(cfg), TAG, "manager init");

    bool provisioned = false;
    ESP_RETURN_ON_ERROR(network_prov_mgr_is_wifi_provisioned(&provisioned), TAG, "is provisioned");
    if (provisioned) {
        network_prov_mgr_deinit();
        return ESP_OK;
    }

    ESP_RETURN_ON_ERROR(esp_event_handler_instance_register(NETWORK_PROV_EVENT, ESP_EVENT_ANY_ID,
                                                            prov_event_handler, NULL, NULL), TAG, "event");

    httpd_config_t httpd_cfg = HTTPD_DEFAULT_CONFIG();
    httpd_cfg.max_uri_handlers = 20;
    httpd_cfg.lru_purge_enable = true;
    httpd_cfg.uri_match_fn = httpd_uri_match_wildcard;
    ESP_RETURN_ON_ERROR(httpd_start(&s_httpd, &httpd_cfg), TAG, "httpd");
    ESP_LOGI(TAG, "httpd started, handle %p", s_httpd);
    ESP_RETURN_ON_ERROR(prov_web_register(s_httpd), TAG, "web ui");
    ESP_LOGI(TAG, "setup page on http://192.168.4.1/");
    network_prov_scheme_softap_set_httpd_handle(&s_httpd);
    prov_dns_start();

    char name[32];
    service_name(name, sizeof(name));

    ESP_RETURN_ON_ERROR(network_prov_mgr_start_provisioning(NETWORK_PROV_SECURITY_1,
                                                            CONFIG_APP_PROV_POP, name, NULL),
                        TAG, "start");

    ESP_LOGI(TAG, "join \"%s\" and open http://192.168.4.1/, POP \"%s\"", name, CONFIG_APP_PROV_POP);
    prov_web_scan_async();
    return ESP_OK;
}
