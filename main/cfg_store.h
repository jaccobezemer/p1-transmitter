// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// Settings as a table: each field has a default (from menuconfig), a range and a label. The table
// is loaded from NVS at boot, shown and edited on the web page (JSON) and saved back to NVS.
// Identical in p1-transmitter and inverter-controller; the tables themselves are in settings.c.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "cJSON.h"
#include "esp_err.h"

typedef enum {
    CFG_BOOL,    // int32_t 0/1, checkbox
    CFG_INT,     // int32_t in [min, max]
    CFG_SEL,     // int32_t index into opts
    CFG_STR,     // char[max + 1]
} cfg_type_t;

#define CFG_F_HOSTNAME 0x01   // CFG_STR: only a-z, A-Z, 0-9 and '-', not empty
#define CFG_F_NONEMPTY 0x02   // CFG_STR: not empty
#define CFG_F_SLIDER   0x04   // CFG_INT: slider on the web page instead of a number field
#define CFG_F_LIVE     0x08   // applied at once, without a restart (webui_cfg_t.live does the work)
#define CFG_F_RADIO    0x10   // CFG_SEL: radio buttons on the web page instead of a drop-down list
#define CFG_F_SUB      0x20   // indented on the web page: belongs to the field above it
#define CFG_F_SECRET   0x40   // CFG_STR: password; never sent to the web page, saving it empty keeps the old one

typedef struct {
    const char *key;           // NVS and JSON key, at most 15 characters
    cfg_type_t type;
    void *ptr;                 // int32_t * or char *
    int32_t def;               // default for BOOL/INT/SEL
    const char *def_s;         // default for STR
    int32_t min, max;          // INT: range; STR: max length
    const char *const *opts;   // SEL: labels, NULL-terminated (the value is the index)
    unsigned flags;            // CFG_F_*
    const char *group;         // heading on the web page
    const char *label;
    const char *help;          // may be NULL
    const char *show;          // web page shows the field only when e.g. "link=1&sa=1" (NULL = always)
} cfg_field_t;

typedef struct {
    const char *ns;            // NVS namespace
    const cfg_field_t *f;
    size_t n;
} cfg_table_t;

// Defaults first, then every value stored in NVS. nvs_flash_init() must be done.
void cfg_load(const cfg_table_t *t);

// JSON array with every field (key, type, label, value, range/options, help, show condition).
cJSON *cfg_to_json(const cfg_table_t *t);

// Check every value in obj (unknown keys are ignored), then store them all in NVS. On an error
// nothing is stored and msg says why. The running values are not changed: restart to apply.
bool cfg_save_json(const cfg_table_t *t, const cJSON *obj, char *msg, size_t msg_len);

// Field with this key, or NULL.
const cfg_field_t *cfg_find(const cfg_table_t *t, const char *key);

// CFG_F_LIVE field: check v, set the running value and, with store, also save it in NVS.
// On an error nothing changes and msg says why.
bool cfg_set_live(const cfg_table_t *t, const char *key, int32_t v, bool store, char *msg, size_t msg_len);

// For the firmware itself (not the web page): set and store an int/bool/select field, whatever its
// flags (e.g. switching "standalone" off after the user picked a WiFi network). Logs on failure.
bool cfg_set_int(const cfg_table_t *t, const char *key, int32_t v);

// Forget all stored values: the menuconfig defaults apply after a restart.
esp_err_t cfg_reset(const cfg_table_t *t);
