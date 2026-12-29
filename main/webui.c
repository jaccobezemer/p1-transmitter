// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#include "webui.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "esp_app_desc.h"
#include "esp_app_format.h"
#include "esp_heap_caps.h"
#include "esp_http_server.h"
#include "esp_idf_version.h"
#include "esp_log.h"
#include "esp_ota_ops.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "sdkconfig.h"

#include "maint_ap.h"
#include "wifi_setup.h"

static const char *TAG = "webui";

// webui.html, embedded by CMake (EMBED_TXTFILES adds a terminating 0)
extern const char webui_html_start[] asm("_binary_webui_html_start");
extern const char webui_html_end[] asm("_binary_webui_html_end");

static webui_cfg_t s_cfg;
static httpd_handle_t s_server;
static bool s_on_probation;            // running a new OTA image that is not confirmed yet

#define BODY_MAX   2048                // settings / WiFi JSON
#define OTA_BUF    4096
// image header + first segment header + app description: enough to check the project name
#define OTA_HDR_NEED (sizeof(esp_image_header_t) + sizeof(esp_image_segment_header_t) + sizeof(esp_app_desc_t))

// ------------------------------------------------------------------ restart / probation
static void restart_cb(void *arg)
{
    (void)arg;
    esp_restart();
}

void webui_restart_later(int ms)
{
    maint_ap_before_restart();
    static esp_timer_handle_t t;
    const esp_timer_create_args_t ta = {.callback = restart_cb, .name = "web_restart"};
    if (t == NULL && esp_timer_create(&ta, &t) != ESP_OK) esp_restart();
    esp_timer_stop(t);
    esp_timer_start_once(t, (uint64_t)ms * 1000);
}

static void confirm_cb(void *arg)
{
    (void)arg;
    if (esp_ota_mark_app_valid_cancel_rollback() == ESP_OK) {
        s_on_probation = false;
        ESP_LOGI(TAG, "Nieuwe firmware draait %d s zonder problemen: definitief", WEBUI_OTA_CONFIRM_S);
    } else {
        ESP_LOGE(TAG, "Firmware definitief maken mislukt");
    }
}

void webui_ota_boot_check(void)
{
    const esp_partition_t *run = esp_ota_get_running_partition();
    const esp_partition_t *bad = esp_ota_get_last_invalid_partition();
    if (bad) ESP_LOGW(TAG, "Een eerdere update op %s is teruggedraaid (werkte niet)", bad->label);
    esp_ota_img_states_t st;
    if (run && esp_ota_get_state_partition(run, &st) == ESP_OK && st == ESP_OTA_IMG_PENDING_VERIFY) {
        s_on_probation = true;
        ESP_LOGW(TAG, "Nieuwe firmware op %s, op proef: na %d s definitief; bij een crash of herstart "
                      "eerder gaat de bootloader terug naar de vorige", run->label, WEBUI_OTA_CONFIRM_S);
        static esp_timer_handle_t t;
        const esp_timer_create_args_t ta = {.callback = confirm_cb, .name = "ota_confirm"};
        if (esp_timer_create(&ta, &t) == ESP_OK) esp_timer_start_once(t, (uint64_t)WEBUI_OTA_CONFIRM_S * 1000 * 1000);
    }
}

// ------------------------------------------------------------------ helpers
cJSON *webui_group(cJSON *groups, const char *name)
{
    cJSON *g = cJSON_CreateObject();
    cJSON_AddStringToObject(g, "n", name);
    cJSON_AddArrayToObject(g, "i");
    cJSON_AddItemToArray(groups, g);
    return g;
}

void webui_item(cJSON *group, const char *label, const char *fmt, ...)
{
    char v[128];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(v, sizeof(v), fmt, ap);
    va_end(ap);
    cJSON *row = cJSON_CreateArray();
    cJSON_AddItemToArray(row, cJSON_CreateString(label));
    cJSON_AddItemToArray(row, cJSON_CreateString(v));
    cJSON_AddItemToArray(cJSON_GetObjectItem(group, "i"), row);
}

void webui_button(cJSON *group, const char *label, const char *action)
{
    cJSON *b = cJSON_GetObjectItem(group, "b");
    if (!b) b = cJSON_AddArrayToObject(group, "b");
    cJSON *btn = cJSON_CreateArray();
    cJSON_AddItemToArray(btn, cJSON_CreateString(label));
    cJSON_AddItemToArray(btn, cJSON_CreateString(action));
    cJSON_AddItemToArray(b, btn);
}

