#include "wifi_setup.h"

#include <stdlib.h>
#include <string.h>

#include "esp_http_server.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lwip/sockets.h"
#include "nvs.h"

static const char *TAG = "wifi-setup";

#define NVS_NS     "wifi"
#define KEY_SSID   "ssid"
#define KEY_PASS   "pass"

// ------------------------------------------------------------------ DNS hijack
// Answers every DNS query with 192.168.4.1, so phones detect the captive portal and open the form
// (iOS checks captive.apple.com/hotspot-detect.html). Same approach as TimeSwitch (dns_hijack.c).
#define DNS_BUF    512
#define DNS_ANSWER 16      // bytes appended per answer

static void dns_task(void *arg)
{
    (void)arg;
    int sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (sock < 0) {
        ESP_LOGE(TAG, "DNS: socket() mislukt");
        vTaskDelete(NULL);
        return;
    }
    struct sockaddr_in addr = {
        .sin_family = AF_INET,
        .sin_addr.s_addr = htonl(INADDR_ANY),
        .sin_port = htons(53),
    };
    if (bind(sock, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
        ESP_LOGE(TAG, "DNS: bind() mislukt");
        close(sock);
        vTaskDelete(NULL);
        return;
    }
    ESP_LOGI(TAG, "DNS-hijack actief op poort 53");

    static uint8_t buf[DNS_BUF];
    static uint8_t resp[DNS_BUF];
    for (;;) {
        struct sockaddr_in client;
        socklen_t clen = sizeof(client);
        // leave room for the appended answer record
        int len = recvfrom(sock, buf, sizeof(buf) - DNS_ANSWER, 0, (struct sockaddr *)&client, &clen);
        if (len < 12) continue;
        if (buf[2] & 0x80) continue;          // not a query

        memcpy(resp, buf, (size_t)len);
        resp[2] = 0x81; resp[3] = 0x80;       // response, recursion desired + available, no error
        resp[6] = 0x00; resp[7] = 0x01;       // 1 answer
        resp[8] = 0x00; resp[9] = 0x00;       // no authority
        resp[10] = 0x00; resp[11] = 0x00;     // no additional
        int r = len;
        resp[r++] = 0xC0; resp[r++] = 0x0C;   // name: pointer to the question
        resp[r++] = 0x00; resp[r++] = 0x01;   // type A
        resp[r++] = 0x00; resp[r++] = 0x01;   // class IN
        resp[r++] = 0x00; resp[r++] = 0x00; resp[r++] = 0x00; resp[r++] = 0x3C;   // TTL 60 s
        resp[r++] = 0x00; resp[r++] = 0x04;   // 4 bytes
        resp[r++] = 192; resp[r++] = 168; resp[r++] = 4; resp[r++] = 1;
        sendto(sock, resp, (size_t)r, 0, (struct sockaddr *)&client, clen);
    }
}

void wifi_dns_hijack_start(void)
{
    static bool started = false;
    if (started) return;
    started = true;
    xTaskCreate(dns_task, "dns_hijack", 4096, NULL, 5, NULL);
}

// ------------------------------------------------------------------ NVS
bool wifi_creds_load(char *ssid, size_t ssid_len, char *pass, size_t pass_len)
{
    ssid[0] = '\0';
    pass[0] = '\0';
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READONLY, &h) != ESP_OK) return false;
    size_t n = ssid_len;
    if (nvs_get_str(h, KEY_SSID, ssid, &n) != ESP_OK) ssid[0] = '\0';
    n = pass_len;
    if (nvs_get_str(h, KEY_PASS, pass, &n) != ESP_OK) pass[0] = '\0';
    nvs_close(h);
    return ssid[0] != '\0';
}

