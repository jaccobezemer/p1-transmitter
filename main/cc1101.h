// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// Minimal CC1101 driver (ESP-IDF, SPI) for short fixed packets.
// Identical copy in p1-transmitter/main and inverter-controller/main: change both together.
//
// Radio settings (both sides must match): 2-GFSK at the chosen data rate (deviation and RX
// bandwidth follow from it), 6 preamble bytes, 30/32 sync word with preamble-quality gate, data
// whitening, hardware CRC with autoflush, variable length, address filter.
// The receiver stays in RX after a packet (also after a CRC error) and recalibrates periodically.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"

// Data rate. Mind the 10 % duty cycle of the 433.05-434.79 MHz band: one 71-byte packet per
// second takes ~1.5 % (38.4k), ~3 % (19.2k) or ~6 % (9.6k) of the time.
typedef enum {
    CC1101_DRATE_38K4 = 0,   // RX BW 101 kHz, deviation 19 kHz
    CC1101_DRATE_19K2,       // RX BW  81 kHz, deviation 14 kHz  (~2 dB more sensitive)
    CC1101_DRATE_9K6,        // RX BW  68 kHz, deviation 11 kHz  (~4 dB more sensitive)
} cc1101_drate_t;

typedef struct {
    int sck_gpio, mosi_gpio, miso_gpio, csn_gpio;
    int gdo0_gpio;           // receiver: packet-received interrupt; -1 = poll only (sender)
    uint32_t freq_khz;       // carrier, e.g. 434420
    uint8_t addr;            // packet address (filtered by the receiver)
    uint8_t sync1, sync0;    // sync word
    uint8_t patable;         // PA setting, 0xC0 = ~10 dBm at 433 MHz
    cc1101_drate_t drate;    // must be equal on both sides
} cc1101_cfg_t;

// "38.4 kbps" etc.
const char *cc1101_drate_name(cc1101_drate_t r);

// Reset and configure the chip. ESP_ERR_NOT_FOUND when no CC1101 answers on SPI.
esp_err_t cc1101_init(const cc1101_cfg_t *cfg);

// Result of the register read-back after configuring: -1 not checked (no chip), 0 all equal,
// otherwise the number of registers that differ; the report names the first one.
int cc1101_reg_errors(void);
const char *cc1101_reg_report(void);

// Send one packet (len <= 60) and wait until it is out (15-60 ms). The radio is IDLE afterwards.
esp_err_t cc1101_send(const uint8_t *payload, size_t len);

// Enter RX. Then call cc1101_receive() in a loop.
esp_err_t cc1101_start_rx(void);

// Wait up to timeout_ms for a packet with valid CRC. Returns the payload length (address byte
// stripped), 0 on timeout, -1 on error/garbage. Keeps the radio in RX itself.
int cc1101_receive(uint8_t *buf, size_t cap, int *rssi_dbm, uint8_t *lqi, uint32_t timeout_ms);

// Current RSSI in dBm while in RX (between packets: the noise floor). 0 when not in RX.
int cc1101_rssi_now(void);

// MARCSTATE (0x01 = IDLE, 0x0D = RX, 0x11 = RX overflow, 0x16 = TX underflow).
uint8_t cc1101_marcstate(void);
