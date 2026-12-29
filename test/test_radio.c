// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// PC test for the radio packet format (p1_radio.c).
// gcc -Imain test/test_radio.c main/p1_radio.c main/dsmr.c -lm && ./a.out
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "p1_radio.h"

static int fails = 0;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)
#define NEAR(a, b, tol) (fabsf((a) - (b)) <= (tol))

int main(void)
{
    // --- full round trip
    dsmr_values_t d;
    memset(&d, 0, sizeof(d));
    d.p_import_w = 0.0f;
    d.p_export_w = 1234.0f;
    d.p_import_l_w[0] = 0.0f;   d.p_export_l_w[0] = 1500.0f;
    d.p_import_l_w[1] = 210.0f; d.p_export_l_w[1] = 0.0f;
    d.p_import_l_w[2] = 56.0f;  d.p_export_l_w[2] = 0.0f;
    d.u_l_v[0] = 231.4f; d.u_l_v[1] = 229.9f; d.u_l_v[2] = 232.0f;
    d.i_l_a[0] = 6.0f;   d.i_l_a[1] = 1.0f;   d.i_l_a[2] = 0.25f;
    d.e_import_kwh = 12345.678f;
    d.e_export_kwh = 2345.125f;

    uint8_t pkt[P1_RADIO_PAYLOAD_LEN];
    p1_radio_encode(&d, 513, pkt);
    CHECK(pkt[0] == P1_RADIO_MAGIC && pkt[1] == P1_RADIO_VERSION);
    CHECK(pkt[2] == 0x01 && pkt[3] == 0x02);                      // seq 513 little-endian

    dsmr_values_t r;
    uint16_t seq = 0;
    CHECK(p1_radio_decode(pkt, sizeof(pkt), &r, &seq));
    CHECK(seq == 513);
    CHECK(r.p_import_w == 0.0f && r.p_export_w == 1234.0f);
    CHECK(NEAR(dsmr_net_power_w(&r), -1234.0f, 0.5f));
    CHECK(r.p_export_l_w[0] == 1500.0f && r.p_import_l_w[1] == 210.0f && r.p_import_l_w[2] == 56.0f);
    CHECK(NEAR(r.u_l_v[0], 231.4f, 0.051f) && NEAR(r.u_l_v[1], 229.9f, 0.051f));
    CHECK(NEAR(r.i_l_a[2], 0.25f, 0.006f));
    CHECK(NEAR(r.e_import_kwh, 12345.678f, 0.01f));               // float precision of dsmr_values_t
    CHECK(NEAR(r.e_export_kwh, 2345.125f, 0.002f));
    CHECK(r.crc_present && r.crc_ok);

    // --- missing values survive as NAN
    dsmr_values_t m;
    memset(&m, 0, sizeof(m));
    m.p_import_w = 500.0f;
    m.p_export_w = 0.0f;
    for (int k = 0; k < 3; k++) {
        m.p_import_l_w[k] = NAN; m.p_export_l_w[k] = NAN; m.u_l_v[k] = NAN; m.i_l_a[k] = NAN;
    }
    m.e_import_kwh = NAN;
    m.e_export_kwh = NAN;
    p1_radio_encode(&m, 0, pkt);
    CHECK(p1_radio_decode(pkt, sizeof(pkt), &r, &seq));
    CHECK(r.p_import_w == 500.0f);
    CHECK(isnan(r.p_import_l_w[0]) && isnan(r.p_export_l_w[2]) && isnan(r.u_l_v[1]) && isnan(r.i_l_a[0]));
    CHECK(isnan(r.e_import_kwh) && isnan(r.e_export_kwh));
    CHECK(isnan(dsmr_net_power_phase_w(&r, 0)));

    // --- clamping instead of wrap-around
    m.p_import_l_w[0] = 50000.0f;                                 // does not fit in int16
    p1_radio_encode(&m, 0, pkt);
    CHECK(p1_radio_decode(pkt, sizeof(pkt), &r, &seq));
    CHECK(r.p_import_l_w[0] == 32767.0f);

    // --- rejected packets
    CHECK(!p1_radio_decode(pkt, sizeof(pkt) - 1, &r, &seq));      // wrong length
    pkt[0] ^= 0xFF;
    CHECK(!p1_radio_decode(pkt, sizeof(pkt), &r, &seq));          // wrong magic
    pkt[0] ^= 0xFF;
    pkt[1] = 99;
    CHECK(!p1_radio_decode(pkt, sizeof(pkt), &r, &seq));          // unknown version

    printf(fails ? "%d test(s) FAILED\n" : "all radio tests passed\n", fails);
    return fails ? 1 : 0;
}
