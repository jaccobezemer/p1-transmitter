// P1 sender: reads DSMR telegrams from the smart meter P1 port and forwards them to the receivers
// (P1-meterbrug, ...). Links (settings.h: menuconfig default, web page):
//   - CC1101 radio (on/off): encrypted value packet (AES-CCM, radio_crypt.h)
//   - WiFi, one of:
//       UDP:     the telegram unchanged as one datagram to the receivers found via mDNS
//       ESP-NOW: the same encrypted value packet as the radio, as a broadcast
// Web page on port 80 (webui.h): status, settings, firmware update over WiFi.

#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "driver/gpio.h"
#include "driver/uart.h"
#include "esp_core_dump.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_now.h"
#include "esp_netif.h"
#include "esp_system.h"
#include "esp_task_wdt.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "lwip/inet.h"
#include "mdns.h"
#include "lwip/sockets.h"
#include "nvs.h"
#include "nvs_flash.h"

#include "cc1101.h"
#include "dsmr.h"
#include "fake_p1.h"
#include "log_net.h"
#include "maint_ap.h"
#include "p1_framer.h"
#include "p1_radio.h"
#include "radio_config.h"
#include "radio_crypt.h"
#include "settings.h"
#include "webui.h"
#include "wifi_setup.h"

static const char *TAG = "p1-zender";

#define MAX_DEST 4
#define MDNS_MISS_WARN 3           // log once when a receiver missed this many mDNS searches (it is kept)

typedef struct {
    struct sockaddr_in addr;
    bool is_static;
    int missed;                     // consecutive mDNS searches without this receiver (for logging only)
    char name[32];
} dest_t;

static dest_t s_dest[MAX_DEST];
static int s_ndest = 0;
static SemaphoreHandle_t s_dest_lock;
static int s_sock = -1;
static volatile bool s_have_ip = false;
static char s_ip[16] = "";
static bool s_setup_mode = false;      // no WiFi credentials: SoftAP + web form

static bool s_radio_ok = false;        // CC1101 found and configured
static bool s_espnow_ok = false;       // ESP-NOW initialised (WiFi method ESP-NOW)
static bool s_crypt_ok = false;        // boot counter + AES ready (radio and ESP-NOW)
static volatile bool s_fake_on = false; // test mode: fake P1 telegrams (RAM only, off after reboot)
static volatile bool s_real_seen = false; // a real telegram arrived from the meter since boot
static SemaphoreHandle_t s_proc_lock;   // process_telegram() is called from the UART and the fake task
static QueueHandle_t s_radio_q;         // 1 slot, overwritten: always the newest packet

static struct {
    uint32_t ok, crc_err, overflow, sent, send_err;
    uint32_t radio_sent, radio_err;
    uint32_t espnow_sent, espnow_err;
    float last_net_w;
    int64_t last_us;
} s_stats;

// ------------------------------------------------------------------ WiFi
// Station wanted: stored credentials and not standalone (also true after a join from the page).
static volatile bool s_sta_on = false;

static void wifi_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg;
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_START) {
        if (s_sta_on) esp_wifi_connect();
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        s_have_ip = false;
        s_ip[0] = '\0';
        if (!s_sta_on || wifi_join_busy()) return;   // setup / standalone, or the page is joining
        ESP_LOGW(TAG, "WiFi verbroken, opnieuw verbinden");
        vTaskDelay(pdMS_TO_TICKS(1000));
        if (!wifi_join_busy()) esp_wifi_connect();
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        ip_event_got_ip_t *e = (ip_event_got_ip_t *)data;
        snprintf(s_ip, sizeof(s_ip), IPSTR, IP2STR(&e->ip_info.ip));
        ESP_LOGI(TAG, "IP-adres: %s, webpagina http://%s", s_ip, s_ip);
        s_have_ip = true;
    }
}

// Returns true when connecting as station (or standalone ESP-NOW), false when the setup AP was started.
static bool wifi_init(void)
{
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    // In every mode: a network picked on the web page can be joined without a restart.
    ESP_ERROR_CHECK(esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, wifi_event, NULL));
    ESP_ERROR_CHECK(esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, wifi_event, NULL));

    if (set_standalone()) {
        // No access point and no stored credentials needed: ESP-NOW on a fixed channel. The
        // maintenance AP (always, or via the button) gives the web page and logs at 192.168.4.1.
        esp_netif_set_hostname(esp_netif_create_default_wifi_sta(), g_set.hostname);
        ESP_ERROR_CHECK(esp_wifi_init(&cfg));
        ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
        ESP_ERROR_CHECK(esp_wifi_start());
        ESP_ERROR_CHECK(esp_wifi_set_channel((uint8_t)g_set.channel, WIFI_SECOND_CHAN_NONE));
        ESP_LOGI(TAG, "Zonder WiFi-verbinding: ESP-NOW op kanaal %d", (int)g_set.channel);
        maint_ap_init(g_set.hostname, (int)g_set.channel, g_set.maint_ap);
        return true;
    }

    char ssid[33], pass[65];
    if (!wifi_creds_load(ssid, sizeof(ssid), pass, sizeof(pass))) {
        // No credentials stored: open SoftAP with the web page on it (see wifi_setup.h). The station
        // interface exists already so the page can scan and join.
        esp_netif_create_default_wifi_ap();
        esp_netif_set_hostname(esp_netif_create_default_wifi_sta(), g_set.hostname);
        ESP_ERROR_CHECK(esp_wifi_init(&cfg));
        wifi_config_t ap = {
            .ap = {
                .ssid = WIFI_SETUP_AP_SSID,
                .ssid_len = (uint8_t)strlen(WIFI_SETUP_AP_SSID),
                .channel = 1,
                .max_connection = 4,
                .authmode = WIFI_AUTH_OPEN,
            },
        };
        ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_AP));
        ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_AP, &ap));
        ESP_ERROR_CHECK(esp_wifi_start());
        ESP_LOGW(TAG, "Geen WiFi-gegevens");
        wifi_setup_ap_started();
        return false;
    }

    esp_netif_t *netif = esp_netif_create_default_wifi_sta();
    esp_netif_set_hostname(netif, g_set.hostname);
    ESP_ERROR_CHECK(esp_wifi_init(&cfg));
    s_sta_on = true;
    wifi_config_t wc = {0};
    strlcpy((char *)wc.sta.ssid, ssid, sizeof(wc.sta.ssid));
    strlcpy((char *)wc.sta.password, pass, sizeof(wc.sta.password));
    wc.sta.threshold.authmode = pass[0] ? WIFI_AUTH_WPA2_PSK : WIFI_AUTH_OPEN;
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &wc));
    ESP_ERROR_CHECK(esp_wifi_start());
    // modem sleep: lower average current when powered from the P1 port
    esp_wifi_set_ps(g_set.low_power ? WIFI_PS_MIN_MODEM : WIFI_PS_NONE);
    ESP_LOGI(TAG, "Verbinden met WiFi '%s'", ssid);
    return true;
}

