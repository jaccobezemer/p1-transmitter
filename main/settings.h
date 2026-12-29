// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// P1 Transmitter settings: defaults from menuconfig, changed on the web page (stored in NVS).
// Pins stay in menuconfig / radio_config.h.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "cfg_store.h"

enum { LINK_UDP = 0, LINK_ESPNOW = 1 };

typedef struct {
    char hostname[32];
    int32_t low_power;         // WiFi modem sleep
    int32_t link;              // LINK_UDP / LINK_ESPNOW
    int32_t standalone;        // ESP-NOW without WiFi connection, fixed channel
    int32_t channel;           // ESP-NOW channel when standalone
    int32_t maint_ap;          // standalone: maintenance AP always on (otherwise via the button)
    int32_t radio;             // CC1101 on
    int32_t drate;             // cc1101_drate_t
    char mdns_service[24];
    char static_dest[128];
    int32_t udp_port;
    int32_t invert_rx;
    int32_t dsmr_legacy;
} p1z_settings_t;

extern p1z_settings_t g_set;
extern const cfg_table_t g_set_table;

void settings_load(void);

// ESP-NOW without WiFi connection (only meaningful with link ESP-NOW)
static inline bool set_standalone(void)
{
    return g_set.link == LINK_ESPNOW && g_set.standalone;
}
