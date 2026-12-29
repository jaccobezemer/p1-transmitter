// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#include <stdio.h>
#include <string.h>
#include "dsmr.h"
#include "p1_framer.h"

static int fails = 0;
#define CHECK(c) do { if (!(c)) { printf("FAIL %d %s\n", __LINE__, #c); fails++; } } while (0)

int main(void) {
    const char *body = "/ISK5\\2M550T-1012\r\n\r\n1-0:1.7.0(00.250*kW)\r\n1-0:2.7.0(00.000*kW)\r\n!";
    char tg[512];
    size_t n = strlen(body);
    memcpy(tg, body, n);
    n += (size_t)sprintf(tg + n, "%04X\r\n", dsmr_crc16((const uint8_t *)body, strlen(body)));

    // stream: garbage, half telegram, then two full telegrams back to back
    char stream[2048];
    size_t s = 0;
    memcpy(stream + s, "xx\r\n12)!", 8); s += 8;
    memcpy(stream + s, tg, 30); s += 30;          // truncated telegram (meter reset mid-way)
    memcpy(stream + s, tg, n); s += n;
    memcpy(stream + s, tg, n); s += n;

    p1_framer_t f;
    p1_framer_init(&f);
    int complete = 0, valid = 0;
    for (size_t i = 0; i < s; i++) {
        if (p1_framer_feed(&f, stream[i], true)) {
            complete++;
            dsmr_values_t d;
            if (dsmr_parse(f.buf, f.len, true, &d) == DSMR_OK && d.crc_ok) valid++;
            CHECK(f.buf[0] == '/' && f.buf[f.len - 5] == '!');
        }
    }
    CHECK(complete == 2);
    CHECK(valid == 2);

    // overflow: very long telegram is dropped, the next one is still found
    p1_framer_init(&f);
    p1_framer_feed(&f, '/', true);
    for (int i = 0; i < P1_FRAMER_MAX + 10; i++) p1_framer_feed(&f, 'a', true);
    CHECK(f.overflows == 1);
    int got = 0;
    for (size_t i = 0; i < n; i++) got += p1_framer_feed(&f, tg[i], true);
    CHECK(got == 1);

    // legacy (no CRC): completes at '!'
    p1_framer_init(&f);
    got = 0;
    for (size_t i = 0; i < strlen(body); i++) got += p1_framer_feed(&f, body[i], false);
    CHECK(got == 1);

    printf(fails ? "%d FAILURES\n" : "ALL TESTS PASSED\n", fails);
    return fails != 0;
}