// ------------------------------------------------------------------ UDP receivers (WiFi method UDP)
static int find_dest(const struct sockaddr_in *a)
{
    for (int i = 0; i < s_ndest; i++) {
        if (s_dest[i].addr.sin_addr.s_addr == a->sin_addr.s_addr && s_dest[i].addr.sin_port == a->sin_port) return i;
    }
    return -1;
}

// Discovered (non-static) receiver with this mDNS instance name, or -1.
static int find_dest_by_name(const char *name)
{
    for (int i = 0; i < s_ndest; i++) {
        if (!s_dest[i].is_static && strcmp(s_dest[i].name, name) == 0) return i;
    }
    return -1;
}

static void add_static_destinations(void)
{
    char list[128];
    strlcpy(list, g_set.static_dest, sizeof(list));
    char *save = NULL;
    for (char *tok = strtok_r(list, ", ", &save); tok && s_ndest < MAX_DEST; tok = strtok_r(NULL, ", ", &save)) {
        dest_t d = {0};
        d.addr.sin_family = AF_INET;
        d.addr.sin_port = htons((uint16_t)g_set.udp_port);
        char *colon = strchr(tok, ':');
        if (colon) {
            *colon = 0;
            d.addr.sin_port = htons((uint16_t)atoi(colon + 1));
        }
        if (inet_aton(tok, &d.addr.sin_addr) == 0) {
            ESP_LOGE(TAG, "Ongeldig vast adres '%s' (alleen IPv4)", tok);
            continue;
        }
        d.is_static = true;
        strlcpy(d.name, tok, sizeof(d.name));
        s_dest[s_ndest++] = d;
        ESP_LOGI(TAG, "Vaste bestemming: %s:%u", tok, (unsigned)ntohs(d.addr.sin_port));
    }
}

// Browse for <service>._udp and keep the receiver list up to date.
static void discovery_task(void *arg)
{
    (void)arg;
    while (!s_have_ip) vTaskDelay(pdMS_TO_TICKS(500));
    for (;;) {
        mdns_result_t *res = NULL;
        esp_err_t err = mdns_query_ptr(g_set.mdns_service, "_udp", 3000, 8, &res);
        bool seen[MAX_DEST] = {false};
        if (err == ESP_OK) {
            for (mdns_result_t *r = res; r; r = r->next) {
                if (r->port == 0) continue;
                struct sockaddr_in a = {.sin_family = AF_INET, .sin_port = htons(r->port)};
                bool have_ip = false;
                for (mdns_ip_addr_t *ip = r->addr; ip; ip = ip->next) {
                    if (ip->addr.type == ESP_IPADDR_TYPE_V4) {
                        a.sin_addr.s_addr = ip->addr.u_addr.ip4.addr;
                        have_ip = true;
                        break;
                    }
                }
                if (!have_ip && r->hostname) {
                    esp_ip4_addr_t ip4;
                    if (mdns_query_a(r->hostname, 1500, &ip4) == ESP_OK) {
                        a.sin_addr.s_addr = ip4.addr;
                        have_ip = true;
                    }
                }
                if (!have_ip) continue;
                char name[32];
                strlcpy(name, r->instance_name ? r->instance_name : (r->hostname ? r->hostname : "?"), sizeof(name));
                xSemaphoreTake(s_dest_lock, portMAX_DELAY);
                // Known by name: same receiver, possibly with a new address (DHCP).
                int i = find_dest_by_name(name);
                if (i >= 0 && find_dest(&a) != i) {
                    s_dest[i].addr = a;
                    ESP_LOGI(TAG, "Ontvanger %s heeft nieuw adres: " IPSTR ":%u", name,
                             IP2STR((esp_ip4_addr_t *)&a.sin_addr.s_addr), (unsigned)r->port);
                }
                if (i < 0) i = find_dest(&a);
                if (i < 0 && s_ndest < MAX_DEST) {
                    i = s_ndest++;
                    memset(&s_dest[i], 0, sizeof(s_dest[i]));
                    s_dest[i].addr = a;
                    strlcpy(s_dest[i].name, name, sizeof(s_dest[i].name));
                    ESP_LOGI(TAG, "Ontvanger gevonden: %s (" IPSTR ":%u)", s_dest[i].name,
                             IP2STR((esp_ip4_addr_t *)&a.sin_addr.s_addr), (unsigned)r->port);
                } else if (i < 0) {
                    ESP_LOGW(TAG, "Meer dan %d ontvangers; %s genegeerd", MAX_DEST,
                             r->instance_name ? r->instance_name : "?");
                }
                if (i >= 0) {
                    if (s_dest[i].missed >= MDNS_MISS_WARN) ESP_LOGI(TAG, "Ontvanger %s antwoordt weer op mDNS", name);
                    s_dest[i].missed = 0;
                    seen[i] = true;
                }
                xSemaphoreGive(s_dest_lock);
            }
            mdns_query_results_free(res);
        } else {
            ESP_LOGW(TAG, "mDNS-zoekopdracht mislukt: %s", esp_err_to_name(err));
        }
        // A receiver that misses mDNS answers is kept at its last known address: UDP to an address
        // that is briefly away costs nothing, dropping it loses the backup link for minutes.
        xSemaphoreTake(s_dest_lock, portMAX_DELAY);
        int dyn = 0;
        for (int i = 0; i < s_ndest; i++) {
            if (s_dest[i].is_static) continue;
            dyn++;
            if (!seen[i] && ++s_dest[i].missed == MDNS_MISS_WARN)
                ESP_LOGW(TAG, "Ontvanger %s antwoordt niet op mDNS; laatste adres blijft in gebruik", s_dest[i].name);
        }
        xSemaphoreGive(s_dest_lock);
        // search often until a receiver is found, then once a minute
        vTaskDelay(pdMS_TO_TICKS(dyn ? 60000 : 10000));
    }
}

