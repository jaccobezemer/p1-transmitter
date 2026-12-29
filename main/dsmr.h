// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// DSMR (P1) telegram parser - portable C, no ESP-IDF dependencies.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct {
    // Instantaneous values. NAN when not present in the telegram.
    float p_import_w;          // 1-0:1.7.0  (kW -> W)
    float p_export_w;          // 1-0:2.7.0
    float p_import_l_w[3];     // 1-0:21/41/61.7.0
    float p_export_l_w[3];     // 1-0:22/42/62.7.0
    float u_l_v[3];            // 1-0:32/52/72.7.0
    float i_l_a[3];            // 1-0:31/51/71.7.0
    // Energy registers (kWh). NAN when not present.
    float e_import_kwh;        // 1-0:1.8.1 + 1-0:1.8.2 (+ 1-0:1.8.0 if only that one exists)
    float e_export_kwh;        // 1-0:2.8.1 + 1-0:2.8.2 (+ 1-0:2.8.0)
    bool crc_present;
    bool crc_ok;
} dsmr_values_t;

typedef enum {
    DSMR_OK = 0,
    DSMR_ERR_NO_START,     // no '/' header
    DSMR_ERR_NO_END,       // no '!' trailer
    DSMR_ERR_CRC,          // CRC present but wrong
    DSMR_ERR_NO_POWER,     // telegram did not contain 1.7.0 / 2.7.0
} dsmr_result_t;

// CRC-16/ARC (poly 0xA001 reflected, init 0) as used by DSMR 4/5.
uint16_t dsmr_crc16(const uint8_t *data, size_t len);

// Parse one complete telegram ('/' ... '!CRC'). The buffer need not be NUL-terminated.
// require_crc: when true, a telegram without CRC (DSMR 2/3) is rejected as DSMR_ERR_CRC.
dsmr_result_t dsmr_parse(const char *buf, size_t len, bool require_crc, dsmr_values_t *out);

// Net active power at the grid connection in W: positive = import, negative = export.
// Uses 1.7.0 - 2.7.0. Returns NAN if not available.
float dsmr_net_power_w(const dsmr_values_t *v);

// Net active power per phase in W (positive = import). NAN if not available.
float dsmr_net_power_phase_w(const dsmr_values_t *v, int phase /*0..2*/);
