// CC1101 radio link to the P1-meterbrug. Pins and RF settings are deliberately a header and not
// Kconfig: changing them recompiles only this component. Radio on/off and the data rate are
// settings (settings.h: menuconfig default, web page).
//
// Frequency, address and sync word MUST be identical in p1-meterbrug/main/radio_config.h.
#pragma once

// LOLIN S2 mini, wiring of the old KaKu board (E07-M1101D-SMA)
#define RADIO_SCK_GPIO      34
#define RADIO_MOSI_GPIO     36
#define RADIO_MISO_GPIO     35
#define RADIO_CSN_GPIO      33
#define RADIO_GDO0_GPIO     -1      // sender polls; GDO0 (GPIO13) is not used

// 434.420 MHz: inside the 433.05-434.79 MHz SRD band (10 mW, <=10 % duty cycle; we use ~1 %),
// away from KaKu / weather stations on 433.92 MHz.
#define RADIO_FREQ_KHZ      434420
#define RADIO_ADDR          0x5A
#define RADIO_SYNC1         0xC5
#define RADIO_SYNC0         0x7A
#define RADIO_PATABLE       0xC0    // ~10 dBm (maximum of the E07 module)
