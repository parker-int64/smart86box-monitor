#pragma once

#include <stdint.h>
#include "esp_err.h"

/* Push a co-processor application image stored in a flash partition and
 * activate it. Both host and co-processor are restarted afterwards. */
esp_err_t hosted_ota_from_partition(const char *label);

/* Same, but streams the image from an HTTP(S) URL. */
esp_err_t hosted_ota_from_url(const char *url);
