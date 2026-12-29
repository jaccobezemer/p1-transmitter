// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#include "dsmr.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

uint16_t dsmr_crc16(const uint8_t *data, size_t len)
{
    uint16_t crc = 0;
    for (size_t i = 0; i < len; i++) {
        crc ^= data[i];
        for (int b = 0; b < 8; b++) {
            crc = (crc & 1) ? (uint16_t)((crc >> 1) ^ 0xA001) : (uint16_t)(crc >> 1);
        }
    }
    return crc;
}

static const char *memfind(const char *hay, size_t hlen, char c)
{
    return (const char *)memchr(hay, c, hlen);
}

static int hexval(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    return -1;
}

// Parse the first "(value*unit)" or "(value)" group after the OBIS code.
static bool parse_value(const char *p, const char *end, float *out)
{
    const char *lp = memfind(p, (size_t)(end - p), '(');
    if (!lp) return false;
    lp++;
    char tmp[32];
    size_t n = 0;
    while (lp < end && *lp != '*' && *lp != ')' && n < sizeof(tmp) - 1) {
        tmp[n++] = *lp++;
    }
    if (lp >= end || n == 0) return false;
    tmp[n] = 0;
    char *ep = NULL;
    double d = strtod(tmp, &ep);
    if (ep == tmp) return false;
    // unit
    double scale = 1.0;
    if (*lp == '*') {
        const char *u = lp + 1;
        if (end - u >= 2 && u[0] == 'k' && u[1] == 'W' && !(end - u >= 3 && u[2] == 'h')) {
            scale = 1000.0;   // kW -> W (kWh stays kWh)
        }
    }
    *out = (float)(d * scale);
    return true;
}

static void add_or_set(float *dst, float v)
{
    *dst = isnan(*dst) ? v : *dst + v;
}

dsmr_result_t dsmr_parse(const char *buf, size_t len, bool require_crc, dsmr_values_t *out)
{
    dsmr_values_t v;
    v.p_import_w = v.p_export_w = NAN;
    for (int i = 0; i < 3; i++) {
        v.p_import_l_w[i] = v.p_export_l_w[i] = v.u_l_v[i] = v.i_l_a[i] = NAN;
    }
    v.e_import_kwh = v.e_export_kwh = NAN;
    v.crc_present = false;
    v.crc_ok = false;

    const char *start = memfind(buf, len, '/');
    if (!start) return DSMR_ERR_NO_START;
    size_t rem = len - (size_t)(start - buf);
    const char *bang = memfind(start, rem, '!');
    if (!bang) return DSMR_ERR_NO_END;

    // CRC: 4 hex digits after '!'
    const char *end = buf + len;
    if (end - bang >= 5) {
        int h[4];
        bool ok = true;
        for (int i = 0; i < 4; i++) {
            h[i] = hexval(bang[1 + i]);
            if (h[i] < 0) ok = false;
        }
        if (ok) {
            v.crc_present = true;
            uint16_t want = (uint16_t)((h[0] << 12) | (h[1] << 8) | (h[2] << 4) | h[3]);
            uint16_t got = dsmr_crc16((const uint8_t *)start, (size_t)(bang - start + 1));
            v.crc_ok = (want == got);
            if (!v.crc_ok) {
                *out = v;
                return DSMR_ERR_CRC;
            }
        }
    }
    if (require_crc && !v.crc_present) {
        *out = v;
        return DSMR_ERR_CRC;
    }

    float e_imp_tariff = NAN, e_exp_tariff = NAN, e_imp_total = NAN, e_exp_total = NAN;

    // Walk lines between start and '!'
    const char *p = start;
    while (p < bang) {
        const char *nl = memfind(p, (size_t)(bang - p), '\n');
        const char *le = nl ? nl : bang;
        // OBIS lines look like "1-0:1.7.0(...)"
        if (le - p > 6 && p[0] == '1' && p[1] == '-' && p[2] == '0' && p[3] == ':') {
            const char *obis = p + 4;
            const char *paren = memfind(obis, (size_t)(le - obis), '(');
            if (paren) {
                char code[16];
                size_t cl = (size_t)(paren - obis);
                if (cl < sizeof(code)) {
                    memcpy(code, obis, cl);
                    code[cl] = 0;
                    float val;
                    if (parse_value(paren, le, &val)) {
                        if (!strcmp(code, "1.7.0")) v.p_import_w = val;
                        else if (!strcmp(code, "2.7.0")) v.p_export_w = val;
                        else if (!strcmp(code, "21.7.0")) v.p_import_l_w[0] = val;
                        else if (!strcmp(code, "41.7.0")) v.p_import_l_w[1] = val;
                        else if (!strcmp(code, "61.7.0")) v.p_import_l_w[2] = val;
                        else if (!strcmp(code, "22.7.0")) v.p_export_l_w[0] = val;
                        else if (!strcmp(code, "42.7.0")) v.p_export_l_w[1] = val;
                        else if (!strcmp(code, "62.7.0")) v.p_export_l_w[2] = val;
                        else if (!strcmp(code, "32.7.0")) v.u_l_v[0] = val;
                        else if (!strcmp(code, "52.7.0")) v.u_l_v[1] = val;
                        else if (!strcmp(code, "72.7.0")) v.u_l_v[2] = val;
                        else if (!strcmp(code, "31.7.0")) v.i_l_a[0] = val;
                        else if (!strcmp(code, "51.7.0")) v.i_l_a[1] = val;
                        else if (!strcmp(code, "71.7.0")) v.i_l_a[2] = val;
                        else if (!strcmp(code, "1.8.1") || !strcmp(code, "1.8.2")) add_or_set(&e_imp_tariff, val);
                        else if (!strcmp(code, "2.8.1") || !strcmp(code, "2.8.2")) add_or_set(&e_exp_tariff, val);
                        else if (!strcmp(code, "1.8.0")) e_imp_total = val;
                        else if (!strcmp(code, "2.8.0")) e_exp_total = val;
                    }
                }
            }
        }
        p = le + 1;
    }
    v.e_import_kwh = !isnan(e_imp_tariff) ? e_imp_tariff : e_imp_total;
    v.e_export_kwh = !isnan(e_exp_tariff) ? e_exp_tariff : e_exp_total;

    *out = v;
    if (isnan(v.p_import_w) && isnan(v.p_export_w)) return DSMR_ERR_NO_POWER;
    return DSMR_OK;
}

float dsmr_net_power_w(const dsmr_values_t *v)
{
    if (isnan(v->p_import_w) && isnan(v->p_export_w)) return NAN;
    float imp = isnan(v->p_import_w) ? 0.0f : v->p_import_w;
    float exp_ = isnan(v->p_export_w) ? 0.0f : v->p_export_w;
    return imp - exp_;
}

float dsmr_net_power_phase_w(const dsmr_values_t *v, int phase)
{
    if (phase < 0 || phase > 2) return NAN;
    float a = v->p_import_l_w[phase], b = v->p_export_l_w[phase];
    if (isnan(a) && isnan(b)) return NAN;
    return (isnan(a) ? 0.0f : a) - (isnan(b) ? 0.0f : b);
}
