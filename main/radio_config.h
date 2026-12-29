// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// CC1101 radio link to the Inverter Controller. Pins and RF settings are deliberately a header and not
// Kconfig: changing them recompiles only this component. Radio on/off and the data rate are
// settings (settings.h: menuconfig default, web page).
//
// Frequency, address and sync word MUST be identical in inverter-controller/main/radio_config.h.
#pragma once

// Seeed XIAO ESP32S3, P1 Transmitter board (hardware/, E07-M1101D-SMA). SPI goes through the GPIO
// matrix, so the order differs from the XIAO silkscreen (there D8 = SCK): straight tracks.
#define RADIO_SCK_GPIO      8       // D9
#define RADIO_MOSI_GPIO     7       // D8
#define RADIO_MISO_GPIO     9       // D10
#define RADIO_CSN_GPIO      44      // D7
#define RADIO_GDO0_GPIO     -1      // sender polls; GDO0/GDO2 are not connected on the board

// 434.420 MHz: inside the 433.05-434.79 MHz SRD band (10 mW, <=10 % duty cycle; we use ~1 %),
// away from KaKu / weather stations on 433.92 MHz.
#define RADIO_FREQ_KHZ      434420
#define RADIO_ADDR          0x5A
#define RADIO_SYNC1         0xC5
#define RADIO_SYNC0         0x7A
#define RADIO_PATABLE       0xC0    // ~10 dBm (maximum of the E07 module)