static esp_err_t send_json(httpd_req_t *req, cJSON *root)
{
    char *s = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    if (!s) return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Geen geheugen");
    httpd_resp_set_type(req, "application/json");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    esp_err_t err = httpd_resp_sendstr(req, s);
    free(s);
    return err;
}

// Whole request body as a 0-terminated string (free() it), or NULL.
static char *read_body(httpd_req_t *req)
{
    if (req->content_len == 0 || req->content_len > BODY_MAX) return NULL;
    char *b = malloc(req->content_len + 1);
    if (!b) return NULL;
    size_t got = 0;
    int timeouts = 0;
    while (got < req->content_len) {
        int n = httpd_req_recv(req, b + got, req->content_len - got);
        if (n == HTTPD_SOCK_ERR_TIMEOUT && ++timeouts < 3) continue;
        if (n <= 0) {
            free(b);
            return NULL;
        }
        got += (size_t)n;
    }
    b[got] = '\0';
    return b;
}

static cJSON *read_json(httpd_req_t *req)
{
    char *b = read_body(req);
    if (!b) return NULL;
    cJSON *j = cJSON_Parse(b);
    free(b);
    return j;
}

static const char *reset_reason(void)
{
    switch (esp_reset_reason()) {
    case ESP_RST_POWERON: return "voeding aan";
    case ESP_RST_EXT: return "externe reset";
    case ESP_RST_SW: return "software (herstart / update)";
    case ESP_RST_PANIC: return "CRASH (panic)";
    case ESP_RST_INT_WDT: return "interrupt-watchdog";
    case ESP_RST_TASK_WDT: return "task-watchdog";
    case ESP_RST_WDT: return "watchdog";
    case ESP_RST_DEEPSLEEP: return "deep sleep";
    case ESP_RST_BROWNOUT: return "brownout (voeding)";
    case ESP_RST_USB: return "USB";
    default: return "anders";
    }
}

// ------------------------------------------------------------------ handlers
static esp_err_t page_get(httpd_req_t *req)
{
    httpd_resp_set_type(req, "text/html");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    return httpd_resp_send(req, webui_html_start, webui_html_end - webui_html_start - 1);
}

static esp_err_t status_get(httpd_req_t *req)
{
    const esp_app_desc_t *app = esp_app_get_description();
    cJSON *root = cJSON_CreateObject();
    cJSON_AddStringToObject(root, "title", s_cfg.title);
    char ver[96];
    snprintf(ver, sizeof(ver), "Versie %s, gebouwd %s %s", app->version, app->date, app->time);
    cJSON_AddStringToObject(root, "version", ver);
    cJSON *groups = cJSON_AddArrayToObject(root, "groups");
    if (s_cfg.status) s_cfg.status(groups);

    cJSON *g = webui_group(groups, "Systeem");
    int64_t up = esp_timer_get_time() / 1000000;
    webui_item(g, "In bedrijf", "%dd %02d:%02d:%02d", (int)(up / 86400), (int)(up / 3600 % 24), (int)(up / 60 % 60),
               (int)(up % 60));
    webui_item(g, "Laatste herstart", "%s", reset_reason());
    const esp_partition_t *run = esp_ota_get_running_partition();
    webui_item(g, "Firmware", "%s op %s%s", app->version, run ? run->label : "?",
               s_on_probation ? " (op proef)" : "");
    webui_item(g, "Vrij geheugen", "%u kB (laagste %u kB)", (unsigned)(esp_get_free_heap_size() / 1024),
               (unsigned)(esp_get_minimum_free_heap_size() / 1024));
    webui_item(g, "ESP-IDF", "%s", esp_get_idf_version());
    return send_json(req, root);
}

static esp_err_t settings_get(httpd_req_t *req)
{
    cJSON *root = cJSON_CreateObject();
    cJSON_AddItemToObject(root, "fields", cfg_to_json(s_cfg.cfg));
    char ssid[33], pass[65];
    wifi_creds_load(ssid, sizeof(ssid), pass, sizeof(pass));
    cJSON_AddStringToObject(root, "ssid", ssid);
    return send_json(req, root);
}

