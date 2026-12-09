#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"

esp_err_t net_init(void);
esp_err_t net_connect(uint32_t timeout_ms);
esp_err_t net_scan_ssids(char ssids[][33], int max, int *count);
