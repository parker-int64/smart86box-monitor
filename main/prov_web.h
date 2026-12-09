#pragma once

#include "esp_http_server.h"
#include "esp_err.h"

/* Serves the provisioning UI ("/"), the AP scan ("/scan") and the credential
 * submit ("/connect") on an httpd instance owned by the caller. */
esp_err_t prov_web_register(httpd_handle_t server);

/* Runs one scan in the background so the page has a list right away. */
esp_err_t prov_web_scan_async(void);
