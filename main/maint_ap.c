// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#include "maint_ap.h"

#include <string.h>

#include "esp_log.h"
#include "esp_netif.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "nvs.h"

#include "wifi_setup.h"

static const char *TAG = "onderhoud-ap";

#define NVS_NS  "maint_ap"
#define KEY_ONCE "once"

static SemaphoreHandle_t s_lock;
static esp_timer_handle_t s_timer;
static char s_ssid[33];
static int s_channel;
static bool s_always, s_on;

static void off_cb(void *arg)
{
    (void)arg;
    ESP_LOGI(TAG, "Na %d minuten vanzelf uit", MAINT_AP_TIMEOUT_MIN);
    maint_ap_set(false);
}

static bool once_flag_take(void)
{
    nvs_handle_t h;
    uint8_t once = 0;
    if (nvs_open(NVS_NS, NVS_READWRITE, &h) != ESP_OK) return false;
    if (nvs_get_u8(h, KEY_ONCE, &once) == ESP_OK) {
        nvs_erase_key(h, KEY_ONCE);
        nvs_commit(h);
    }
    nvs_close(h);
    return once != 0;
}

void maint_ap_init(const char *ssid, int channel, bool always_on)
{
    if (s_lock) return;
    s_lock = xSemaphoreCreateMutex();
    strlcpy(s_ssid, ssid, sizeof(s_ssid));
    s_channel = channel;
    s_always = always_on;
    esp_netif_create_default_wifi_ap();      // DHCP server on 192.168.4.1 once the AP runs
    const esp_timer_create_args_t ta = {.callback = off_cb, .name = "maint_ap_off"};
    esp_timer_create(&ta, &s_timer);
    bool once = once_flag_take();
    if (always_on || once) maint_ap_set(true);
    else ESP_LOGI(TAG, "Uit; knop zet het aan (open netwerk '%s', http://%s)", s_ssid, MAINT_AP_IP);
}

void maint_ap_set(bool on)
{
    if (!s_lock) return;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    if (on != s_on) {
        if (on) {
            wifi_config_t ap = {
                .ap = {
                    .channel = (uint8_t)s_channel,
                    .max_connection = 2,
                    .authmode = WIFI_AUTH_OPEN,
                },
            };
            strlcpy((char *)ap.ap.ssid, s_ssid, sizeof(ap.ap.ssid));
            ap.ap.ssid_len = (uint8_t)strlen(s_ssid);
            esp_err_t err = esp_wifi_set_mode(WIFI_MODE_APSTA);
            if (err == ESP_OK) err = esp_wifi_set_config(WIFI_IF_AP, &ap);
            esp_wifi_set_channel((uint8_t)s_channel, WIFI_SECOND_CHAN_NONE);
            if (err == ESP_OK) {
                s_on = true;
                wifi_dns_hijack_start();   // phones then open the web page by themselves
                if (!s_always) {
                    esp_timer_stop(s_timer);
                    esp_timer_start_once(s_timer, (uint64_t)MAINT_AP_TIMEOUT_MIN * 60 * 1000 * 1000);
                }
                ESP_LOGI(TAG, "Aan: open netwerk '%s' op kanaal %d, webpagina en logs via http://%s%s", s_ssid,
                         s_channel, MAINT_AP_IP, s_always ? "" : " (gaat na 30 min vanzelf uit)");
            } else {
                ESP_LOGE(TAG, "Starten mislukt: %s", esp_err_to_name(err));
                esp_wifi_set_mode(WIFI_MODE_STA);
            }
        } else {
            esp_timer_stop(s_timer);
            esp_wifi_set_mode(WIFI_MODE_STA);
            esp_wifi_set_channel((uint8_t)s_channel, WIFI_SECOND_CHAN_NONE);
            s_on = false;
            ESP_LOGI(TAG, "Uit");
        }
    }
    xSemaphoreGive(s_lock);
}

void maint_ap_release(void)
{
    if (s_on && !s_always) maint_ap_set(false);
}

bool maint_ap_toggle(void)
{
    maint_ap_set(!s_on);
    return s_on;
}

bool maint_ap_active(void)
{
    return s_on;
}

const char *maint_ap_ssid(void)
{
    return s_ssid;
}

void maint_ap_before_restart(void)
{
    if (!s_on || s_always) return;
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READWRITE, &h) != ESP_OK) return;
    if (nvs_set_u8(h, KEY_ONCE, 1) == ESP_OK) nvs_commit(h);
    nvs_close(h);
}
