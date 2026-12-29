// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#include "wifi_setup.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cJSON.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_wifi.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "lwip/sockets.h"
#include "nvs.h"

#include "maint_ap.h"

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

// ------------------------------------------------------------------ setup AP
static volatile bool s_setup_ap;
static esp_timer_handle_t s_off_timer;

void wifi_setup_ap_started(void)
{
    s_setup_ap = true;
    wifi_dns_hijack_start();
    ESP_LOGW(TAG, "Setup-netwerk: verbind met '%s' en open http://%s", WIFI_SETUP_AP_SSID, WIFI_SETUP_AP_IP);
}

bool wifi_setup_ap_active(void)
{
    return s_setup_ap;
}

static void aps_off_cb(void *arg)
{
    (void)arg;
    if (s_setup_ap) {
        esp_wifi_set_mode(WIFI_MODE_STA);
        s_setup_ap = false;
        ESP_LOGI(TAG, "Setup-netwerk '%s' uit", WIFI_SETUP_AP_SSID);
    }
    maint_ap_release();
}

void wifi_setup_aps_off_later(int seconds)
{
    const esp_timer_create_args_t ta = {.callback = aps_off_cb, .name = "aps_off"};
    if (s_off_timer == NULL && esp_timer_create(&ta, &s_off_timer) != ESP_OK) return;
    esp_timer_stop(s_off_timer);
    esp_timer_start_once(s_off_timer, (uint64_t)seconds * 1000 * 1000);
}

// ------------------------------------------------------------------ station helpers
// The station interface is needed to scan and to join; in setup mode only the AP runs.
static void sta_enable(void)
{
    if (esp_netif_get_handle_from_ifkey("WIFI_STA_DEF") == NULL) esp_netif_create_default_wifi_sta();
    wifi_mode_t m;
    if (esp_wifi_get_mode(&m) == ESP_OK && m == WIFI_MODE_AP && esp_wifi_set_mode(WIFI_MODE_APSTA) == ESP_OK)
        vTaskDelay(pdMS_TO_TICKS(200));          // let the station interface start before scan/connect
}

static int cmp_rssi(const void *a, const void *b)
{
    return ((const wifi_ap_record_t *)b)->rssi - ((const wifi_ap_record_t *)a)->rssi;
}

#define SCAN_MAX 30

cJSON *wifi_scan_json(char *msg, size_t msg_len)
{
    sta_enable();
    wifi_scan_config_t sc = {.show_hidden = false};
    esp_err_t err = esp_wifi_scan_start(&sc, true);      // blocking, ~2-3 s
    if (err != ESP_OK) {
        snprintf(msg, msg_len, err == ESP_ERR_WIFI_STATE ? "Apparaat is bezig met verbinden; probeer het zo opnieuw"
                                                         : "Zoeken mislukt (%s)", esp_err_to_name(err));
        return NULL;
    }
    uint16_t n = SCAN_MAX;
    wifi_ap_record_t *r = calloc(SCAN_MAX, sizeof(*r));
    if (!r) {
        esp_wifi_clear_ap_list();
        snprintf(msg, msg_len, "Geen geheugen");
        return NULL;
    }
    esp_wifi_scan_get_ap_records(&n, r);
    qsort(r, n, sizeof(*r), cmp_rssi);
    cJSON *arr = cJSON_CreateArray();
    for (int i = 0; i < n; i++) {
        const char *ssid = (const char *)r[i].ssid;
        if (ssid[0] == '\0') continue;
        bool dup = false;                                  // same name, other access point: strongest only
        for (int k = 0; k < i && !dup; k++) dup = strcmp(ssid, (const char *)r[k].ssid) == 0;
        if (dup) continue;
        cJSON *o = cJSON_CreateObject();
        cJSON_AddStringToObject(o, "s", ssid);
        cJSON_AddNumberToObject(o, "r", r[i].rssi);
        cJSON_AddBoolToObject(o, "l", r[i].authmode != WIFI_AUTH_OPEN);
        cJSON_AddItemToArray(arr, o);
    }
    free(r);
    return arr;
}

// ------------------------------------------------------------------ join (connect, then save)
typedef enum { J_IDLE = 0, J_BUSY, J_OK, J_FAIL } join_state_t;

#define JOIN_TIMEOUT_S 25
#define JOIN_TRIES     4

