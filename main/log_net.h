// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// Log output over the network: every ESP_LOGx line also goes into a RAM ring buffer, and a small
// TCP server (port LOG_NET_PORT) streams it to one client. On connect the client first gets the
// buffered history (boot messages included), then live output.
//
// Reading on the PC:   python tools/netlog.py p1-transmitter.local
//                 or:   telnet p1-transmitter.local 23
#pragma once

#define LOG_NET_PORT 23

// Call as early as possible in app_main (before other logging) so the boot messages are kept.
void log_net_init(void);

// Start the TCP server. Call after the network stack is up (esp_netif_init done).
void log_net_start_server(void);