static void send_telegram(const char *tg, size_t len)
{
    if (!s_have_ip) return;
    if (s_sock < 0) {
        s_sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
        if (s_sock < 0) return;
        int one = 1;
        setsockopt(s_sock, SOL_SOCKET, SO_BROADCAST, &one, sizeof(one));
    }
    struct sockaddr_in to[MAX_DEST];
    xSemaphoreTake(s_dest_lock, portMAX_DELAY);
    int n = s_ndest;
    for (int i = 0; i < n; i++) to[i] = s_dest[i].addr;
    xSemaphoreGive(s_dest_lock);
    for (int i = 0; i < n; i++) {
        int r = sendto(s_sock, tg, len, 0, (struct sockaddr *)&to[i], sizeof(to[i]));
        if (r < 0) {
            s_stats.send_err++;
        } else {
            s_stats.sent++;
        }
    }
}

static void mdns_setup(void)
{
    static bool done = false;
    if (done) return;
    done = true;
    ESP_ERROR_CHECK(mdns_init());
    mdns_hostname_set(g_set.hostname);
    mdns_instance_name_set("P1-zender");
    mdns_service_add(NULL, "_http", "_tcp", 80, NULL, 0);
}

// ------------------------------------------------------------------ CC1101 radio (primary link)
typedef struct {
    uint8_t b[RADIO_CRYPT_FRAME_LEN];     // encrypted frame (AES-CCM)
} radio_pkt_t;

static void radio_task(void *arg)
{
    (void)arg;
    radio_pkt_t pkt;
    for (;;) {
        if (xQueueReceive(s_radio_q, &pkt, portMAX_DELAY) != pdTRUE) continue;
        if (cc1101_send(pkt.b, sizeof(pkt.b)) == ESP_OK) s_stats.radio_sent++;
        else s_stats.radio_err++;
    }
}

static uint32_t s_radio_boot;          // boot counter in the nonce (NVS, +1 per start)

// Boot counter: part of the AES-CCM nonce, so a nonce is never reused after a restart.
static bool radio_boot_counter_next(uint32_t *out)
{
    nvs_handle_t h;
    if (nvs_open("radio", NVS_READWRITE, &h) != ESP_OK) return false;
    uint32_t boot = 0;
    nvs_get_u32(h, "boot", &boot);           // missing = 0
    boot++;
    esp_err_t err = nvs_set_u32(h, "boot", boot);
    if (err == ESP_OK) err = nvs_commit(h);
    nvs_close(h);
    if (err != ESP_OK) return false;
    *out = boot;
    return true;
}

// Shared by the radio and ESP-NOW: one counter, one AES context, the same frame on both links.
static void crypt_setup(void)
{
    if (!g_set.radio && g_set.link != LINK_ESPNOW) return;
    // Without a stored boot counter we must not send: the nonce could repeat.
    if (!radio_boot_counter_next(&s_radio_boot) || !radio_crypt_init()) {
        ESP_LOGE(TAG, "Opstartteller (NVS) of AES niet beschikbaar: geen radio en geen ESP-NOW");
        return;
    }
    s_crypt_ok = true;
    ESP_LOGI(TAG, "Versleuteld (AES-128-CCM), opstartteller %" PRIu32, s_radio_boot);
}

static void radio_setup(void)
{
    if (!g_set.radio) {
        ESP_LOGI(TAG, "Radio (CC1101) uit in de instellingen");
        return;
    }
    if (!s_crypt_ok) return;
    cc1101_cfg_t rc = {
        .sck_gpio = RADIO_SCK_GPIO, .mosi_gpio = RADIO_MOSI_GPIO, .miso_gpio = RADIO_MISO_GPIO,
        .csn_gpio = RADIO_CSN_GPIO, .gdo0_gpio = RADIO_GDO0_GPIO,
        .freq_khz = RADIO_FREQ_KHZ, .addr = RADIO_ADDR, .sync1 = RADIO_SYNC1, .sync0 = RADIO_SYNC0,
        .patable = RADIO_PATABLE, .drate = (cc1101_drate_t)g_set.drate,
    };
    if (cc1101_init(&rc) != ESP_OK) {
        ESP_LOGE(TAG, "CC1101 niet beschikbaar: alleen WiFi");
        return;
    }
    s_radio_q = xQueueCreate(1, sizeof(radio_pkt_t));
    s_radio_ok = true;
    ESP_LOGI(TAG, "Radio (CC1101) actief");
    xTaskCreate(radio_task, "radio", 3072, NULL, 9, NULL);
}

