/*
 * aap_ble.c - Portable C99 Apple proximity pairing BLE advertisement parser.
 *
 * Adapted from n7airpods (integration/aap_le.c):
 *   Copyright (c) 2026 Danilo Fragoso
 *   MIT License (see NOTICE.md).
 *
 * Wire layout of Apple manufacturer-specific proximity pairing data (29 bytes):
 *   [0..1]  4C 00  Apple company ID (LE16 0x004C)
 *   [2]     07     Proximity Pairing message type
 *   [3]     19     Remaining message length (25 bytes)
 *   [4]     paired (0 = pairing mode layout; non-zero = paired layout)
 *   [5..6]  model_id (BE16, e.g. 0x1420 Pro 2, 0x2420 Pro 2 USB-C, 0x2720 Pro 3)
 *   [7]     status (0x20 primary left, 0x40 this in case, 0x10 one in case, 0x04 both in case)
 *   [8]     pod battery nibbles (x10%, 0xF unknown)
 *   [9]     charging flags (high nibble) | case battery nibble (low nibble)
 *   [10]    lid state (bit 3 == 0 => lid open)
 *   [11]    color
 *   [12]    connection state
 *   [13..28] 16-byte AES-128-ECB block encrypted with ENC_KEY
 */
#include "aap.h"
#include "aes128.h"

#include <string.h>

static int8_t nibble_to_pct(unsigned n)
{
    if (n == 15u) {
        return (int8_t)-1;
    }
    if (n >= 10u) {
        return (int8_t)100;
    }
    return (int8_t)(n * 10u);
}

static int abs_int(int v)
{
    return (v < 0) ? -v : v;
}

static void scrub_buf(uint8_t *buf, size_t n)
{
    volatile uint8_t *p = buf;
    for (size_t i = 0; i < n; i++) {
        p[i] = 0u;
    }
}

bool aap_ble_is_airpods_model(uint16_t model_id)
{
    switch (model_id) {
    case 0x0220u: /* AirPods (1st generation) */
    case 0x0F20u: /* AirPods (2nd generation) */
    case 0x1320u: /* AirPods (3rd generation) */
    case 0x1920u: /* AirPods 4                */
    case 0x1B20u: /* AirPods 4 (ANC)          */
    case 0x0E20u: /* AirPods Pro              */
    case 0x1420u: /* AirPods Pro 2            */
    case 0x2420u: /* AirPods Pro 2 (USB-C)    */
    case 0x2720u: /* AirPods Pro 3            */
    case 0x0A20u: /* AirPods Max              */
    case 0x1F20u: /* AirPods Max (USB-C)      */
        return true;
    default:
        /* Future AirPods models follow the 0xXX20 pattern (excluding 0x0020). */
        return (model_id != 0x0020u) && ((model_id & 0x00FFu) == 0x20u);
    }
}

