// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#include "p1_framer.h"

void p1_framer_init(p1_framer_t *f)
{
    f->len = 0;
    f->in_telegram = false;
    f->after_bang = -1;
    f->overflows = 0;
}

bool p1_framer_feed(p1_framer_t *f, char c, bool with_crc)
{
    if (c == '/') {                       // start of a new telegram (also resyncs after garbage)
        f->len = 0;
        f->in_telegram = true;
        f->after_bang = -1;
    }
    if (!f->in_telegram) return false;
    if (f->len >= sizeof(f->buf)) {       // too long: drop and wait for the next '/'
        f->overflows++;
        f->in_telegram = false;
        f->len = 0;
        return false;
    }
    f->buf[f->len++] = c;
    if (f->after_bang < 0) {
        if (c == '!') {
            f->after_bang = 0;
            if (!with_crc) {
                f->in_telegram = false;
                return true;
            }
        }
        return false;
    }
    f->after_bang++;
    if (f->after_bang == 4) {             // "!XXXX" complete (CR/LF not needed)
        f->in_telegram = false;
        return true;
    }
    return false;
}
