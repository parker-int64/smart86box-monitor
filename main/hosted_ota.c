#include "hosted_ota.h"

#include <string.h>
#include "esp_log.h"
#include "esp_check.h"
#include "esp_partition.h"
#include "esp_app_format.h"
#include "esp_http_client.h"
#include "esp_hosted.h"
#include "esp_hosted_ota.h"
#include "nvs.h"

static const char *TAG = "hosted_ota";

/* EH_HOST_CP_OTA_CHUNK_MAX is 1536 (SDIO max buffer) minus the hosted V2 header,
 * the TLV envelope and the OTA protocol overhead, which leaves less than 1500. */
#define OTA_CHUNK  1400
#define NVS_NS     "hosted_ota"
#define NVS_KEY    "cp_img_sha"
#define SHA_LEN    32
#define IMAGE_HASH 32

static bool image_already_flashed(const esp_partition_t *part)
{
    uint8_t sha[SHA_LEN] = {0};
    uint8_t stored[SHA_LEN] = {0};
    size_t len = sizeof(stored);

    if (esp_partition_get_sha256(part, sha) != ESP_OK) {
        return false;
    }
    nvs_handle_t nvs;
    if (nvs_open(NVS_NS, NVS_READONLY, &nvs) != ESP_OK) {
        return false;
    }
    bool same = nvs_get_blob(nvs, NVS_KEY, stored, &len) == ESP_OK &&
                len == SHA_LEN && memcmp(sha, stored, SHA_LEN) == 0;
    nvs_close(nvs);
    return same;
}

static void remember_flashed(const esp_partition_t *part)
{
    uint8_t sha[SHA_LEN];

    if (esp_partition_get_sha256(part, sha) != ESP_OK) {
        return;
    }
    nvs_handle_t nvs;
    if (nvs_open(NVS_NS, NVS_READWRITE, &nvs) != ESP_OK) {
        return;
    }
    nvs_set_blob(nvs, NVS_KEY, sha, SHA_LEN);
    nvs_commit(nvs);
    nvs_close(nvs);
}

static esp_err_t cp_image_size(const esp_partition_t *part, const uint32_t *expected_chip_id, uint32_t *size)
{
    esp_image_header_t hdr;
    if (esp_partition_read(part, 0, &hdr, sizeof(hdr)) != ESP_OK) {
        return ESP_FAIL;
    }
    if (hdr.magic != ESP_IMAGE_HEADER_MAGIC) {
        ESP_LOGE(TAG, "no application image in \"%s\"", part->label);
        return ESP_ERR_INVALID_RESPONSE;
    }
    if (expected_chip_id && hdr.chip_id != *expected_chip_id) {
        ESP_LOGE(TAG, "image targets chip %u, co-processor is %u",
                 (unsigned)hdr.chip_id, (unsigned)*expected_chip_id);
        return ESP_ERR_INVALID_RESPONSE;
    }

    uint32_t off = sizeof(hdr);
    for (int i = 0; i < hdr.segment_count; i++) {
        esp_image_segment_header_t seg;
        if (esp_partition_read(part, off, &seg, sizeof(seg)) != ESP_OK) {
            return ESP_FAIL;
        }
        off += sizeof(seg) + seg.data_len;
    }
    off = (off + 1 + 15) & ~15u;
    if (hdr.hash_appended) {
        off += IMAGE_HASH;
    }
    if (off > part->size) {
        return ESP_ERR_INVALID_SIZE;
    }
    *size = off;
    return ESP_OK;
}

