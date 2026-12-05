#include "fake_p1.h"

#include <math.h>
#include <stdarg.h>
#include <stdio.h>

#include "dsmr.h"

#define PI_D 3.14159265358979323846

void fake_p1_init(fake_p1_t *f)
{
    f->e_import_kwh = 12345.678;
    f->e_export_kwh = 2345.678;
}

static size_t add(char *out, size_t cap, size_t n, const char *fmt, ...)
{
    if (n >= cap) return cap;
    va_list ap;
    va_start(ap, fmt);
    int r = vsnprintf(out + n, cap - n, fmt, ap);
    va_end(ap);
    if (r < 0) return cap;
    return n + (size_t)r;
}

size_t fake_p1_make(fake_p1_t *f, uint32_t t_s, char *out, size_t cap)
{
    // Net power at the grid connection (+ = import, - = export): 2-minute cycle.
    double net = -600.0 + 1500.0 * sin(2.0 * PI_D * (double)t_s / 120.0);
    // Per phase: L2/L3 carry household load, L1 gets the rest (where the inverter would be).
    double p[3];
    p[1] = 150.0 + 50.0 * sin(2.0 * PI_D * (double)t_s / 37.0);
    p[2] = 100.0;
    p[0] = net - p[1] - p[2];
    double u[3] = {
        230.0 - p[0] / 1000.0 * 1.5 + 0.8 * sin((double)t_s / 7.0),   // voltage rises with export
        229.5 + 0.6 * sin((double)t_s / 11.0),
        231.0 + 0.5 * sin((double)t_s / 13.0),
    };

    // energy: 1 s per telegram
    if (net > 0) f->e_import_kwh += net / 3600000.0;
    else f->e_export_kwh += -net / 3600000.0;

    double imp = net > 0 ? net / 1000.0 : 0.0, exp_ = net < 0 ? -net / 1000.0 : 0.0;
    size_t n = 0;
    n = add(out, cap, n, "/TEST5\\2FAKE-P1-ZENDER\r\n\r\n");
    n = add(out, cap, n, "1-3:0.2.8(50)\r\n");
    n = add(out, cap, n, "0-0:96.1.1(4B384547303034303436333935353037)\r\n");
    // split the counters over two tariffs, as a real meter does
    n = add(out, cap, n, "1-0:1.8.1(%010.3f*kWh)\r\n", f->e_import_kwh * 0.4);
    n = add(out, cap, n, "1-0:1.8.2(%010.3f*kWh)\r\n", f->e_import_kwh * 0.6);
    n = add(out, cap, n, "1-0:2.8.1(%010.3f*kWh)\r\n", f->e_export_kwh * 0.3);
    n = add(out, cap, n, "1-0:2.8.2(%010.3f*kWh)\r\n", f->e_export_kwh * 0.7);
    n = add(out, cap, n, "0-0:96.14.0(0002)\r\n");
    n = add(out, cap, n, "1-0:1.7.0(%06.3f*kW)\r\n", imp);
    n = add(out, cap, n, "1-0:2.7.0(%06.3f*kW)\r\n", exp_);
    static const char *const u_obis[3] = {"32", "52", "72"};
    static const char *const i_obis[3] = {"31", "51", "71"};
    static const char *const pi_obis[3] = {"21", "41", "61"};
    static const char *const pe_obis[3] = {"22", "42", "62"};
    for (int k = 0; k < 3; k++) n = add(out, cap, n, "1-0:%s.7.0(%05.1f*V)\r\n", u_obis[k], u[k]);
    for (int k = 0; k < 3; k++) {
        int amps = (int)lround(fabs(p[k]) / u[k]);
        n = add(out, cap, n, "1-0:%s.7.0(%03d*A)\r\n", i_obis[k], amps);
    }
    for (int k = 0; k < 3; k++) n = add(out, cap, n, "1-0:%s.7.0(%06.3f*kW)\r\n", pi_obis[k], p[k] > 0 ? p[k] / 1000.0 : 0.0);
    for (int k = 0; k < 3; k++) n = add(out, cap, n, "1-0:%s.7.0(%06.3f*kW)\r\n", pe_obis[k], p[k] < 0 ? -p[k] / 1000.0 : 0.0);
    n = add(out, cap, n, "!");
    if (n + 6 >= cap) return 0;
    // CRC-16/ARC over '/' up to and including '!'
    uint16_t crc = dsmr_crc16((const uint8_t *)out, n);
    n = add(out, cap, n, "%04X\r\n", crc);
    return n < cap ? n : 0;
}