// ------------------------------------------------------------------ ESP-NOW (WiFi method ESP-NOW)
static const uint8_t ESPNOW_BCAST[ESP_NOW_ETH_ALEN] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};

// Broadcast on the channel of the access point the station is connected to; the receivers must
// be connected to the same access point. No ESP-NOW encryption: the frame is AES-CCM itself.
static void espnow_setup(void)
{
    if (!s_crypt_ok || s_espnow_ok) return;
    esp_err_t err = esp_now_init();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "ESP-NOW starten mislukt: %s", esp_err_to_name(err));
        return;
    }
    esp_now_peer_info_t peer = {0};
    memcpy(peer.peer_addr, ESPNOW_BCAST, ESP_NOW_ETH_ALEN);
    peer.channel = 0;                        // 0 = current channel (access point's, or the fixed one)
    peer.ifidx = WIFI_IF_STA;                // also with the maintenance AP on (APSTA, same channel)
    peer.encrypt = false;
    err = esp_now_add_peer(&peer);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "ESP-NOW broadcast-peer toevoegen mislukt: %s", esp_err_to_name(err));
        esp_now_deinit();
        return;
    }
    s_espnow_ok = true;
    if (set_standalone()) ESP_LOGI(TAG, "ESP-NOW actief (broadcast op vast kanaal %d)", (int)g_set.channel);
    else ESP_LOGI(TAG, "ESP-NOW actief (broadcast op het kanaal van het accesspoint)");
}

// Encrypt the values once and send the same frame over the radio and/or ESP-NOW. The receiver
// drops the second copy as a duplicate (same boot/counter).
static void link_send_values(const dsmr_values_t *d)
{
    // Called under s_proc_lock only, so the counter and the AES context have one user.
    static uint32_t ctr = 0;
    bool radio = s_radio_ok;
    // with WiFi: only when connected, i.e. on the access point's channel
    bool espnow = s_espnow_ok && (set_standalone() || s_have_ip);
    if (!s_crypt_ok || (!radio && !espnow)) return;
    uint8_t plain[P1_RADIO_PAYLOAD_LEN];
    radio_pkt_t pkt;
    ctr++;                                   // starts at 1; with the boot counter: unique nonce
    p1_radio_encode(d, (uint16_t)ctr, plain);
    if (!radio_crypt_seal(plain, s_radio_boot, ctr, pkt.b)) {
        if (radio) s_stats.radio_err++;
        if (espnow) s_stats.espnow_err++;
        return;
    }
    if (radio) xQueueOverwrite(s_radio_q, &pkt);
    if (espnow) {
        if (esp_now_send(ESPNOW_BCAST, pkt.b, sizeof(pkt.b)) == ESP_OK) s_stats.espnow_sent++;
        else s_stats.espnow_err++;
    }
}

// ------------------------------------------------------------------ telegram processing
// One complete telegram ('/' ... '!XXXX', without trailing CR/LF): parse, send over the links.
static void process_telegram(const char *tg, size_t len, bool with_crc)
{
    if (len > P1_FRAMER_MAX) return;
    xSemaphoreTake(s_proc_lock, portMAX_DELAY);
    dsmr_values_t d;
    dsmr_result_t r = dsmr_parse(tg, len, with_crc, &d);
    if (r == DSMR_ERR_CRC) {
        s_stats.crc_err++;
        xSemaphoreGive(s_proc_lock);
        return;
    }
    s_stats.ok++;
    s_stats.last_us = esp_timer_get_time();
    if (r == DSMR_OK) {
        s_stats.last_net_w = dsmr_net_power_w(&d);
        link_send_values(&d);              // CC1101 and/or ESP-NOW (encrypted values)
    }
    if (g_set.link == LINK_UDP) {
        static char out[P1_FRAMER_MAX + 4];
        memcpy(out, tg, len);
        out[len] = '\r';
        out[len + 1] = '\n';
        send_telegram(out, len + 2);       // UDP: the telegram unchanged
    }
    xSemaphoreGive(s_proc_lock);
}

// ------------------------------------------------------------------ test mode: fake P1 data
// Short press on the button toggles it. Never stored: after a reboot it is off. As soon as a real
// telegram arrives from the meter, test mode switches itself off for good (until reboot).
static void fake_task(void *arg)
{
    (void)arg;
    static fake_p1_t fk;
    static char tg[1024];
    fake_p1_init(&fk);
    uint32_t t = 0;
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(1000));
        if (!s_fake_on) continue;
        if (s_real_seen) {
            s_fake_on = false;
            ESP_LOGW(TAG, "Echte P1-data ontvangen: testmodus uitgeschakeld");
            continue;
        }
        size_t n = fake_p1_make(&fk, t++, tg, sizeof(tg));
        // strip the trailing CR/LF: process_telegram() adds it again for UDP
        while (n > 0 && (tg[n - 1] == '\r' || tg[n - 1] == '\n')) n--;
        if (n > 0) process_telegram(tg, n, true);
    }
}

// Switch test mode on or off (button and web page). False when real P1 data blocks it.
static bool fake_set(bool on)
{
    if (on && s_real_seen) {
        ESP_LOGW(TAG, "Testmodus niet mogelijk: er komt echte P1-data binnen");
        return false;
    }
    if (on != s_fake_on) {
        s_fake_on = on;
        ESP_LOGW(TAG, "Testmodus (nep-P1-data) %s", on ? "AAN" : "uit");
    }
    return true;
}