static SemaphoreHandle_t s_jlock;
static esp_timer_handle_t s_jtimer;
static volatile join_state_t s_jst;
static char s_jssid[33], s_jpass[65], s_jmsg[96], s_jip[16];
static int s_jtries;
static bool s_have_old;
static wifi_config_t s_old;
static void (*s_on_joined)(void);
static void (*s_on_failed)(void);

static void cb_task(void *arg)
{
    void (*fn)(void) = (void (*)(void))arg;
    if (fn) fn();
    vTaskDelete(NULL);
}

// Call with s_jlock held.
static void join_fail(const char *why)
{
    if (s_jst != J_BUSY) return;
    esp_timer_stop(s_jtimer);
    s_jst = J_FAIL;
    strlcpy(s_jmsg, why, sizeof(s_jmsg));
    ESP_LOGW(TAG, "Verbinden met '%s' mislukt: %s", s_jssid, why);
    esp_wifi_disconnect();
    if (s_have_old) {                      // back to the network that worked before
        esp_wifi_set_config(WIFI_IF_STA, &s_old);
        esp_wifi_connect();
    }
    if (s_on_failed) xTaskCreate(cb_task, "wifi_fail", 3072, (void *)s_on_failed, 5, NULL);
}

static void join_timeout(void *arg)
{
    (void)arg;
    xSemaphoreTake(s_jlock, portMAX_DELAY);
    join_fail("geen verbinding binnen 25 s (bereik of wachtwoord?)");
    xSemaphoreGive(s_jlock);
}

static void join_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg;
    if (s_jst != J_BUSY) return;
    xSemaphoreTake(s_jlock, portMAX_DELAY);
    if (s_jst != J_BUSY) {
        xSemaphoreGive(s_jlock);
        return;
    }
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        const wifi_event_sta_disconnected_t *e = data;
        // the disconnect from the previous network also arrives here: only count the new one
        if (e->ssid_len == strlen(s_jssid) && memcmp(e->ssid, s_jssid, e->ssid_len) == 0) {
            int r = e->reason;
            bool notfound = r == WIFI_REASON_NO_AP_FOUND || r == WIFI_REASON_NO_AP_FOUND_W_COMPATIBLE_SECURITY ||
                            r == WIFI_REASON_NO_AP_FOUND_IN_AUTHMODE_THRESHOLD ||
                            r == WIFI_REASON_NO_AP_FOUND_IN_RSSI_THRESHOLD;
            bool badpass = r == WIFI_REASON_AUTH_FAIL || r == WIFI_REASON_4WAY_HANDSHAKE_TIMEOUT ||
                           r == WIFI_REASON_HANDSHAKE_TIMEOUT || r == WIFI_REASON_AUTH_EXPIRE ||
                           r == WIFI_REASON_MIC_FAILURE;
            ESP_LOGI(TAG, "Poging %d naar '%s' mislukt (reden %d)", s_jtries + 1, s_jssid, r);
            if (++s_jtries >= JOIN_TRIES) {
                join_fail(notfound  ? "netwerk niet gevonden (naam of bereik?)"
                          : badpass ? "wachtwoord onjuist"
                                    : "verbinden lukt niet");
            } else {
                xSemaphoreGive(s_jlock);
                vTaskDelay(pdMS_TO_TICKS(500));
                if (s_jst == J_BUSY) esp_wifi_connect();
                return;
            }
        }
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        const ip_event_got_ip_t *e = data;
        esp_timer_stop(s_jtimer);
        snprintf(s_jip, sizeof(s_jip), IPSTR, IP2STR(&e->ip_info.ip));
        if (wifi_creds_save(s_jssid, s_jpass) != ESP_OK) ESP_LOGE(TAG, "WiFi-gegevens opslaan mislukt");
        s_jst = J_OK;
        s_jmsg[0] = '\0';
        ESP_LOGI(TAG, "Verbonden met '%s', adres %s; gegevens bewaard", s_jssid, s_jip);
        if (s_on_joined) xTaskCreate(cb_task, "wifi_joined", 4096, (void *)s_on_joined, 5, NULL);
    }
    xSemaphoreGive(s_jlock);
}

