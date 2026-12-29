// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// Identical copy in p1-transmitter/main and inverter-controller/main: change both together.
#include "p1_radio.h"

#include <math.h>
#include <string.h>

// ---- little-endian helpers
static void put16(uint8_t *p, uint16_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static void put32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24);
}
static uint16_t get16(const uint8_t *p) { return (uint16_t)(p[0] | (p[1] << 8)); }
static uint32_t get32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

// ---- value <-> fixed point, with sentinel for NAN and clamping to the representable range
static int32_t enc_i32(float v)
{
    if (isnan(v)) return INT32_MIN;
    double r = round((double)v);
    if (r > 2147483647.0) r = 2147483647.0;
    if (r < -2147483647.0) r = -2147483647.0;
    return (int32_t)r;
}
static float dec_i32(int32_t v) { return v == INT32_MIN ? NAN : (float)v; }

static int16_t enc_i16(float v)
{
    if (isnan(v)) return INT16_MIN;
    float r = roundf(v);
    if (r > 32767.0f) r = 32767.0f;
    if (r < -32767.0f) r = -32767.0f;
    return (int16_t)r;
}
static float dec_i16(int16_t v) { return v == INT16_MIN ? NAN : (float)v; }

static uint16_t enc_u16(float v, float scale)
{
    if (isnan(v)) return 0xFFFF;
    float r = roundf(v * scale);
    if (r < 0.0f) r = 0.0f;
    if (r > 65534.0f) r = 65534.0f;
    return (uint16_t)r;
}
static float dec_u16(uint16_t v, float scale) { return v == 0xFFFF ? NAN : (float)v / scale; }

static uint32_t enc_wh(float kwh)
{
    if (isnan(kwh) || kwh < 0.0f) return 0xFFFFFFFFu;
    double wh = round((double)kwh * 1000.0);
    if (wh > 4294967294.0) wh = 4294967294.0;
    return (uint32_t)wh;
}
static float dec_wh(uint32_t v) { return v == 0xFFFFFFFFu ? NAN : (float)((double)v / 1000.0); }

void p1_radio_encode(const dsmr_values_t *d, uint16_t seq, uint8_t *o)
{
    memset(o, 0, P1_RADIO_PAYLOAD_LEN);
    o[0] = P1_RADIO_MAGIC;
    o[1] = P1_RADIO_VERSION;
    put16(o + 2, seq);
    put32(o + 4, (uint32_t)enc_i32(d->p_import_w));
    put32(o + 8, (uint32_t)enc_i32(d->p_export_w));
    for (int k = 0; k < 3; k++) {
        put16(o + 12 + 2 * k, (uint16_t)enc_i16(d->p_import_l_w[k]));
        put16(o + 18 + 2 * k, (uint16_t)enc_i16(d->p_export_l_w[k]));
        put16(o + 24 + 2 * k, enc_u16(d->u_l_v[k], 10.0f));
        put16(o + 30 + 2 * k, enc_u16(d->i_l_a[k], 100.0f));
    }
    put32(o + 36, enc_wh(d->e_import_kwh));
    put32(o + 40, enc_wh(d->e_export_kwh));
}

bool p1_radio_decode(const uint8_t *in, size_t len, dsmr_values_t *d, uint16_t *seq)
{
    if (len != P1_RADIO_PAYLOAD_LEN || in[0] != P1_RADIO_MAGIC || in[1] != P1_RADIO_VERSION) return false;
    memset(d, 0, sizeof(*d));
    *seq = get16(in + 2);
    d->p_import_w = dec_i32((int32_t)get32(in + 4));
    d->p_export_w = dec_i32((int32_t)get32(in + 8));
    for (int k = 0; k < 3; k++) {
        d->p_import_l_w[k] = dec_i16((int16_t)get16(in + 12 + 2 * k));
        d->p_export_l_w[k] = dec_i16((int16_t)get16(in + 18 + 2 * k));
        d->u_l_v[k] = dec_u16(get16(in + 24 + 2 * k), 10.0f);
        d->i_l_a[k] = dec_u16(get16(in + 30 + 2 * k), 100.0f);
    }
    d->e_import_kwh = dec_wh(get32(in + 36));
    d->e_export_kwh = dec_wh(get32(in + 40));
    d->crc_present = true;
    d->crc_ok = true;
    return true;
}
