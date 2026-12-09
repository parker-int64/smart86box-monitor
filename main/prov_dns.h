#pragma once

#include "esp_err.h"

/* Answers every A query with the SoftAP address so that phones open the
 * captive portal by themselves. */
esp_err_t prov_dns_start(void);
