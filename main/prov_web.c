#include "prov_web.h"
#include "wifi_creds.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include "esp_log.h"
#include "esp_check.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"

static const char *TAG = "prov_web";

#define MAX_APS        16
#define SCAN_TTL_US    (30 * 1000 * 1000)

static SemaphoreHandle_t s_scan_lock;
static char s_scan_json[1200];
static bool s_scan_valid;
static int64_t s_scan_time;

/* The page is split so the body class (server side user agent detection) can be
 * inserted without a large temporary buffer. */
static const char s_page_head[] =
    "<!DOCTYPE html><html><head><meta charset=\"utf-8\">"
    "<meta name=\"viewport\" content=\"width=device-width,initial-scale=1\">"
    "<title>smart86box setup</title><style>"
    "*{box-sizing:border-box}"
    "body{margin:0;padding:18px;background:#111;color:#eee;"
    "font-family:system-ui,-apple-system,sans-serif}"
    ".wrap{max-width:520px;margin:0 auto}"
    "h1{font-size:20px;margin:0 0 4px}p.sub{margin:0 0 16px;font-size:13px;color:#888}"
    "label{display:block;margin:16px 0 6px;font-size:13px;color:#9aa}"
    "input{width:100%;padding:11px;font-size:16px;border-radius:8px;border:1px solid #333;"
    "background:#1b1b1b;color:#eee}"
    "button{width:100%;padding:13px;font-size:16px;border:0;border-radius:8px;"
    "background:#2f81f7;color:#fff;margin-top:16px;cursor:pointer}"
    "button.alt{background:#262626;margin-top:10px}"
    "#list{margin-top:6px}"
    ".card{display:flex;justify-content:space-between;align-items:center;padding:12px 14px;"
    "border:1px solid #2a2a2a;border-radius:10px;background:#1a1a1a;margin-bottom:8px;cursor:pointer}"
    ".card:hover{border-color:#3d3d3d}"
    ".card.sel{border-color:#2f81f7;background:#16233a}"
    ".card .s{font-size:16px;overflow:hidden;text-overflow:ellipsis;white-space:nowrap}"
    ".card .r{font-size:12px;color:#888;padding-left:12px;flex:none}"
    "#msg{margin-top:14px;font-size:13px;color:#888}"
    "body.desktop{padding:48px 24px}"
    "body.desktop .panel{background:#151515;border:1px solid #242424;border-radius:16px;"
    "padding:30px 32px;box-shadow:0 18px 48px rgba(0,0,0,.45)}"
    "body.desktop h1{font-size:22px}"
    "@media (min-width:760px){body{padding:48px 24px}.panel{background:#151515;"
    "border:1px solid #242424;border-radius:16px;padding:30px 32px;"
    "box-shadow:0 18px 48px rgba(0,0,0,.45)}}"
    "</style></head><body class=\"";

static const char s_page_tail[] =
    "\"><div class=\"wrap\"><div class=\"panel\">"
    "<h1>smart86box monitor</h1>"
    "<p class=\"sub\">Pick your Wi-Fi network, then type the password.</p>"
    "<label>Available networks</label><div id=\"list\"></div>"
    "<button class=\"alt\" onclick=\"scan()\">Scan again</button>"
    "<label>Network name (SSID)</label><input id=\"ssid\" autocomplete=\"off\" placeholder=\"SSID\">"
    "<label>Password</label><input id=\"pass\" type=\"password\" placeholder=\"leave empty for open network\">"
    "<button onclick=\"join()\">Connect</button><div id=\"msg\"></div>"
    "</div></div><script>"
    "let nets=[];"
    "function render(){const l=document.getElementById('list');l.textContent='';"
    "nets.forEach((n,i)=>{const d=document.createElement('div');d.className='card';"
    "const s=document.createElement('div');s.className='s';s.textContent=n.ssid;"
    "const r=document.createElement('div');r.className='r';r.textContent=n.rssi+' dBm';"
    "d.appendChild(s);d.appendChild(r);"
    "d.onclick=()=>{document.getElementById('ssid').value=n.ssid;"
    "Array.from(l.children).forEach(c=>c.classList.remove('sel'));d.classList.add('sel');};"
    "l.appendChild(d);});}"
    "async function scan(){const m=document.getElementById('msg');m.textContent='scanning...';"
    "try{const r=await fetch('/scan');const j=await r.json();nets=j.ssids||[];render();"
    "m.textContent=nets.length?nets.length+' network(s) found':'no network found, type the SSID';}"
    "catch(e){m.textContent='scan failed, type the SSID manually'}}"
    "async function join(){const m=document.getElementById('msg');"
    "const body='ssid='+encodeURIComponent(document.getElementById('ssid').value)+"
    "'&pass='+encodeURIComponent(document.getElementById('pass').value);"
    "m.textContent='saving...';"
    "try{const r=await fetch('/connect',{method:'POST',headers:{'Content-Type':"
    "'application/x-www-form-urlencoded'},body:body});m.textContent=await r.text();}"
    "catch(e){m.textContent='device restarting, reconnect to your network'}}"
    "scan();</script></body></html>";