static void fake_toggle(void)
{
    fake_set(!s_fake_on);
}

// ------------------------------------------------------------------ P1 UART
static void p1_task(void *arg)
{
    (void)arg;
    const uart_port_t port = (uart_port_t)CONFIG_P1Z_UART_NUM;
    const bool with_crc = !g_set.dsmr_legacy;      // DSMR 2/3: 9600 7E1, no CRC
    uart_config_t uc = {.baud_rate = with_crc ? 115200 : 9600,
                        .data_bits = with_crc ? UART_DATA_8_BITS : UART_DATA_7_BITS,
                        .parity = with_crc ? UART_PARITY_DISABLE : UART_PARITY_EVEN,
                        .stop_bits = UART_STOP_BITS_1, .flow_ctrl = UART_HW_FLOWCTRL_DISABLE,
                        .source_clk = UART_SCLK_DEFAULT};
    ESP_ERROR_CHECK(uart_driver_install(port, 4096, 0, 0, NULL, 0));
    ESP_ERROR_CHECK(uart_param_config(port, &uc));
    ESP_ERROR_CHECK(uart_set_pin(port, UART_PIN_NO_CHANGE, CONFIG_P1Z_RX_GPIO, UART_PIN_NO_CHANGE,
                                 UART_PIN_NO_CHANGE));
    // No internal pull-up: the 10 kOhm on the board (drain BS170 -> 3V3) does that.
    gpio_pullup_dis((gpio_num_t)CONFIG_P1Z_RX_GPIO);
    // The P1 data line is inverted. The BS170 level shifter inverts it back, so RX inversion stays
    // off; a direct connection (pull-up to 3V3, no transistor) needs it on.
    if (g_set.invert_rx) ESP_ERROR_CHECK(uart_set_line_inverse(port, UART_SIGNAL_RXD_INV));
    ESP_LOGI(TAG, "P1: UART%d RX=GPIO%d %s, %s", (int)port, CONFIG_P1Z_RX_GPIO,
             with_crc ? "115200 8N1 (DSMR 4/5)" : "9600 7E1 (DSMR 2/3)",
             g_set.invert_rx ? "UART draait RX om" : "UART draait RX niet om");

    static p1_framer_t f;
    p1_framer_init(&f);
    uint8_t chunk[256];
    // Hang protection: this loop passes every 20 ms. If it gets stuck (also in process_telegram:
    // radio, UDP, ESP-NOW), the task watchdog panics: coredump in flash and a restart.
    ESP_ERROR_CHECK(esp_task_wdt_add(NULL));
    for (;;) {
        esp_task_wdt_reset();
        int n = uart_read_bytes(port, chunk, sizeof(chunk), pdMS_TO_TICKS(20));
        for (int i = 0; i < n; i++) {
            if (!p1_framer_feed(&f, (char)chunk[i], with_crc)) continue;
            s_real_seen = true;                    // ends test mode (see fake_task)
            if (s_fake_on) continue;               // do not mix with fake data in the same second
            process_telegram(f.buf, f.len, with_crc);
        }
        s_stats.overflow = f.overflows;
    }
}

// ------------------------------------------------------------------ led + button
// Led (XIAO board: D6 = GPIO43, active high):
//   setup mode (P1-Setup AP)       fast blink (5x per s)
//   no WiFi connection             slow blink (1x per s)
//   WiFi ok, no receiver found     short flash every 2 s (UDP: none via mDNS; ESP-NOW: not started)
//   sending to receiver(s)         on, briefly off for every telegram sent
//   button held 2..5 s             off (release now for the maintenance AP)
//   maintenance AP switched on     5 fast flashes (confirmation), then the normal pattern
//   maintenance AP switched off    1 long flash (1 s)
// Button (XIAO board: D5 = GPIO6, to GND, internal pull-up, active low):
//   short press (< 2 s)          test mode (fake P1 data) on/off
//   held 2..5 s, then released   maintenance AP on/off (only with ESP-NOW without WiFi connection)
//   held 5 s                     forget WiFi credentials and restart
#define LED_TICK_MS 50
#define BUTTON_LONG_MS 5000
#define BUTTON_AP_MS 2000

typedef enum { CONFIRM_NONE, CONFIRM_AP_ON, CONFIRM_AP_OFF } led_confirm_t;

// Confirmation pattern, ms since its start. Returns -1 when it is over.
static int confirm_level(led_confirm_t c, uint32_t ms)
{
    if (c == CONFIRM_AP_ON) {                   // 5 flashes of 100 ms, then 300 ms dark
        if (ms >= 1300) return -1;
        return ms < 1000 && (ms / 100) % 2 == 0;
    }
    if (c == CONFIRM_AP_OFF) {                  // 200 ms dark, 1 s on, 300 ms dark
        if (ms >= 1500) return -1;
        return ms >= 200 && ms < 1200;
    }
    return -1;
}

static void led_set(int on)
{
    if (CONFIG_P1Z_LED_GPIO >= 0) gpio_set_level((gpio_num_t)CONFIG_P1Z_LED_GPIO, on);
}