void wifi_join_init(void (*on_joined)(void), void (*on_failed)(void))
{
    if (s_jlock) return;
    s_jlock = xSemaphoreCreateMutex();
    s_on_joined = on_joined;
    s_on_failed = on_failed;
    const esp_timer_create_args_t ta = {.callback = join_timeout, .name = "wifi_join"};
    esp_timer_create(&ta, &s_jtimer);
    esp_event_handler_register(WIFI_EVENT, WIFI_EVENT_STA_DISCONNECTED, join_event, NULL);
    esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, join_event, NULL);
}

bool wifi_join_busy(void)
{
    return s_jst == J_BUSY;
}

bool wifi_join_start(const char *ssid, const char *pass, char *msg, size_t msg_len)
{
    size_t ls = strlen(ssid), lp = strlen(pass);
    if (!s_jlock) {
        snprintf(msg, msg_len, "Niet beschikbaar");
        return false;
    }
    if (ls == 0 || ls > 32) {
        snprintf(msg, msg_len, "WiFi-naam: 1 tot 32 tekens");
        return false;
    }
    if (lp > 64 || (lp > 0 && lp < 8)) {
        snprintf(msg, msg_len, "Wachtwoord: leeg (open netwerk) of 8 tot 64 tekens");
        return false;
    }
    xSemaphoreTake(s_jlock, portMAX_DELAY);
    if (s_jst == J_BUSY) {
        xSemaphoreGive(s_jlock);
        snprintf(msg, msg_len, "Er wordt al verbonden; even wachten");
        return false;
    }
    sta_enable();
    s_have_old = esp_wifi_get_config(WIFI_IF_STA, &s_old) == ESP_OK && s_old.sta.ssid[0] != '\0';
    strlcpy(s_jssid, ssid, sizeof(s_jssid));
    strlcpy(s_jpass, pass, sizeof(s_jpass));
    s_jip[0] = '\0';
    s_jmsg[0] = '\0';
    s_jtries = 0;
    wifi_config_t wc = {0};
    strlcpy((char *)wc.sta.ssid, ssid, sizeof(wc.sta.ssid));
    strlcpy((char *)wc.sta.password, pass, sizeof(wc.sta.password));
    wc.sta.threshold.authmode = lp ? WIFI_AUTH_WPA2_PSK : WIFI_AUTH_OPEN;
    s_jst = J_BUSY;
    esp_wifi_disconnect();
    esp_err_t err = esp_wifi_set_config(WIFI_IF_STA, &wc);
    if (err == ESP_OK) err = esp_wifi_connect();
    if (err != ESP_OK) {
        s_jst = J_FAIL;
        snprintf(s_jmsg, sizeof(s_jmsg), "starten mislukt (%s)", esp_err_to_name(err));
        xSemaphoreGive(s_jlock);
        snprintf(msg, msg_len, "Verbinden starten mislukt (%s)", esp_err_to_name(err));
        return false;
    }
    esp_timer_stop(s_jtimer);
    esp_timer_start_once(s_jtimer, (uint64_t)JOIN_TIMEOUT_S * 1000 * 1000);
    ESP_LOGI(TAG, "Verbinden met '%s' (pas na succes bewaard)", ssid);
    xSemaphoreGive(s_jlock);
    snprintf(msg, msg_len, "Verbinden met '%s'...", ssid);
    return true;
}

void wifi_join_state_json(cJSON *o)
{
    static const char *const ST[] = {"idle", "bezig", "ok", "fout"};
    cJSON_AddStringToObject(o, "st", ST[s_jst]);
    cJSON_AddStringToObject(o, "ssid", s_jssid);
    cJSON_AddStringToObject(o, "ip", s_jip);
    cJSON_AddStringToObject(o, "msg", s_jmsg);
    cJSON_AddBoolToObject(o, "setup", s_setup_ap);
    cJSON_AddBoolToObject(o, "ap", s_setup_ap || maint_ap_active());
    wifi_ap_record_t ap;
    esp_netif_ip_info_t ip;
    esp_netif_t *sta = esp_netif_get_handle_from_ifkey("WIFI_STA_DEF");
    if (esp_wifi_sta_get_ap_info(&ap) == ESP_OK && sta && esp_netif_get_ip_info(sta, &ip) == ESP_OK &&
        ip.ip.addr != 0) {
        char b[16];
        snprintf(b, sizeof(b), IPSTR, IP2STR(&ip.ip));
        cJSON_AddStringToObject(o, "cur", (const char *)ap.ssid);
        cJSON_AddStringToObject(o, "cip", b);
        cJSON_AddNumberToObject(o, "crssi", ap.rssi);
    }
}
