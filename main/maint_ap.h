// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// Maintenance access point for "ESP-NOW without WiFi connection": an open AP on the ESP-NOW channel,
// so the web page (status, settings, OTA) and the network log are reachable at 192.168.4.1 without
// a router. ESP-NOW keeps working on the same channel. Identical in p1-transmitter and inverter-controller.
#pragma once

#include <stdbool.h>

#define MAINT_AP_IP          "192.168.4.1"
#define MAINT_AP_TIMEOUT_MIN 30      // switched on by the button: off again after this long

// Call once in standalone mode, after esp_wifi_start() in STA mode on the fixed channel.
// always_on: the AP stays on. Otherwise it is off until maint_ap_toggle(); it also comes back on
// once when maint_ap_before_restart() was called before the restart (OTA / restart from the web page).
void maint_ap_init(const char *ssid, int channel, bool always_on);

// Switch on/off (no-op when not initialised). Returns the new state.
bool maint_ap_toggle(void);

// Off, unless it is configured to stay on always (after the device joined a WiFi network).
void maint_ap_release(void);
void maint_ap_set(bool on);
bool maint_ap_active(void);
const char *maint_ap_ssid(void);

// Call right before a restart: an active AP comes back on after it (one time).
void maint_ap_before_restart(void);