static esp_err_t settings_post(httpd_req_t *req)
{
    cJSON *j = read_json(req);
    if (!j) return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Ongeldige gegevens");
    char msg[128];
    bool ok = cfg_save_json(s_cfg.cfg, j, msg, sizeof(msg));
    cJSON_Delete(j);
    if (!ok) return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, msg);
    httpd_resp_sendstr(req, "Opgeslagen, herstarten...");
    webui_restart_later(1500);
    return ESP_OK;
}

static esp_err_t settings_reset_post(httpd_req_t *req)
{
    if (cfg_reset(s_cfg.cfg) != ESP_OK)
        return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Wissen mislukt");
    httpd_resp_sendstr(req, "Standaardwaarden, herstarten...");
    webui_restart_later(1500);
    return ESP_OK;
}

// POST /api/wifi {"ssid","pass"}: join that network now, without a restart. The credentials are
// only stored when it worked; the page follows the result with GET /api/wifi.
static esp_err_t wifi_post(httpd_req_t *req)
{
    cJSON *j = read_json(req);
    const cJSON *ssid = j ? cJSON_GetObjectItem(j, "ssid") : NULL;
    const cJSON *pass = j ? cJSON_GetObjectItem(j, "pass") : NULL;
    char msg[128] = "Ongeldige gegevens";
    bool ok = false;
    if (cJSON_IsString(ssid) && cJSON_IsString(pass))
        ok = wifi_join_start(ssid->valuestring, pass->valuestring, msg, sizeof(msg));
    cJSON_Delete(j);
    if (!ok) return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, msg);
    return httpd_resp_sendstr(req, msg);
}

static esp_err_t wifi_get(httpd_req_t *req)
{
    cJSON *root = cJSON_CreateObject();
    wifi_join_state_json(root);
    return send_json(req, root);
}

static esp_err_t wifi_scan_get(httpd_req_t *req)
{
    char msg[96];
    cJSON *arr = wifi_scan_json(msg, sizeof(msg));
    if (!arr) return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, msg);
    return send_json(req, arr);
}

// POST /api/action {"a":"<name>"}: a button from the status page.
static esp_err_t action_post(httpd_req_t *req)
{
    cJSON *j = read_json(req);
    const cJSON *a = j ? cJSON_GetObjectItem(j, "a") : NULL;
    char msg[128] = "Onbekende actie";
    bool ok = false;
    if (cJSON_IsString(a) && s_cfg.action) {
        ESP_LOGI(TAG, "Actie via de webpagina: %s", a->valuestring);
        ok = s_cfg.action(a->valuestring, msg, sizeof(msg));
    }
    cJSON_Delete(j);
    if (!ok) return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, msg);
    return httpd_resp_sendstr(req, msg);
}

// POST /api/live {"k":"<key>","v":<number>,"store":0|1}: a CFG_F_LIVE setting, applied at once.
// The page sends store 0 while a slider moves and store 1 when it is released (saves NVS wear).
static esp_err_t live_post(httpd_req_t *req)
{
    cJSON *j = read_json(req);
    const cJSON *k = j ? cJSON_GetObjectItem(j, "k") : NULL;
    const cJSON *v = j ? cJSON_GetObjectItem(j, "v") : NULL;
    const cJSON *st = j ? cJSON_GetObjectItem(j, "store") : NULL;
    char msg[128] = "Ongeldige gegevens";
    bool ok = false;
    if (!s_cfg.live) {
        snprintf(msg, sizeof(msg), "Direct toepassen niet beschikbaar");
    } else if (cJSON_IsString(k) && cJSON_IsNumber(v) && v->valuedouble >= -2147483648.0 &&
               v->valuedouble <= 2147483647.0 && v->valuedouble == (double)(int32_t)v->valuedouble) {
        bool store = cJSON_IsTrue(st) || (cJSON_IsNumber(st) && st->valueint != 0);
        ok = cfg_set_live(s_cfg.cfg, k->valuestring, (int32_t)v->valuedouble, store, msg, sizeof(msg));
        if (ok) s_cfg.live(cfg_find(s_cfg.cfg, k->valuestring));
    }
    cJSON_Delete(j);
    if (!ok) return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, msg);
    return httpd_resp_sendstr(req, msg);
}

