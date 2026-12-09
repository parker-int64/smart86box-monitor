#pragma once

#include <stdbool.h>
#include "esp_err.h"

bool wifi_creds_present(void);
esp_err_t wifi_creds_save(const char *ssid, const char *psk);
esp_err_t wifi_creds_erase(void);
/* Drops credentials that were stored by an older build without the provisioning marker. */
void wifi_creds_migrate(void);