static bool contains_ci(const char *hay, const char *needle)
{
    size_t len = strlen(needle);

    for (const char *p = hay; *p; p++) {
        size_t i = 0;
        while (i < len && p[i] &&
               tolower((unsigned char)p[i]) == tolower((unsigned char)needle[i])) {
            i++;
        }
        if (i == len) {
            return true;
        }
    }
    return false;
}

static bool ua_is_mobile(const char *ua)
{
    static const char *markers[] = {
        "mobi", "android", "iphone", "ipod", "windows phone", "blackberry", "opera mini",
    };

    for (size_t i = 0; i < sizeof(markers) / sizeof(markers[0]); i++) {
        if (contains_ci(ua, markers[i])) {
            return true;
        }
    }
    return false;
}

static void url_decode(char *dst, size_t dst_len, const char *src, size_t src_len)
{
    size_t o = 0;

    for (size_t i = 0; i < src_len && o + 1 < dst_len; i++) {
        if (src[i] == '+') {
            dst[o++] = ' ';
        } else if (src[i] == '%' && i + 2 < src_len) {
            char hex[3] = {src[i + 1], src[i + 2], 0};
            dst[o++] = (char)strtol(hex, NULL, 16);
            i += 2;
        } else {
            dst[o++] = src[i];
        }
    }
    dst[o] = '\0';
}

static bool form_value(const char *body, const char *key, char *out, size_t out_len)
{
    size_t key_len = strlen(key);
    const char *p = body;

    while (p && *p) {
        const char *eq = strchr(p, '=');
        if (!eq) {
            break;
        }
        const char *amp = strchr(eq, '&');
        size_t name_len = eq - p;
        if (name_len == key_len && strncmp(p, key, key_len) == 0) {
            size_t val_len = amp ? (size_t)(amp - eq - 1) : strlen(eq + 1);
            url_decode(out, out_len, eq + 1, val_len);
            return true;
        }
        p = amp ? amp + 1 : NULL;
    }
    return false;
}

static void json_escape(char *dst, size_t dst_len, const char *src)
{
    size_t o = 0;

    for (; *src && o + 2 < dst_len; src++) {
        if (*src == '"' || *src == '\\') {
            dst[o++] = '\\';
        }
        dst[o++] = *src;
    }
    dst[o] = '\0';
}

static void scan_run_locked(void)
{
    wifi_mode_t mode;
    wifi_ap_record_t *records = NULL;
    uint16_t found = 0;
    char json[1024];
    int pos = 0;

    esp_wifi_get_mode(&mode);
    if (mode == WIFI_MODE_AP) {
        esp_wifi_set_mode(WIFI_MODE_APSTA);
    }

    esp_err_t err = esp_wifi_scan_start(NULL, true);
    if (err == ESP_OK) {
        err = esp_wifi_scan_get_ap_num(&found);
    }
    if (err == ESP_OK && found > 0) {
        records = calloc(found, sizeof(wifi_ap_record_t));
        if (records) {
            esp_wifi_scan_get_ap_records(&found, records);
        } else {
            found = 0;
        }
    } else {
        found = 0;
    }

    if (mode == WIFI_MODE_AP) {
        esp_wifi_set_mode(WIFI_MODE_AP);
    }

    pos += snprintf(json, sizeof(json), "{\"ssids\":[");
    for (int i = 0, n = 0; i < found && n < MAX_APS && pos < (int)sizeof(json) - 64; i++) {
        char ssid[66];
        if (records[i].ssid[0] == '\0') {
            continue;
        }
        json_escape(ssid, sizeof(ssid), (const char *)records[i].ssid);
        pos += snprintf(&json[pos], sizeof(json) - pos, "%s{\"ssid\":\"%s\",\"rssi\":%d}",
                        n ? "," : "", ssid, records[i].rssi);
        n++;
    }
    pos += snprintf(&json[pos], sizeof(json) - pos, "]}");
    free(records);

    memcpy(s_scan_json, json, pos + 1);
    s_scan_valid = true;
    s_scan_time = esp_timer_get_time();

    ESP_LOGD(TAG, "scan returned %u network(s)", found);
}