static void led_task(void *arg)
{
    (void)arg;
    if (CONFIG_P1Z_LED_GPIO >= 0) {
        gpio_reset_pin((gpio_num_t)CONFIG_P1Z_LED_GPIO);
        gpio_set_direction((gpio_num_t)CONFIG_P1Z_LED_GPIO, GPIO_MODE_OUTPUT);
    }
    if (CONFIG_P1Z_BUTTON_GPIO >= 0) {
        gpio_reset_pin((gpio_num_t)CONFIG_P1Z_BUTTON_GPIO);
        gpio_set_direction((gpio_num_t)CONFIG_P1Z_BUTTON_GPIO, GPIO_MODE_INPUT);
        gpio_set_pull_mode((gpio_num_t)CONFIG_P1Z_BUTTON_GPIO, GPIO_PULLUP_ONLY);
    }
    uint32_t t = 0, held_ms = 0, last_sent = 0, confirm_ms = 0;
    led_confirm_t confirm = CONFIRM_NONE;
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(LED_TICK_MS));
        t += LED_TICK_MS;

        if (CONFIG_P1Z_BUTTON_GPIO >= 0 && gpio_get_level((gpio_num_t)CONFIG_P1Z_BUTTON_GPIO) == 0) {
            held_ms += LED_TICK_MS;
            if (held_ms >= BUTTON_LONG_MS) {
                led_set(0);
                wifi_creds_erase_and_restart();
            }
        } else {
            // released: a short press (100 ms .. 2 s) toggles the test mode, 2..5 s the maintenance AP
            if (held_ms >= 100 && held_ms < BUTTON_AP_MS) {
                fake_toggle();
            } else if (held_ms >= BUTTON_AP_MS) {
                if (set_standalone()) {
                    confirm = maint_ap_toggle() ? CONFIRM_AP_ON : CONFIRM_AP_OFF;
                    confirm_ms = 0;
                } else {
                    ESP_LOGI(TAG, "Knop: onderhouds-AP alleen bij ESP-NOW zonder WiFi");
                }
            }
            held_ms = 0;
        }

        // While the button is held past 2 s the led stays dark: release now for the AP.
        if (held_ms >= BUTTON_AP_MS) {
            led_set(0);
            continue;
        }
        if (confirm != CONFIRM_NONE) {
            int lvl = confirm_level(confirm, confirm_ms);
            confirm_ms += LED_TICK_MS;
            if (lvl >= 0) {
                led_set(lvl);
                continue;
            }
            confirm = CONFIRM_NONE;
        }

        // "Sending" = the radio works, or the WiFi link has somewhere to send to.
        bool wifi_out = g_set.link == LINK_UDP ? (s_have_ip && s_ndest > 0)
                                               : ((set_standalone() || s_have_ip) && s_espnow_ok);
        bool output = s_radio_ok || wifi_out;
        if (output) {
            uint32_t sent = s_stats.sent + s_stats.radio_sent + s_stats.espnow_sent;
            led_set(sent == last_sent);      // off during the tick in which a telegram went out
            last_sent = sent;
        } else if (s_setup_mode) {
            led_set((t / 100) % 2);
        } else if (!s_have_ip) {
            led_set((t / 500) % 2);
        } else {
            led_set((t % 2000) < 100);
        }
    }
}

// Hang protection for what the task watchdog does not see (a task waiting forever, WiFi that never
// comes back): restart after a long silence. The network log survives the restart (RTC RAM).
#define SILENCE_RESTART_MS  (2 * 60 * 1000)    // no telegram while the meter did send before
#define NOWIFI_RESTART_MS   (10 * 60 * 1000)   // station mode without IP address

static void restart_because(const char *why)
{
    ESP_LOGE(TAG, "Herstart wegens hang-bescherming: %s", why);
    vTaskDelay(pdMS_TO_TICKS(500));   // let the network log go out
    esp_restart();
}

static void status_task(void *arg)
{
    (void)arg;
    int64_t noip_since = 0;
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(10000));
        int64_t now = esp_timer_get_time();
        int64_t age = s_stats.last_us ? (now - s_stats.last_us) / 1000 : -1;
        if (s_real_seen && !s_fake_on && age > SILENCE_RESTART_MS)
            restart_because("al 2 minuten geen P1-telegram");
        if (!s_setup_mode && !set_standalone() && !s_have_ip) {
            if (noip_since == 0) noip_since = now;
            else if ((now - noip_since) / 1000 > NOWIFI_RESTART_MS)
                restart_because("al 10 minuten geen WiFi-verbinding");
        } else {
            noip_since = 0;
        }
        if (s_fake_on) ESP_LOGW(TAG, "TESTMODUS: nep-P1-data (korte druk op knop 0 of webpagina = uit)");
        char wifi[96];
        if (g_set.link == LINK_UDP)
            snprintf(wifi, sizeof(wifi), "UDP verstuurd %" PRIu32 " fout %" PRIu32 " | ontvangers %d",
                     s_stats.sent, s_stats.send_err, s_ndest);
        else
            snprintf(wifi, sizeof(wifi), "ESP-NOW %s verstuurd %" PRIu32 " fout %" PRIu32,
                     s_espnow_ok ? "ok" : "UIT", s_stats.espnow_sent, s_stats.espnow_err);
        ESP_LOGI(TAG, "net %.0f W | telegrammen ok %" PRIu32 " CRC-fout %" PRIu32 " te lang %" PRIu32
                      " | radio %s verstuurd %" PRIu32 " fout %" PRIu32 " | %s | laatste %" PRId64 " ms geleden",
                 s_stats.last_net_w, s_stats.ok, s_stats.crc_err, s_stats.overflow,
                 !g_set.radio ? "uit" : (s_radio_ok ? "ok" : "NIET GEVONDEN"), s_stats.radio_sent,
                 s_stats.radio_err, wifi, age);
    }
}

