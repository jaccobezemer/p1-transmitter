// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#include "cfg_store.h"

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "esp_log.h"
#include "nvs.h"

static const char *TAG = "cfg";

static int n_opts(const cfg_field_t *f)
{
    int n = 0;
    while (f->opts && f->opts[n]) n++;
    return n;
}

static void set_default(const cfg_field_t *f)
{
    if (f->type == CFG_STR) strlcpy((char *)f->ptr, f->def_s ? f->def_s : "", (size_t)f->max + 1);
    else *(int32_t *)f->ptr = f->def;
}

static bool int_ok(const cfg_field_t *f, int32_t v)
{
    switch (f->type) {
    case CFG_BOOL: return v == 0 || v == 1;
    case CFG_SEL: return v >= 0 && v < n_opts(f);
    case CFG_INT: return v >= f->min && v <= f->max;
    default: return false;
    }
}

static bool str_ok(const cfg_field_t *f, const char *s)
{
    if (strlen(s) > (size_t)f->max) return false;
    if ((f->flags & (CFG_F_HOSTNAME | CFG_F_NONEMPTY)) && s[0] == '\0') return false;
    if (f->flags & CFG_F_HOSTNAME) {
        for (const char *p = s; *p; p++) {
            if (!isalnum((unsigned char)*p) && *p != '-') return false;
        }
    }
    return true;
}

void cfg_load(const cfg_table_t *t)
{
    nvs_handle_t h;
    bool open = nvs_open(t->ns, NVS_READONLY, &h) == ESP_OK;
    int stored = 0;
    for (size_t i = 0; i < t->n; i++) {
        const cfg_field_t *f = &t->f[i];
        set_default(f);
        if (!open) continue;
        if (f->type == CFG_STR) {
            char buf[160];
            size_t len = sizeof(buf);
            if (nvs_get_str(h, f->key, buf, &len) == ESP_OK) {
                if (str_ok(f, buf)) {
                    strlcpy((char *)f->ptr, buf, (size_t)f->max + 1);
                    stored++;
                } else {
                    ESP_LOGW(TAG, "%s: opgeslagen tekst ongeldig, standaard gebruikt", f->key);
                }
            }
        } else {
            int32_t v;
            if (nvs_get_i32(h, f->key, &v) == ESP_OK) {
                if (int_ok(f, v)) {
                    *(int32_t *)f->ptr = v;
                    stored++;
                } else {
                    ESP_LOGW(TAG, "%s: opgeslagen waarde %ld ongeldig, standaard gebruikt", f->key, (long)v);
                }
            }
        }
    }
    if (open) nvs_close(h);
    ESP_LOGI(TAG, "Instellingen: %d van %u uit NVS (webpagina), de rest standaard (menuconfig)", stored,
             (unsigned)t->n);
}

cJSON *cfg_to_json(const cfg_table_t *t)
{
    static const char *const TYPES[] = {"bool", "int", "sel", "str"};
    cJSON *arr = cJSON_CreateArray();
    for (size_t i = 0; i < t->n; i++) {
        const cfg_field_t *f = &t->f[i];
        cJSON *o = cJSON_CreateObject();
        cJSON_AddStringToObject(o, "k", f->key);
        cJSON_AddStringToObject(o, "t", TYPES[f->type]);
        cJSON_AddStringToObject(o, "g", f->group ? f->group : "");
        cJSON_AddStringToObject(o, "l", f->label ? f->label : f->key);
        if (f->help) cJSON_AddStringToObject(o, "h", f->help);
        if (f->show) cJSON_AddStringToObject(o, "s", f->show);
        if (f->type == CFG_INT && (f->flags & CFG_F_SLIDER)) cJSON_AddNumberToObject(o, "sl", 1);
        if (f->flags & CFG_F_LIVE) cJSON_AddNumberToObject(o, "lv", 1);
        if (f->type == CFG_SEL && (f->flags & CFG_F_RADIO)) cJSON_AddNumberToObject(o, "rb", 1);
        if (f->flags & CFG_F_SUB) cJSON_AddNumberToObject(o, "sub", 1);
        if (f->type == CFG_STR) {
            if (f->flags & CFG_F_SECRET) {
                cJSON_AddStringToObject(o, "v", "");
                cJSON_AddNumberToObject(o, "pw", ((const char *)f->ptr)[0] ? 2 : 1);   // 2 = one is stored
            } else {
                cJSON_AddStringToObject(o, "v", (const char *)f->ptr);
            }
            cJSON_AddNumberToObject(o, "max", f->max);
        } else {
            cJSON_AddNumberToObject(o, "v", *(const int32_t *)f->ptr);
            if (f->type == CFG_INT) {
                cJSON_AddNumberToObject(o, "min", f->min);
                cJSON_AddNumberToObject(o, "max", f->max);
            } else if (f->type == CFG_SEL) {
                cJSON *opts = cJSON_AddArrayToObject(o, "o");
                for (int k = 0; f->opts[k]; k++) cJSON_AddItemToArray(opts, cJSON_CreateString(f->opts[k]));
            }
        }
        cJSON_AddItemToArray(arr, o);
    }
    return arr;
}

// Value of j as an integer field; false when it is not a (whole) number or boolean.
static bool json_int(const cJSON *j, int32_t *out)
{
    if (cJSON_IsBool(j)) {
        *out = cJSON_IsTrue(j) ? 1 : 0;
        return true;
    }
    if (!cJSON_IsNumber(j) || isnan(j->valuedouble)) return false;
    double d = j->valuedouble;
    if (d < -2147483648.0 || d > 2147483647.0 || d != floor(d)) return false;
    *out = (int32_t)d;
    return true;
}