int aap_ble_parse_adv(const uint8_t *data, size_t len,
                      const uint8_t enc_key[16], aap_ble_adv_t *out)
{
    if (data == NULL || out == NULL) {
        return AAP_ERR_INVALID_ARG;
    }
    memset(out, 0, sizeof(*out));
    out->left_pct  = (int8_t)-1;
    out->right_pct = (int8_t)-1;
    out->case_pct  = (int8_t)-1;

    if (len < 4u) {
        return AAP_ERR_TRUNCATED;
    }

    /* Locate Apple proximity pairing signature: 4C 00 07 19. */
    size_t off = len;
    for (size_t k = 0; k + 3u < len; k++) {
        if (data[k] == 0x4Cu && data[k + 1u] == 0x00u &&
            data[k + 2u] == 0x07u && data[k + 3u] == 0x19u) {
            off = k;
            break;
        }
    }
    if (off == len) {
        return AAP_ERR_BAD_HEADER;
    }
    if (len - off < AAP_BLE_ADV_MIN_LEN) {
        return AAP_ERR_TRUNCATED;
    }

    const uint8_t *p = data + off + 2u; /* p[0] = 0x07, p[1] = 0x19 */
    if (p[2] == 0x00u) {
        return AAP_ERR_UNPAIRED;
    }

    uint16_t model_id = (uint16_t)(((uint16_t)p[3] << 8) | (uint16_t)p[4]);
    if (!aap_ble_is_airpods_model(model_id)) {
        return AAP_ERR_NOT_AIRPODS;
    }

    unsigned status = p[5];
    unsigned pods   = p[6];
    unsigned fl     = p[7];
    unsigned lid    = p[8];

    bool primary_left = (status & 0x20u) != 0u;
    bool this_in_case = (status & 0x40u) != 0u;
    bool flip         = !primary_left;

    unsigned ln    = flip ? ((pods >> 4) & 0x0Fu) : (pods & 0x0Fu);
    unsigned rn    = flip ? (pods & 0x0Fu)        : ((pods >> 4) & 0x0Fu);
    unsigned cn    = fl & 0x0Fu;
    unsigned cflag = (fl >> 4) & 0x0Fu;

    bool chg_l    = (cflag & (flip ? 2u : 1u)) != 0u;
    bool chg_r    = (cflag & (flip ? 1u : 2u)) != 0u;
    bool chg_c    = (cflag & 4u) != 0u;
    bool x        = flip ^ this_in_case;
    bool ear_l    = (status & (x ? 8u : 2u)) != 0u;
    bool ear_r    = (status & (x ? 2u : 8u)) != 0u;
    bool lid_open = ((lid >> 3) & 1u) == 0u;

    int8_t left_pct  = nibble_to_pct(ln);
    int8_t right_pct = nibble_to_pct(rn);
    int8_t case_pct  = nibble_to_pct(cn);
    uint32_t exact_flags = 0u;

    if (enc_key != NULL) {
        uint8_t dec[16];
        aes128_decrypt_block(enc_key, p + 11u, dec);

        uint8_t raw_l = dec[flip ? 2u : 1u];
        uint8_t raw_r = dec[flip ? 1u : 2u];
        uint8_t raw_c = dec[3u];
        int lv = (int)(raw_l & 0x7Fu);
        int rv = (int)(raw_r & 0x7Fu);
        int cv = (int)(raw_c & 0x7Fu);

        bool plausible = (lv <= 100 || lv == 127) &&
                         (rv <= 100 || rv == 127) &&
                         (cv <= 100 || cv == 127) &&
                         (lv <= 100 || rv <= 100);
        bool consistent = (lv > 100 || ln == 15u || abs_int(lv / 10 - (int)ln) <= 1) &&
                          (rv > 100 || rn == 15u || abs_int(rv / 10 - (int)rn) <= 1) &&
                          (cv > 100 || cn == 15u || abs_int(cv / 10 - (int)cn) <= 1);
        scrub_buf(dec, sizeof(dec));

        if (!plausible || !consistent) {
            return AAP_ERR_KEY_MISMATCH;
        }
        if (lv <= 100) {
            left_pct = (int8_t)lv;
            chg_l = (raw_l & 0x80u) != 0u;
        }
        if (rv <= 100) {
            right_pct = (int8_t)rv;
            chg_r = (raw_r & 0x80u) != 0u;
        }
        if (cv <= 100) {
            case_pct = (int8_t)cv;
            chg_c = (raw_c & 0x80u) != 0u;
        }
        exact_flags = AAP_BLE_FLAG_EXACT | AAP_BLE_FLAG_VERIFIED;
    }

    uint32_t flags = exact_flags
        | (chg_l ? AAP_BLE_FLAG_CHG_L : 0u)
        | (chg_r ? AAP_BLE_FLAG_CHG_R : 0u)
        | (chg_c ? AAP_BLE_FLAG_CHG_C : 0u)
        | (lid_open ? AAP_BLE_FLAG_LID_OPEN : 0u)
        | (ear_l ? AAP_BLE_FLAG_EAR_L : 0u)
        | (ear_r ? AAP_BLE_FLAG_EAR_R : 0u)
        | ((status & 0x10u) ? AAP_BLE_FLAG_ONE_IN_CASE : 0u)
        | ((status & 0x04u) ? AAP_BLE_FLAG_BOTH_IN_CASE : 0u);

    out->model_id     = model_id;
    out->left_pct     = left_pct;
    out->right_pct    = right_pct;
    out->case_pct     = case_pct;
    out->flags        = flags;
    out->status_raw   = (uint8_t)status;
    out->lid_raw      = (uint8_t)lid;
    out->color        = p[9];
    out->conn_state   = p[10];
    out->primary_left = primary_left;
    return AAP_OK;
}

bool aap_ble_match_aap_battery(const aap_ble_adv_t *adv,
                               int8_t aap_left, int8_t aap_right)
{
    if (adv == NULL) {
        return false;
    }
    if (adv->left_pct >= 0 && aap_left >= 0 &&
        abs_int((int)adv->left_pct - (int)aap_left) > 15) {
        return false;
    }
    if (adv->right_pct >= 0 && aap_right >= 0 &&
        abs_int((int)adv->right_pct - (int)aap_right) > 15) {
        return false;
    }
    return true;
}
