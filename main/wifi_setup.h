// WiFi credentials in NVS + setup portal (open SoftAP, web form on http://192.168.4.1).
// Same approach as SessyPilot: no credentials stored -> start the AP; after saving -> reboot.
#pragma once

#include <stdbool.h>
#include <stddef.h>

#include "esp_err.h"

#define WIFI_SETUP_AP_SSID "P1-Setup"
#define WIFI_SETUP_AP_IP   "192.168.4.1"

// Read stored credentials. Returns false when no SSID is stored. nvs_flash_init() must be done.
bool wifi_creds_load(char *ssid, size_t ssid_len, char *pass, size_t pass_len);

esp_err_t wifi_creds_save(const char *ssid, const char *pass);

// Forget the stored credentials and restart; the device then comes up in setup mode.
void wifi_creds_erase_and_restart(void);

// DNS server on port 53 that answers every name with 192.168.4.1, so a phone on one of our access
// points (setup AP, maintenance AP) detects a captive portal and opens the page itself. Idempotent.
void wifi_dns_hijack_start(void);

// Start the web form on port 80 plus a DNS server that points every name at the AP, so phones
// open the form automatically (call after the SoftAP is running).
esp_err_t wifi_portal_start(void);
