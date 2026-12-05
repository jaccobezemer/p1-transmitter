// Fake DSMR 5 telegrams for testing the chain without a smart meter - portable C.
#pragma once

#include <stddef.h>
#include <stdint.h>

typedef struct {
    double e_import_kwh;     // running energy counters (start values set by fake_p1_init)
    double e_export_kwh;
} fake_p1_t;

void fake_p1_init(fake_p1_t *f);

// Build one complete telegram ('/' ... '!XXXX\r\n', valid CRC-16) for second t_s since start.
// Net power follows a 2-minute cycle between about -2100 W (export) and +900 W (import), so
// colours, sign handling and inverter throttling can all be seen. Returns the length (0 if
// cap is too small; 1024 bytes is plenty).
size_t fake_p1_make(fake_p1_t *f, uint32_t t_s, char *out, size_t cap);
