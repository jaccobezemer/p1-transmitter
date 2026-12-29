// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// WiFi credentials in NVS, setup access point, network scan and "join": connect to a network
// first and only store the credentials when that worked, without a restart.
// Copy in p1-transmitter/main and inverter-controller/main: only WIFI_SETUP_AP_SSID differs.
//
// Setup mode (no credentials): the firmware starts an open access point and the normal web page
// (webui) on it; every unknown URL redirects to the page, so phones open it by themselves. The page
// scans, the user picks a network and types the password, the device joins while the access point
// stays up, and the access point goes off a minute after a successful join.
#pragma once

#include <stdbool.h>
#include <stddef.h>

#include "cJSON.h"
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

// The firmware started the setup access point (WIFI_SETUP_AP_SSID, open, in AP mode): starts the
// DNS redirect and marks setup mode for the web page.
void wifi_setup_ap_started(void);
bool wifi_setup_ap_active(void);

// After a successful join: switch the setup AP off, and the maintenance AP unless it is set to
// stay on, after this many seconds (time for the page to show the new address).
void wifi_setup_aps_off_later(int seconds);

// Scan for networks (blocks ~2-3 s; switches AP mode to AP+STA when needed). JSON array of
// {"s":ssid,"r":rssi,"l":locked}, strongest first, one entry per name. NULL + msg on failure.
cJSON *wifi_scan_json(char *msg, size_t msg_len);

// Once, after esp_wifi_start(). on_joined runs (in its own task) after a successful join, when the
// credentials are already stored; on_failed after a failed one. Either may be NULL.
void wifi_join_init(void (*on_joined)(void), void (*on_failed)(void));

// Start joining in the background. On failure the previous network (if any) is restored.
// Returns false with a reason in msg when it could not start.
bool wifi_join_start(const char *ssid, const char *pass, char *msg, size_t msg_len);

// A join is in progress: the firmware's own reconnect logic must keep out of the way.
bool wifi_join_busy(void);

// State for the web page: st (idle/bezig/ok/fout), ssid, ip, msg, setup, ap, and when connected
// cur (network), cip (address), crssi.
void wifi_join_state_json(cJSON *o);
