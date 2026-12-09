#include "esp_log.h"
#include "esp_err.h"
#include "esp_system.h"
#include "nvs_flash.h"
#include "esp_event.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "app_board.h"
#include "board_i2c.h"
#include "display.h"
#include "touch.h"
#include "ui/ui_runner.h"
#include "audio.h"
#include "net.h"
#include "wifi_creds.h"
#include "prov_softap.h"
#include "esp_hosted.h"
#include "hosted_ota.h"

static const char *TAG = "app";

void app_main(void)
{
    ESP_LOGI(TAG, "smart86box monitor boot");

    ESP_ERROR_CHECK(nvs_flash_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());

    ESP_ERROR_CHECK(board_i2c_init());
    ESP_ERROR_CHECK(display_init());
    ESP_ERROR_CHECK(display_ppa_init());
    ESP_ERROR_CHECK(display_backlight_set(80));
    ESP_ERROR_CHECK(display_draw_colorbar());
    /* Scanout strips first: internal SRAM is still in big contiguous blocks. */
    ESP_ERROR_CHECK(ui_prepare_display());
    ESP_ERROR_CHECK(touch_init());
    ESP_ERROR_CHECK(audio_init());

    ESP_ERROR_CHECK(net_init());

#ifdef CONFIG_APP_PROV_FORCE_REPROVISION
    wifi_creds_erase();
#endif
    wifi_creds_migrate();

    if (wifi_creds_present() && net_connect(20000) == ESP_OK) {
        ESP_LOGI(TAG, "network up");
    } else {
        ESP_LOGW(TAG, "starting provisioning");
        if (prov_softap_start() != ESP_OK) {
            ESP_LOGE(TAG, "provisioning start failed");
        }
    }

#ifdef CONFIG_APP_HOSTED_OTA_ON_BOOT
    esp_err_t ota_ret = hosted_ota_from_partition(CONFIG_APP_HOSTED_OTA_PARTITION);
    if (ota_ret == ESP_OK) {
        ESP_LOGW(TAG, "co-processor restarting, rebooting host to resync");
        if (esp_hosted_deinit() != 0) {
            ESP_LOGW(TAG, "esp_hosted_deinit failed");
        }
        vTaskDelay(pdMS_TO_TICKS(2000));
        esp_restart();
    } else if (ota_ret != ESP_ERR_NOT_FOUND) {
        ESP_LOGW(TAG, "co-processor update skipped: %s", esp_err_to_name(ota_ret));
    }
#endif

    if (ui_start() != ESP_OK) {
        ESP_LOGE(TAG, "ui task start failed");
    }

    ESP_LOGI(TAG, "bringup complete");
}