static esp_err_t page_get(httpd_req_t *req)
{
    char ua[160] = {0};
    const char *layout = "mobile";

    if (httpd_req_get_hdr_value_str(req, "User-Agent", ua, sizeof(ua)) == ESP_OK &&
        !ua_is_mobile(ua)) {
        layout = "desktop";
    }

    httpd_resp_set_type(req, "text/html");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    httpd_resp_send_chunk(req, s_page_head, HTTPD_RESP_USE_STRLEN);
    httpd_resp_send_chunk(req, layout, HTTPD_RESP_USE_STRLEN);
    httpd_resp_send_chunk(req, s_page_tail, HTTPD_RESP_USE_STRLEN);
    return httpd_resp_send_chunk(req, NULL, 0);
}

static esp_err_t scan_get(httpd_req_t *req)
{
    char json[sizeof(s_scan_json)];

    xSemaphoreTake(s_scan_lock, portMAX_DELAY);
    if (!s_scan_valid || (esp_timer_get_time() - s_scan_time) >= SCAN_TTL_US) {
        scan_run_locked();
    }
    memcpy(json, s_scan_json, sizeof(json));
    xSemaphoreGive(s_scan_lock);

    httpd_resp_set_type(req, "application/json");
    return httpd_resp_sendstr(req, json);
}

static esp_err_t portal_get(httpd_req_t *req)
{
    httpd_resp_set_status(req, "302 Found");
    httpd_resp_set_hdr(req, "Location", "http://192.168.4.1/");
    return httpd_resp_send(req, NULL, 0);
}

static void restart_task(void *arg)
{
    vTaskDelay(pdMS_TO_TICKS(800));
    esp_restart();
}

static esp_err_t connect_post(httpd_req_t *req)
{
    char body[256] = {0};
    char ssid[33] = {0};
    char pass[65] = {0};
    int received = httpd_req_recv(req, body, sizeof(body) - 1);

    if (received <= 0) {
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "empty body");
    }
    if (!form_value(body, "ssid", ssid, sizeof(ssid)) || ssid[0] == '\0') {
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "missing ssid");
    }
    form_value(body, "pass", pass, sizeof(pass));

    if (wifi_creds_save(ssid, pass) != ESP_OK) {
        return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "store failed");
    }

    ESP_LOGI(TAG, "credentials received for \"%s\", restarting", ssid);
    httpd_resp_sendstr(req, "Saved. Restarting, reconnect to your network.");
    xTaskCreate(restart_task, "prov_restart", 2048, NULL, 5, NULL);
    return ESP_OK;
}

static void scan_task(void *arg)
{
    xSemaphoreTake(s_scan_lock, portMAX_DELAY);
    scan_run_locked();
    xSemaphoreGive(s_scan_lock);
    vTaskDelete(NULL);
}

esp_err_t prov_web_scan_async(void)
{
    BaseType_t created = xTaskCreate(scan_task, "prov_scan", 4096, NULL, 4, NULL);
    return created == pdPASS ? ESP_OK : ESP_ERR_NO_MEM;
}

esp_err_t prov_web_register(httpd_handle_t server)
{
    static const httpd_uri_t page = {
        .uri = "/", .method = HTTP_GET, .handler = page_get,
    };
    static const httpd_uri_t scan = {
        .uri = "/scan", .method = HTTP_GET, .handler = scan_get,
    };
    static const httpd_uri_t connect = {
        .uri = "/connect", .method = HTTP_POST, .handler = connect_post,
    };
    static const httpd_uri_t catch_all = {
        .uri = "/*", .method = HTTP_GET, .handler = portal_get,
    };

    if (!s_scan_lock) {
        s_scan_lock = xSemaphoreCreateMutex();
        if (!s_scan_lock) {
            return ESP_ERR_NO_MEM;
        }
    }

    ESP_RETURN_ON_ERROR(httpd_register_uri_handler(server, &page), TAG, "/");
    ESP_RETURN_ON_ERROR(httpd_register_uri_handler(server, &scan), TAG, "/scan");
    ESP_RETURN_ON_ERROR(httpd_register_uri_handler(server, &connect), TAG, "/connect");
    ESP_RETURN_ON_ERROR(httpd_register_uri_handler(server, &catch_all), TAG, "/*");
    return ESP_OK;
}