// ------------------------------------------------------------------ web page status
static void web_status(cJSON *groups)
{
    int64_t now = esp_timer_get_time();
    cJSON *g = webui_group(groups, "P1-meter");
    if (s_stats.last_us == 0) {
        webui_item(g, "Data", "nog geen telegram ontvangen");
    } else {
        webui_item(g, "Netto vermogen", "%.0f W (%s)", (double)s_stats.last_net_w,
                   s_stats.last_net_w < 0 ? "teruglevering" : "afname");
        webui_item(g, "Laatste telegram", "%.1f s geleden", (double)(now - s_stats.last_us) / 1e6);
    }
    webui_item(g, "Telegrammen ok / CRC-fout / te lang", "%lu / %lu / %lu", (unsigned long)s_stats.ok,
               (unsigned long)s_stats.crc_err, (unsigned long)s_stats.overflow);
    webui_item(g, "Meter", "%s", g_set.dsmr_legacy ? "DSMR 2/3 (9600 7E1, RX geïnverteerd)"
                                                   : "DSMR 4/5 (115200, RX geïnverteerd)");
    if (s_fake_on) {
        webui_item(g, "TESTMODUS", "nep-P1-data, elke seconde");
        webui_button(g, "Testmodus stoppen", "test_off");
    } else if (s_real_seen) {
        webui_item(g, "Testmodus", "niet mogelijk: er komt echte P1-data binnen");
    } else {
        webui_button(g, "Testmodus starten (nep-P1-data)", "test_on");
    }

    g = webui_group(groups, "Radio (CC1101)");
    if (!g_set.radio) {
        webui_item(g, "Status", "uit (instellingen)");
    } else if (!s_radio_ok) {
        webui_item(g, "Status", "NIET GEVONDEN");
    } else {
        webui_item(g, "Status", "zendt, %s", cc1101_drate_name((cc1101_drate_t)g_set.drate));
        if (cc1101_reg_errors() == 0) webui_item(g, "Registers", "alle goed teruggelezen");
        else webui_item(g, "Registers", "%d WIJKEN AF, %s", cc1101_reg_errors(), cc1101_reg_report());
        webui_item(g, "Verstuurd / fout", "%lu / %lu", (unsigned long)s_stats.radio_sent,
                   (unsigned long)s_stats.radio_err);
    }

    g = webui_group(groups, "WiFi");
    if (set_standalone()) {
        webui_item(g, "Verbinding", "geen (ESP-NOW op kanaal %d)", (int)g_set.channel);
        if (maint_ap_active()) webui_item(g, "Onderhouds-AP", "aan: '%s', http://%s", maint_ap_ssid(), MAINT_AP_IP);
        else webui_item(g, "Onderhouds-AP", "uit (knop 2-5 s zet het aan)");
    } else {
        webui_item(g, "IP-adres", "%s (%s.local)", s_have_ip ? s_ip : "--", g_set.hostname);
        wifi_ap_record_t ap;
        if (s_have_ip && esp_wifi_sta_get_ap_info(&ap) == ESP_OK)
            webui_item(g, "Accesspoint", "%s, kanaal %d, %d dBm, BSSID %02x:%02x:%02x:%02x:%02x:%02x",
                       (const char *)ap.ssid, ap.primary, ap.rssi, ap.bssid[0], ap.bssid[1], ap.bssid[2],
                       ap.bssid[3], ap.bssid[4], ap.bssid[5]);
    }
    if (g_set.link == LINK_UDP) {
        webui_item(g, "UDP verstuurd / fout", "%lu / %lu", (unsigned long)s_stats.sent, (unsigned long)s_stats.send_err);
        xSemaphoreTake(s_dest_lock, portMAX_DELAY);
        if (s_ndest == 0) webui_item(g, "Ontvangers", "geen gevonden");
        for (int i = 0; i < s_ndest; i++) {
            char ip[16];
            inet_ntoa_r(s_dest[i].addr.sin_addr, ip, sizeof(ip));
            webui_item(g, "Ontvanger", "%s (%s:%u)%s", s_dest[i].name, ip, (unsigned)ntohs(s_dest[i].addr.sin_port),
                       s_dest[i].is_static ? ", vast" : "");
        }
        xSemaphoreGive(s_dest_lock);
    } else {
        webui_item(g, "ESP-NOW", "%s, verstuurd %lu, fout %lu", s_espnow_ok ? "aan" : "UIT",
                   (unsigned long)s_stats.espnow_sent, (unsigned long)s_stats.espnow_err);
    }
}

// Buttons on the status page (webui_button).
static bool web_action(const char *name, char *msg, size_t len)
{
    if (strcmp(name, "test_on") == 0 || strcmp(name, "test_off") == 0) {
        bool on = strcmp(name, "test_on") == 0;
        if (!fake_set(on)) {
            snprintf(msg, len, "Testmodus niet mogelijk: er komt echte P1-data binnen");
            return false;
        }
        snprintf(msg, len, on ? "Testmodus aan: elke seconde een nep-telegram" : "Testmodus uit");
        return true;
    }
    snprintf(msg, len, "Onbekende actie '%s'", name);
    return false;
}

