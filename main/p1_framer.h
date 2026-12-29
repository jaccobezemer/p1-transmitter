// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// Collects bytes from the P1 port into complete DSMR telegrams. Portable C.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define P1_FRAMER_MAX 3072

typedef struct {
    char buf[P1_FRAMER_MAX];
    size_t len;
    bool in_telegram;
    int after_bang;      // -1: no '!' yet; otherwise number of chars seen after '!'
    uint32_t overflows;
} p1_framer_t;

void p1_framer_init(p1_framer_t *f);

// Feed one byte. Returns true when a complete telegram ('/' ... '!XXXX') is in f->buf/f->len.
// with_crc: DSMR 4/5 (4 hex CRC chars after '!'); false for DSMR 2/3 (telegram ends at "!\r\n").
// The caller must use/copy the telegram before feeding the next byte.
bool p1_framer_feed(p1_framer_t *f, char c, bool with_crc);