static esp_err_t restart_post(httpd_req_t *req)
{
    httpd_resp_sendstr(req, "Herstarten...");
    webui_restart_later(1000);
    return ESP_OK;
}

// Reads and discards the rest of the request body. Without this the browser is still sending
// when the error reply arrives, gets a reset and shows "connection broken" instead of the reason.
static void ota_drain(httpd_req_t *req, size_t remaining)
{
    char tmp[512];
    int timeouts = 0;
    while (remaining > 0) {
        int n = httpd_req_recv(req, tmp, remaining < sizeof(tmp) ? remaining : sizeof(tmp));
        if (n == HTTPD_SOCK_ERR_TIMEOUT && ++timeouts < 3) continue;
        if (n <= 0) return;
        remaining -= (size_t)n;
    }
}

// remaining: body bytes not read yet (0 when the connection itself failed).
static esp_err_t ota_fail(httpd_req_t *req, esp_ota_handle_t h, char *buf, size_t remaining, const char *msg)
{
    ESP_LOGE(TAG, "Update mislukt: %s", msg);
    if (h) esp_ota_abort(h);
    free(buf);
    ota_drain(req, remaining);
    httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, msg);
    return ESP_FAIL;
}

// The uploaded image belongs to this project, or to one of webui_cfg_t.ota_projects.
static bool ota_project_ok(const char *name)
{
    const esp_app_desc_t *cur = esp_app_get_description();
    if (strncmp(name, cur->project_name, sizeof(cur->project_name)) == 0) return true;
    for (const char *const *p = s_cfg.ota_projects; p && *p; p++)
        if (strncmp(name, *p, sizeof(cur->project_name)) == 0) return true;
    return false;
}

// POST /update with the raw .bin as body.
static esp_err_t ota_post(httpd_req_t *req)
{
    const esp_partition_t *part = esp_ota_get_next_update_partition(NULL);
    if (!part) return ota_fail(req, 0, NULL, req->content_len, "Geen OTA-partitie (eerst eenmaal via USB flashen)");
    if (req->content_len < OTA_HDR_NEED) return ota_fail(req, 0, NULL, req->content_len, "Bestand te klein voor firmware");
    if (req->content_len > part->size) return ota_fail(req, 0, NULL, req->content_len, "Firmware groter dan de app-partitie");
    char *buf = malloc(OTA_BUF);
    if (!buf) return ota_fail(req, 0, NULL, req->content_len, "Geen geheugen");

    ESP_LOGI(TAG, "Update ontvangen: %u bytes naar %s", (unsigned)req->content_len, part->label);
    esp_ota_handle_t h = 0;
    size_t fill = 0, remaining = req->content_len, written = 0;
    int timeouts = 0, last_pct = 0;
    while (remaining > 0) {
        size_t want = OTA_BUF - fill;
        if (want > remaining) want = remaining;
        int n = httpd_req_recv(req, buf + fill, want);
        if (n == HTTPD_SOCK_ERR_TIMEOUT && ++timeouts < 5) continue;
        if (n <= 0) return ota_fail(req, h, buf, 0, "Ontvangstfout");
        fill += (size_t)n;
        remaining -= (size_t)n;
        if (h == 0) {
            if (fill < OTA_HDR_NEED) continue;
            // Check before erasing anything: valid image, this chip, this project.
            const esp_image_header_t *ih = (const esp_image_header_t *)buf;
            esp_app_desc_t nd;
            memcpy(&nd, buf + sizeof(esp_image_header_t) + sizeof(esp_image_segment_header_t), sizeof(nd));
            if (ih->magic != ESP_IMAGE_HEADER_MAGIC || nd.magic_word != ESP_APP_DESC_MAGIC_WORD)
                return ota_fail(req, 0, buf, remaining, "Geen ESP-IDF-firmware (neem build/<project>.bin)");
            if (ih->chip_id != CONFIG_IDF_FIRMWARE_CHIP_ID)
                return ota_fail(req, 0, buf, remaining, "Firmware is voor een andere chip");
            nd.project_name[sizeof(nd.project_name) - 1] = '\0';
            if (!ota_project_ok(nd.project_name))
                return ota_fail(req, 0, buf, remaining, "Firmware is van een ander project");
            ESP_LOGI(TAG, "Nieuwe firmware: %.32s versie %.32s, gebouwd %.16s %.16s", nd.project_name, nd.version,
                     nd.date, nd.time);
            esp_err_t err = esp_ota_begin(part, OTA_WITH_SEQUENTIAL_WRITES, &h);
            if (err != ESP_OK) {
                h = 0;
                return ota_fail(req, 0, buf, remaining, "Starten van de update mislukt");
            }
        }
        if (esp_ota_write(h, buf, fill) != ESP_OK) return ota_fail(req, h, buf, remaining, "Schrijven naar flash mislukt");
        written += fill;
        fill = 0;
        int pct = (int)(written * 100 / req->content_len);
        if (pct >= last_pct + 25) {
            last_pct = pct;
            ESP_LOGI(TAG, "Update %d%%", pct);
        }
    }
    free(buf);
    esp_err_t err = esp_ota_end(h);
    if (err != ESP_OK)
        return ota_fail(req, 0, NULL, 0, err == ESP_ERR_OTA_VALIDATE_FAILED ? "Firmware beschadigd (controle mislukt)"
                                                                       : "Afronden mislukt");
    if (esp_ota_set_boot_partition(part) != ESP_OK) return ota_fail(req, 0, NULL, 0, "Opstartpartitie instellen mislukt");
    ESP_LOGW(TAG, "Update geslaagd (%u bytes), herstarten naar %s", (unsigned)written, part->label);
    httpd_resp_sendstr(req, "OK");
    webui_restart_later(1500);
    return ESP_OK;
}