esp_err_t hosted_ota_from_partition(const char *label)
{
    const esp_partition_t *part = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, 0x40, label);
    if (!part) {
        ESP_LOGE(TAG, "partition \"%s\" not found", label);
        return ESP_ERR_NOT_FOUND;
    }

    if (image_already_flashed(part)) {
        ESP_LOGI(TAG, "co-processor already runs this image");
        return ESP_ERR_NOT_FOUND;
    }

    uint32_t chip_id = 0;
    char cp_target[16] = {0};
    bool have_cp_info = esp_hosted_get_cp_info(&chip_id, cp_target, sizeof(cp_target)) == 0;
    if (have_cp_info) {
        ESP_LOGI(TAG, "co-processor: %s (id %u)", cp_target, (unsigned)chip_id);
    } else {
        ESP_LOGW(TAG, "co-processor reports no info, running an older ESP-Hosted");
    }

    uint32_t image_len = 0;
    ESP_RETURN_ON_ERROR(cp_image_size(part, have_cp_info ? &chip_id : NULL, &image_len), TAG, "invalid cp image");
    ESP_LOGI(TAG, "flashing %u bytes from \"%s\"", (unsigned)image_len, label);

    esp_err_t err = esp_hosted_slave_ota_begin();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "ota begin rejected by co-processor: %s", esp_err_to_name(err));
        ESP_LOGE(TAG, "flash the ESP32-C6 over its UART instead (P1: U0TXD/U0RXD/IO9)");
        return err;
    }

    uint8_t buf[OTA_CHUNK];
    for (uint32_t off = 0; off < image_len; off += OTA_CHUNK) {
        uint32_t len = image_len - off;
        if (len > OTA_CHUNK) {
            len = OTA_CHUNK;
        }
        if (esp_partition_read(part, off, buf, len) != ESP_OK) {
            return ESP_FAIL;
        }
        err = esp_hosted_slave_ota_write(buf, len);
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "ota write failed at offset %u: %s", (unsigned)off, esp_err_to_name(err));
            return err;
        }
        if ((off / OTA_CHUNK) % 64 == 0) {
            ESP_LOGI(TAG, "%u/%u", (unsigned)(off + len), (unsigned)image_len);
        }
    }

    err = esp_hosted_slave_ota_end();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "ota end failed: %s", esp_err_to_name(err));
        return err;
    }
    ESP_LOGI(TAG, "image transferred");

    if (have_cp_info && esp_hosted_cp_ota_activate() == ESP_OK) {
        ESP_LOGI(TAG, "new co-processor firmware activated");
    } else {
        ESP_LOGW(TAG, "activate not available, relying on the co-processor boot loader");
    }
    remember_flashed(part);
    return ESP_OK;
}

esp_err_t hosted_ota_from_url(const char *url)
{
    if (!url || !url[0]) {
        return ESP_ERR_INVALID_ARG;
    }

    esp_http_client_config_t cfg = {
        .url = url,
        .timeout_ms = 10000,
    };
    esp_http_client_handle_t client = esp_http_client_init(&cfg);
    if (!client) {
        return ESP_FAIL;
    }

    esp_err_t err = esp_http_client_open(client, 0);
    if (err != ESP_OK) {
        esp_http_client_cleanup(client);
        return err;
    }
    int content_len = esp_http_client_fetch_headers(client);
    if (content_len <= 0) {
        ESP_LOGE(TAG, "no content length for %s", url);
        esp_http_client_close(client);
        esp_http_client_cleanup(client);
        return ESP_FAIL;
    }

    ESP_LOGI(TAG, "downloading %d bytes from %s", content_len, url);

    err = esp_hosted_slave_ota_begin();
    uint8_t buf[OTA_CHUNK];
    int total = 0;

    while (err == ESP_OK && total < content_len) {
        int want = content_len - total;
        if (want > OTA_CHUNK) {
            want = OTA_CHUNK;
        }
        int got = esp_http_client_read(client, (char *)buf, want);
        if (got <= 0) {
            err = ESP_FAIL;
            break;
        }
        err = esp_hosted_slave_ota_write(buf, got);
        total += got;
    }

    esp_http_client_close(client);
    esp_http_client_cleanup(client);

    if (err != ESP_OK) {
        ESP_LOGE(TAG, "download/transfer failed: %s", esp_err_to_name(err));
        return err;
    }

    ESP_RETURN_ON_ERROR(esp_hosted_slave_ota_end(), TAG, "ota end");
    if (esp_hosted_cp_ota_activate() == ESP_OK) {
        ESP_LOGI(TAG, "new co-processor firmware activated");
    }
    return ESP_OK;
}
