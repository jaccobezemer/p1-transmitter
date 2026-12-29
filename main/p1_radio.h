// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// Compact P1 radio packet (CC1101 payload) - portable C, no ESP-IDF dependencies.
// Identical copy in p1-transmitter/main and inverter-controller/main: change both together.
//
// Instead of the ~1 kB DSMR telegram, the sender transmits only the values the receivers use,
// in a fixed little-endian layout of P1_RADIO_PAYLOAD_LEN bytes. Missing values (NAN in
// dsmr_values_t) are sent as a sentinel and decoded back to NAN.
//
// Layout (little-endian):
//   0  u8      magic 0xD5
//   1  u8      version (1)
//   2  u16     seq, +1 per telegram (loss detection)
//   4  i32     import W                  1-0:1.7.0          INT32_MIN  = missing
//   8  i32     export W                  1-0:2.7.0          INT32_MIN  = missing
//  12  i16[3]  import W L1..L3           1-0:21/41/61.7.0   INT16_MIN  = missing
//  18  i16[3]  export W L1..L3           1-0:22/42/62.7.0   INT16_MIN  = missing
//  24  u16[3]  voltage L1..L3, 0.1 V     1-0:32/52/72.7.0   0xFFFF     = missing
//  30  u16[3]  current L1..L3, 0.01 A    1-0:31/51/71.7.0   0xFFFF     = missing
//  36  u32     energy import, Wh         1-0:1.8.1 + 1.8.2  0xFFFFFFFF = missing
//  40  u32     energy export, Wh         1-0:2.8.1 + 2.8.2  0xFFFFFFFF = missing
//  44  (end)
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "dsmr.h"

#define P1_RADIO_MAGIC        0xD5
#define P1_RADIO_VERSION      1
#define P1_RADIO_PAYLOAD_LEN  44

// Encode d into out (P1_RADIO_PAYLOAD_LEN bytes).
void p1_radio_encode(const dsmr_values_t *d, uint16_t seq, uint8_t *out);

// Decode a payload. Returns false when length, magic or version do not match.
// The decoded values are marked crc_present/crc_ok (the radio link has its own CRC).
bool p1_radio_decode(const uint8_t *in, size_t len, dsmr_values_t *d, uint16_t *seq);