esp_err_t wifi_creds_save(const char *ssid, const char *pass)
{
    nvs_handle_t h;
    esp_err_t err = nvs_open(NVS_NS, NVS_READWRITE, &h);
    if (err != ESP_OK) return err;
    err = nvs_set_str(h, KEY_SSID, ssid);
    if (err == ESP_OK) err = nvs_set_str(h, KEY_PASS, pass);
    if (err == ESP_OK) err = nvs_commit(h);
    nvs_close(h);
    return err;
}

void wifi_creds_erase_and_restart(void)
{
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READWRITE, &h) == ESP_OK) {
        nvs_erase_all(h);
        nvs_commit(h);
        nvs_close(h);
    }
    ESP_LOGW(TAG, "WiFi-gegevens gewist, herstart in setup-modus");
    vTaskDelay(pdMS_TO_TICKS(500));
    esp_restart();
}

// ------------------------------------------------------------------ web form
static void url_decode(char *dst, const char *src, size_t max)
{
    size_t i = 0;
    while (*src && i < max - 1) {
        if (*src == '+') {
            dst[i++] = ' ';
            src++;
        } else if (*src == '%' && src[1] && src[2]) {
            char hex[3] = {src[1], src[2], 0};
            dst[i++] = (char)strtol(hex, NULL, 16);
            src += 3;
        } else {
            dst[i++] = *src++;
        }
    }
    dst[i] = '\0';
}

static const char PAGE_STYLE[] =
    "<meta charset='utf-8'><meta name='viewport' content='width=device-width,initial-scale=1'>"
    "<style>body{font-family:sans-serif;background:#1e1e1e;color:#ccc;display:flex;"
    "justify-content:center;align-items:center;min-height:100vh;margin:0}"
    ".box{background:#2a2a2a;padding:2em;border-radius:12px;text-align:center;max-width:380px;width:90%}"
    "h2{color:#3DDC84;margin-top:0}.sub{color:#888;font-size:13px;margin-bottom:1.5em}"
    "label{display:block;text-align:left;margin-bottom:4px;font-size:14px;color:#aaa}"
    "input{width:100%;box-sizing:border-box;background:#333;color:#fff;border:1px solid #555;"
    "border-radius:6px;padding:10px;font-size:14px;margin-bottom:1em}"
    "button{background:#4CAF50;color:#fff;border:none;padding:12px 32px;border-radius:6px;"
    "font-size:16px;cursor:pointer;width:100%}</style>";

static const char FORM_BODY[] =
    "<title>P1-zender WiFi</title></head><body><div class='box'>"
    "<h2>WiFi instellen</h2><p class='sub'>Verbind de P1-zender met je netwerk</p>"
    "<form method='post' action='/'>"
    "<label>WiFi-naam (SSID)</label>"
    "<input type='text' name='ssid' maxlength='32' required>"
    "<label>Wachtwoord</label>"
    "<input type='password' name='password' maxlength='64' placeholder='leeg = open netwerk'>"
    "<button type='submit'>Opslaan en verbinden</button>"
    "</form></div></body></html>";

static esp_err_t get_handler(httpd_req_t *req)
{
    httpd_resp_set_type(req, "text/html");
    httpd_resp_send_chunk(req, "<!DOCTYPE html><html><head>", HTTPD_RESP_USE_STRLEN);
    httpd_resp_send_chunk(req, PAGE_STYLE, HTTPD_RESP_USE_STRLEN);
    httpd_resp_send_chunk(req, FORM_BODY, HTTPD_RESP_USE_STRLEN);
    return httpd_resp_send_chunk(req, NULL, 0);
}

static void restart_cb(void *arg)
{
    (void)arg;
    esp_restart();
}

