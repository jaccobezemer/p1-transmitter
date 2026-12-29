// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// Web page on port 80: status, settings (cfg_store table), WiFi network, restart and firmware
// update over WiFi (OTA). Identical in p1-transmitter and inverter-controller; the project supplies the title,
// the settings table and a callback that fills the status groups.
//
// OTA: the image goes into the other app partition (ota_0/ota_1). The new firmware starts "on
// probation": after WEBUI_OTA_CONFIRM_S of running it is marked valid. A crash or reset before
// that makes the bootloader return to the previous firmware (CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE).
#pragma once

#include <stdbool.h>
#include <stddef.h>

#include "cJSON.h"
#include "cfg_store.h"
#include "esp_err.h"

#define WEBUI_OTA_CONFIRM_S 60

typedef struct {
    const char *title;                 // page heading, e.g. "Inverter Controller"
    const cfg_table_t *cfg;            // settings on the page
    void (*status)(cJSON *groups);     // fills the status (webui_group / webui_item / webui_button)
    // Optional: runs a status-page button (webui_button). Writes a short reply into msg;
    // returns false when the action failed or is not possible now.
    bool (*action)(const char *name, char *msg, size_t len);
    // Optional: NULL-terminated list of other project names whose firmware may be uploaded too
    // (besides this project's own name). For renaming a project without a USB flash.
    const char *const *ota_projects;
    // Optional: applies a CFG_F_LIVE setting at once (the running value is already set).
    // Without it, live fields are refused and need a restart like the others.
    void (*live)(const cfg_field_t *f);
} webui_cfg_t;

// Call early in app_main, after nvs_flash_init(): starts the probation timer for a new image.
void webui_ota_boot_check(void);

// Start the web server (port 80). Not in setup mode: the setup portal uses port 80 then.
esp_err_t webui_start(const webui_cfg_t *c);

// Status page building blocks, for the status callback.
cJSON *webui_group(cJSON *groups, const char *name);
void webui_item(cJSON *group, const char *label, const char *fmt, ...) __attribute__((format(printf, 3, 4)));
// A button under the group; a click calls webui_cfg_t.action(action) and refreshes the status.
void webui_button(cJSON *group, const char *label, const char *action);

// Restart after ms (the HTTP response goes out first); keeps an active maintenance AP on.
void webui_restart_later(int ms);