bool cfg_save_json(const cfg_table_t *t, const cJSON *obj, char *msg, size_t msg_len)
{
    if (!cJSON_IsObject(obj)) {
        snprintf(msg, msg_len, "Ongeldige gegevens");
        return false;
    }
    // pass 1: check everything, so a mistake stores nothing
    int n = 0;
    for (size_t i = 0; i < t->n; i++) {
        const cfg_field_t *f = &t->f[i];
        const cJSON *j = cJSON_GetObjectItemCaseSensitive(obj, f->key);
        if (!j) continue;
        n++;
        if (f->type == CFG_STR) {
            if (!cJSON_IsString(j) || !str_ok(f, j->valuestring)) {
                snprintf(msg, msg_len, "%s: %s", f->label,
                         (f->flags & CFG_F_HOSTNAME) ? "alleen letters, cijfers en '-', niet leeg"
                         : (f->flags & CFG_F_NONEMPTY) ? "mag niet leeg zijn (of is te lang)"
                                                       : "te lang");
                return false;
            }
        } else {
            int32_t v;
            if (!json_int(j, &v) || !int_ok(f, v)) {
                if (f->type == CFG_INT)
                    snprintf(msg, msg_len, "%s: moet tussen %ld en %ld liggen", f->label, (long)f->min, (long)f->max);
                else
                    snprintf(msg, msg_len, "%s: ongeldige keuze", f->label);
                return false;
            }
        }
    }
    if (n == 0) {
        snprintf(msg, msg_len, "Niets om op te slaan");
        return false;
    }
    // pass 2: store
    nvs_handle_t h = 0;
    esp_err_t err = nvs_open(t->ns, NVS_READWRITE, &h);
    for (size_t i = 0; err == ESP_OK && i < t->n; i++) {
        const cfg_field_t *f = &t->f[i];
        const cJSON *j = cJSON_GetObjectItemCaseSensitive(obj, f->key);
        if (!j) continue;
        if (f->type == CFG_STR) {
            if ((f->flags & CFG_F_SECRET) && j->valuestring[0] == '\0') continue;   // left empty: keep
            err = nvs_set_str(h, f->key, j->valuestring);
        } else {
            int32_t v = 0;
            json_int(j, &v);
            err = nvs_set_i32(h, f->key, v);
        }
    }
    if (err == ESP_OK) err = nvs_commit(h);
    if (h != 0) nvs_close(h);
    if (err != ESP_OK) {
        snprintf(msg, msg_len, "Opslaan in NVS mislukt: %s", esp_err_to_name(err));
        return false;
    }
    ESP_LOGI(TAG, "%d instellingen opgeslagen", n);
    snprintf(msg, msg_len, "Opgeslagen");
    return true;
}

const cfg_field_t *cfg_find(const cfg_table_t *t, const char *key)
{
    for (size_t i = 0; key && i < t->n; i++) {
        if (!strcmp(t->f[i].key, key)) return &t->f[i];
    }
    return NULL;
}

static bool set_int(const cfg_table_t *t, const cfg_field_t *f, int32_t v, bool store, char *msg, size_t msg_len)
{
    if (!int_ok(f, v)) {
        snprintf(msg, msg_len, "%s: moet tussen %ld en %ld liggen", f->label, (long)f->min, (long)f->max);
        return false;
    }
    if (store) {
        nvs_handle_t h = 0;
        esp_err_t err = nvs_open(t->ns, NVS_READWRITE, &h);
        if (err == ESP_OK) err = nvs_set_i32(h, f->key, v);
        if (err == ESP_OK) err = nvs_commit(h);
        if (h != 0) nvs_close(h);
        if (err != ESP_OK) {
            snprintf(msg, msg_len, "Opslaan in NVS mislukt: %s", esp_err_to_name(err));
            return false;
        }
    }
    *(int32_t *)f->ptr = v;
    snprintf(msg, msg_len, store ? "Opgeslagen" : "Toegepast");
    return true;
}

bool cfg_set_live(const cfg_table_t *t, const char *key, int32_t v, bool store, char *msg, size_t msg_len)
{
    const cfg_field_t *f = cfg_find(t, key);
    if (!f || !(f->flags & CFG_F_LIVE) || f->type == CFG_STR) {
        snprintf(msg, msg_len, "%s: niet direct in te stellen", key ? key : "?");
        return false;
    }
    return set_int(t, f, v, store, msg, msg_len);
}

bool cfg_set_int(const cfg_table_t *t, const char *key, int32_t v)
{
    const cfg_field_t *f = cfg_find(t, key);
    char msg[96];
    if (!f || f->type == CFG_STR) return false;
    bool ok = set_int(t, f, v, true, msg, sizeof(msg));
    if (!ok) ESP_LOGE(TAG, "%s: %s", key, msg);
    return ok;
}

esp_err_t cfg_reset(const cfg_table_t *t)
{
    nvs_handle_t h;
    esp_err_t err = nvs_open(t->ns, NVS_READWRITE, &h);
    if (err != ESP_OK) return err;
    err = nvs_erase_all(h);
    if (err == ESP_OK) err = nvs_commit(h);
    nvs_close(h);
    ESP_LOGW(TAG, "Instellingen gewist: standaardwaarden (menuconfig) na herstart");
    return err;
}