// After a crash: put the summary of the core dump (stored in flash) in the log, so it can be read
// over the network. tools/netlog.py --elf turns the addresses into function names and lines.
// The full dump stays in flash: `idf.py -p COM4 coredump-info` (download mode) reads it all.
static void report_crash(void)
{
    if (esp_core_dump_image_check() != ESP_OK) {
        ESP_LOGW(TAG, "Geen (geldige) coredump in flash");
        return;
    }
    static char reason[200];
    if (esp_core_dump_get_panic_reason(reason, sizeof(reason)) == ESP_OK) ESP_LOGE("crash", "Reden: %s", reason);
    esp_core_dump_summary_t *sum = malloc(sizeof(*sum));
    if (sum == NULL) return;
    if (esp_core_dump_get_summary(sum) == ESP_OK) {
        ESP_LOGE("crash", "Taak '%s', PC 0x%08" PRIx32 ", exccause %" PRIu32 ", excvaddr 0x%08" PRIx32,
                 sum->exc_task, sum->exc_pc, sum->ex_info.exc_cause, sum->ex_info.exc_vaddr);
        char line[16 * 11 + 32];
        int n = snprintf(line, sizeof(line), "Backtrace:");
        for (uint32_t i = 0; i < sum->exc_bt_info.depth && i < 16 && n < (int)sizeof(line) - 12; i++)
            n += snprintf(line + n, sizeof(line) - n, " 0x%08" PRIx32, sum->exc_bt_info.bt[i]);
        ESP_LOGE("crash", "%s%s", line, sum->exc_bt_info.corrupted ? " (CORRUPT)" : "");
        ESP_LOGE("crash", "ELF-sha256 van de gecrashte firmware: %.16s", (const char *)sum->app_elf_sha256);
    }
    free(sum);
}

// Network side of the link: mDNS p1-zender.local (not standalone) + receiver search (UDP), or
// ESP-NOW. Idempotent: also called when the page joined a network in setup or standalone mode.
static void net_services_start(void)
{
    static bool discovery_started = false;
    if (!set_standalone()) mdns_setup();
    if (g_set.link == LINK_UDP) {
        if (!discovery_started) xTaskCreate(discovery_task, "mdns-zoek", 4096, NULL, 5, NULL);
        discovery_started = true;
    } else {
        espnow_setup();
    }
}

// The web page joined a network (credentials already stored by wifi_setup.c).
static void wifi_joined(void)
{
    if (set_standalone()) {
        cfg_set_int(&g_set_table, "sa", 0);    // a WiFi network was picked: no longer standalone
        ESP_LOGI(TAG, "\"ESP-NOW zonder WiFi-verbinding\" uit: verbonden met een netwerk");
    }
    s_sta_on = true;
    s_setup_mode = false;
    esp_wifi_set_ps(g_set.low_power ? WIFI_PS_MIN_MODEM : WIFI_PS_NONE);
    net_services_start();
    wifi_setup_aps_off_later(60);              // the page shows the new address meanwhile
}

// Joining failed: in standalone mode ESP-NOW sends on the fixed channel again.
static void wifi_join_failed(void)
{
    if (set_standalone()) esp_wifi_set_channel((uint8_t)g_set.channel, WIFI_SECOND_CHAN_NONE);
}

void app_main(void)
{
    log_net_init();      // first: keep all log lines (boot included) for the network log server
    static const char *const reasons[] = {
        [ESP_RST_UNKNOWN] = "onbekend", [ESP_RST_POWERON] = "voeding aan", [ESP_RST_EXT] = "externe reset",
        [ESP_RST_SW] = "software (esp_restart)", [ESP_RST_PANIC] = "CRASH (panic)",
        [ESP_RST_INT_WDT] = "interrupt-watchdog", [ESP_RST_TASK_WDT] = "task-watchdog",
        [ESP_RST_WDT] = "watchdog", [ESP_RST_DEEPSLEEP] = "deep sleep", [ESP_RST_BROWNOUT] = "brownout (voeding)",
        [ESP_RST_SDIO] = "SDIO",
    };
    esp_reset_reason_t rr = esp_reset_reason();
    const char *rs = (rr < sizeof(reasons) / sizeof(reasons[0]) && reasons[rr]) ? reasons[rr] : "anders";
    if (rr == ESP_RST_POWERON || rr == ESP_RST_SW || rr == ESP_RST_EXT) ESP_LOGI(TAG, "Herstart-reden: %s", rs);
    else ESP_LOGW(TAG, "Herstart-reden: %s (%d)", rs, (int)rr);
    if (rr == ESP_RST_PANIC || rr == ESP_RST_INT_WDT || rr == ESP_RST_TASK_WDT || rr == ESP_RST_WDT) report_crash();

    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        err = nvs_flash_init();
    }
    ESP_ERROR_CHECK(err);
    webui_ota_boot_check();   // new firmware: confirm after 60 s, otherwise back to the previous one
    settings_load();          // menuconfig defaults + values from the web page (NVS)
    s_proc_lock = xSemaphoreCreateMutex();
    s_dest_lock = xSemaphoreCreateMutex();
    if (g_set.link == LINK_UDP) add_static_destinations();
    crypt_setup();       // boot counter + AES, for the radio and ESP-NOW
    radio_setup();       // works without WiFi (also in setup mode)
    s_setup_mode = !wifi_init();
    wifi_join_init(wifi_joined, wifi_join_failed);
    // Logs over TCP port 23 (also in setup mode and on the maintenance AP, via 192.168.4.1).
    log_net_start_server();
    // Old and new project name: firmware of either may be uploaded (rename without USB).
    static const char *const ota_projects[] = {"p1_zender", "p1_udp_zender", NULL};
    static const webui_cfg_t web = {.title = "P1-zender", .cfg = &g_set_table, .status = web_status,
                                    .action = web_action, .ota_projects = ota_projects};
    webui_start(&web);    // also on the setup AP and the maintenance AP (standalone)
    if (!s_setup_mode) net_services_start();
    // In setup mode the meter is still read and sent over the radio; the WiFi link is unavailable.
    xTaskCreate(p1_task, "p1", 6144, NULL, 10, NULL);
    xTaskCreate(led_task, "led", 3072, NULL, 3, NULL);
    xTaskCreate(fake_task, "fake-p1", 4096, NULL, 4, NULL);
    xTaskCreate(status_task, "status", 3072, NULL, 2, NULL);
}