static esp_err_t post_handler(httpd_req_t *req)
{
    char body[256] = {0};
    int len = httpd_req_recv(req, body, sizeof(body) - 1);
    if (len <= 0) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Geen data");
        return ESP_FAIL;
    }
    body[len] = '\0';

    char ssid_enc[100] = {0}, pass_enc[200] = {0};
    httpd_query_key_value(body, "ssid", ssid_enc, sizeof(ssid_enc));
    httpd_query_key_value(body, "password", pass_enc, sizeof(pass_enc));
    char ssid[33] = {0}, pass[65] = {0};
    url_decode(ssid, ssid_enc, sizeof(ssid));
    url_decode(pass, pass_enc, sizeof(pass));

    if (ssid[0] == '\0') {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "SSID mag niet leeg zijn");
        return ESP_FAIL;
    }
    if (wifi_creds_save(ssid, pass) != ESP_OK) {
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Opslaan mislukt");
        return ESP_FAIL;
    }
    ESP_LOGI(TAG, "WiFi-gegevens opgeslagen (SSID '%s'), herstart", ssid);

    httpd_resp_set_type(req, "text/html");
    httpd_resp_send_chunk(req, "<!DOCTYPE html><html><head>", HTTPD_RESP_USE_STRLEN);
    httpd_resp_send_chunk(req, PAGE_STYLE, HTTPD_RESP_USE_STRLEN);
    httpd_resp_send_chunk(req, "<title>Opgeslagen</title></head><body><div class='box'><h2>Opgeslagen</h2>"
                               "<p>De P1-zender herstart en verbindt met het opgegeven netwerk. "
                               "Het IP-adres staat daarna in de log; de led brandt als er een ontvanger gevonden is.</p></div></body></html>",
                          HTTPD_RESP_USE_STRLEN);
    httpd_resp_send_chunk(req, NULL, 0);

    // restart after 2 s so the response is delivered first
    const esp_timer_create_args_t ta = {.callback = restart_cb, .name = "setup_rst"};
    esp_timer_handle_t t;
    if (esp_timer_create(&ta, &t) == ESP_OK) esp_timer_start_once(t, 2000 * 1000);
    else esp_restart();
    return ESP_OK;
}

// Captive-portal detection requests (Apple /hotspot-detect.html, Android /generate_204, Windows
// /connecttest.txt, ...) and any other URL: redirect to the form.
static esp_err_t redirect_handler(httpd_req_t *req)
{
    httpd_resp_set_status(req, "302 Found");
    httpd_resp_set_hdr(req, "Location", "http://" WIFI_SETUP_AP_IP "/");
    httpd_resp_send(req, NULL, 0);
    return ESP_OK;
}

esp_err_t wifi_portal_start(void)
{
    static httpd_handle_t server = NULL;
    if (server) return ESP_OK;
    httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
    cfg.server_port = 80;
    cfg.stack_size = 4096;
    cfg.uri_match_fn = httpd_uri_match_wildcard;
    // A phone that leaves the AP (e.g. to open its password manager) does not close its TCP
    // connections; they stay open on our side. Without purging, all sockets fill up (accept
    // error 23 = ENFILE) and the page no longer loads after reconnecting.
    cfg.lru_purge_enable = true;
    cfg.max_open_sockets = 10;     // CONFIG_LWIP_MAX_SOCKETS (16) minus httpd's own 3 and DNS
    esp_err_t err = httpd_start(&server, &cfg);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Webserver starten mislukt: %s", esp_err_to_name(err));
        return err;
    }
    // exact handlers first: they take precedence over the wildcard
    httpd_uri_t get_uri = {.uri = "/", .method = HTTP_GET, .handler = get_handler};
    httpd_uri_t post_uri = {.uri = "/", .method = HTTP_POST, .handler = post_handler};
    httpd_uri_t redirect_uri = {.uri = "/*", .method = HTTP_GET, .handler = redirect_handler};
    httpd_register_uri_handler(server, &get_uri);
    httpd_register_uri_handler(server, &post_uri);
    httpd_register_uri_handler(server, &redirect_uri);
    wifi_dns_hijack_start();
    ESP_LOGI(TAG, "Setup-portaal: verbind met '%s' en open http://%s", WIFI_SETUP_AP_SSID, WIFI_SETUP_AP_IP);
    return ESP_OK;
}
