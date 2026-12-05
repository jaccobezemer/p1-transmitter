// PC test for the fake telegram generator (fake_p1.c): the output must be a valid DSMR 5
// telegram that the framer and the parser accept.
// gcc -Imain test/test_fake.c main/fake_p1.c main/p1_framer.c main/dsmr.c -lm && ./a.out
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "dsmr.h"
#include "fake_p1.h"
#include "p1_framer.h"

static int fails = 0;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

int main(void)
{
    fake_p1_t fk;
    fake_p1_init(&fk);
    static char tg[1024];
    static p1_framer_t fr;
    p1_framer_init(&fr);
    float min_net = 1e9f, max_net = -1e9f;
    int framed = 0;

    for (uint32_t t = 0; t < 240; t++) {
        size_t n = fake_p1_make(&fk, t, tg, sizeof(tg));
        CHECK(n > 0);
        dsmr_values_t d;
        CHECK(dsmr_parse(tg, n, true, &d) == DSMR_OK);
        CHECK(d.crc_present && d.crc_ok);
        float net = dsmr_net_power_w(&d);
        CHECK(!isnan(net));
        if (net < min_net) min_net = net;
        if (net > max_net) max_net = net;
        // phases add up to the total (within the 1 W resolution of the telegram)
        float sum = 0;
        for (int k = 0; k < 3; k++) sum += dsmr_net_power_phase_w(&d, k);
        CHECK(fabsf(sum - net) <= 3.0f);
        CHECK(d.u_l_v[0] > 220.0f && d.u_l_v[0] < 240.0f);
        CHECK(!isnan(d.e_import_kwh) && !isnan(d.e_export_kwh));
        // the framer finds exactly this telegram in the byte stream
        for (size_t i = 0; i < n; i++) {
            if (p1_framer_feed(&fr, tg[i], true)) {
                framed++;
                CHECK(dsmr_parse(fr.buf, fr.len, true, &d) == DSMR_OK);
            }
        }
        if (t == 0) printf("%.*s", (int)n, tg);
    }
    CHECK(framed == 240);
    CHECK(min_net < -2000.0f && max_net > 800.0f);     // both export and import occur
    printf("net range %.0f .. %.0f W\n", min_net, max_net);

    // a corrupted byte must give a CRC error
    size_t n = fake_p1_make(&fk, 0, tg, sizeof(tg));
    char *p = strstr(tg, "1-0:2.7.0(");
    CHECK(p != NULL);
    if (p) p[11] = (p[11] == '1') ? '2' : '1';
    dsmr_values_t d;
    CHECK(dsmr_parse(tg, n, true, &d) == DSMR_ERR_CRC);

    printf(fails ? "%d test(s) FAILED\n" : "all fake-P1 tests passed\n", fails);
    return fails ? 1 : 0;
}
