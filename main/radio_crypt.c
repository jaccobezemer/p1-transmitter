// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#include "radio_crypt.h"

#include <string.h>

#include "mbedtls/ccm.h"

#if __has_include("radio_key.h")
#include "radio_key.h"
#else
#error "radio_key.h ontbreekt: draai 'python tools/make_radio_key.py' in de map p1-transmitter"
#endif

// Uses the ESP32 hardware AES engine through mbedTLS (CONFIG_MBEDTLS_HARDWARE_AES).
// One context; each project calls seal or open from a single task only.
static mbedtls_ccm_context s_ccm;
static bool s_ready = false;

static void put_u32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16);
    p[3] = (uint8_t)(v >> 24);
}

static uint32_t get_u32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static void make_nonce(const uint8_t *hdr, uint8_t nonce[13])
{
    memcpy(nonce, hdr + 1, 8);                  // boot | counter
    memcpy(nonce + 8, "P1RD\x01", 5);
}

bool radio_crypt_init(void)
{
    static const uint8_t key[16] = RADIO_AES_KEY;
    if (s_ready) return true;
    mbedtls_ccm_init(&s_ccm);
    if (mbedtls_ccm_setkey(&s_ccm, MBEDTLS_CIPHER_ID_AES, key, 128) != 0) return false;
    s_ready = true;
    return true;
}

bool radio_crypt_seal(const uint8_t *plain, uint32_t boot, uint32_t ctr, uint8_t *frame)
{
    if (!s_ready) return false;
    frame[0] = RADIO_CRYPT_TYPE;
    put_u32(frame + 1, boot);
    put_u32(frame + 5, ctr);
    uint8_t nonce[13];
    make_nonce(frame, nonce);
    return mbedtls_ccm_encrypt_and_tag(&s_ccm, RADIO_CRYPT_BODY_LEN, nonce, sizeof(nonce),
                                       frame, RADIO_CRYPT_HDR_LEN,                     // AAD = header
                                       plain + 4, frame + RADIO_CRYPT_HDR_LEN,
                                       frame + RADIO_CRYPT_HDR_LEN + RADIO_CRYPT_BODY_LEN,
                                       RADIO_CRYPT_TAG_LEN) == 0;
}

bool radio_crypt_open(const uint8_t *frame, size_t len, uint8_t *plain, uint32_t *boot, uint32_t *ctr)
{
    if (!s_ready || len != RADIO_CRYPT_FRAME_LEN || frame[0] != RADIO_CRYPT_TYPE) return false;
    uint8_t nonce[13];
    make_nonce(frame, nonce);
    if (mbedtls_ccm_auth_decrypt(&s_ccm, RADIO_CRYPT_BODY_LEN, nonce, sizeof(nonce),
                                 frame, RADIO_CRYPT_HDR_LEN,
                                 frame + RADIO_CRYPT_HDR_LEN, plain + 4,
                                 frame + RADIO_CRYPT_HDR_LEN + RADIO_CRYPT_BODY_LEN,
                                 RADIO_CRYPT_TAG_LEN) != 0) {
        return false;
    }
    *boot = get_u32(frame + 1);
    *ctr = get_u32(frame + 5);
    plain[0] = P1_RADIO_MAGIC;
    plain[1] = P1_RADIO_VERSION;
    plain[2] = (uint8_t)*ctr;
    plain[3] = (uint8_t)(*ctr >> 8);
    return true;
}