// On the maintenance AP and the setup AP every unknown URL (also the captive-portal checks of phones, like
// captive.apple.com/hotspot-detect.html and /generate_204) redirects to the page, so the phone
// shows it as a "log in" page. On the home network: a normal 404.
static esp_err_t not_found(httpd_req_t *req, httpd_err_code_t err)
{
    (void)err;
    if (!maint_ap_active() && !wifi_setup_ap_active())
        return httpd_resp_send_err(req, HTTPD_404_NOT_FOUND, "Niet gevonden");
    httpd_resp_set_status(req, "302 Found");
    httpd_resp_set_hdr(req, "Location", "http://" MAINT_AP_IP "/");
    httpd_resp_send(req, NULL, 0);
    return ESP_OK;
}

// ------------------------------------------------------------------ start
esp_err_t webui_start(const webui_cfg_t *c)
{
    if (s_server) return ESP_OK;
    s_cfg = *c;
    httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
    cfg.server_port = 80;
    cfg.stack_size = 8192;               // cJSON + OTA
    cfg.max_uri_handlers = 14;
    cfg.lru_purge_enable = true;         // phones leave connections open
    cfg.max_open_sockets = 7;
    cfg.recv_wait_timeout = 10;
    esp_err_t err = httpd_start(&s_server, &cfg);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Webserver starten mislukt: %s", esp_err_to_name(err));
        return err;
    }
    const httpd_uri_t uris[] = {
        {.uri = "/", .method = HTTP_GET, .handler = page_get},
        {.uri = "/api/status", .method = HTTP_GET, .handler = status_get},
        {.uri = "/api/settings", .method = HTTP_GET, .handler = settings_get},
        {.uri = "/api/settings", .method = HTTP_POST, .handler = settings_post},
        {.uri = "/api/settings/reset", .method = HTTP_POST, .handler = settings_reset_post},
        {.uri = "/api/wifi", .method = HTTP_POST, .handler = wifi_post},
        {.uri = "/api/wifi", .method = HTTP_GET, .handler = wifi_get},
        {.uri = "/api/wifi/scan", .method = HTTP_GET, .handler = wifi_scan_get},
        {.uri = "/api/action", .method = HTTP_POST, .handler = action_post},
        {.uri = "/api/live", .method = HTTP_POST, .handler = live_post},
        {.uri = "/api/restart", .method = HTTP_POST, .handler = restart_post},
        {.uri = "/update", .method = HTTP_POST, .handler = ota_post},
    };
    for (size_t i = 0; i < sizeof(uris) / sizeof(uris[0]); i++) httpd_register_uri_handler(s_server, &uris[i]);
    httpd_register_err_handler(s_server, HTTPD_404_NOT_FOUND, not_found);
    ESP_LOGI(TAG, "Webpagina actief op poort 80 (status, instellingen, firmware-update)");
    return ESP_OK;
}
