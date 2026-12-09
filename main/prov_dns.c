#include "prov_dns.h"

#include <string.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "prov_dns";

#define DNS_PORT      53
#define DNS_MAX_PKT   512
#define AP_ADDRESS_A  192
#define AP_ADDRESS_B  168
#define AP_ADDRESS_C  4
#define AP_ADDRESS_D  1

static void dns_task(void *arg)
{
    int sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (sock < 0) {
        ESP_LOGE(TAG, "socket failed");
        vTaskDelete(NULL);
        return;
    }

    struct sockaddr_in addr = {
        .sin_family = AF_INET,
        .sin_port = htons(DNS_PORT),
        .sin_addr.s_addr = htonl(INADDR_ANY),
    };
    if (bind(sock, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
        ESP_LOGE(TAG, "bind failed");
        close(sock);
        vTaskDelete(NULL);
        return;
    }
    ESP_LOGI(TAG, "captive dns on udp/%d", DNS_PORT);

    uint8_t pkt[DNS_MAX_PKT];
    for (;;) {
        struct sockaddr_in from;
        socklen_t from_len = sizeof(from);
        int len = recvfrom(sock, pkt, sizeof(pkt), 0, (struct sockaddr *)&from, &from_len);
        if (len < 12) {
            continue;
        }

        int q = 12;
        while (q < len && pkt[q] != 0) {
            q += pkt[q] + 1;
        }
        q += 5;
        if (q > len) {
            continue;
        }

        pkt[2] |= 0x80;
        pkt[3] = 0x80;
        pkt[6] = 0x00;
        pkt[7] = 0x01;

        int p = q;
        pkt[p++] = 0xC0;
        pkt[p++] = 0x0C;
        pkt[p++] = 0x00;
        pkt[p++] = 0x01;
        pkt[p++] = 0x00;
        pkt[p++] = 0x01;
        uint32_t ttl = htonl(60);
        memcpy(&pkt[p], &ttl, sizeof(ttl));
        p += sizeof(ttl);
        pkt[p++] = 0x00;
        pkt[p++] = 0x04;
        pkt[p++] = AP_ADDRESS_A;
        pkt[p++] = AP_ADDRESS_B;
        pkt[p++] = AP_ADDRESS_C;
        pkt[p++] = AP_ADDRESS_D;

        sendto(sock, pkt, p, 0, (struct sockaddr *)&from, from_len);
    }
}

esp_err_t prov_dns_start(void)
{
    BaseType_t created = xTaskCreate(dns_task, "prov_dns", 3072, NULL, 4, NULL);
    return created == pdPASS ? ESP_OK : ESP_ERR_NO_MEM;
}
