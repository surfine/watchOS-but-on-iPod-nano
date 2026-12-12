/*
 * test_aap_ble.c - Host unit tests for aap_ble.c.
 *
 * Uses all 5 captured AirPods Pro 2 (USB-C) advertisements and the synthetic
 * encrypted fixture from n7airpods (Copyright (c) 2026 Danilo Fragoso, MIT License),
 * plus additional synthetic encrypted and negative test cases.
 */
#include "aap.h"
#include "aes128.h"

#include <stdio.h>
#include <string.h>

static int g_pass = 0;
static int g_fail = 0;

static void check(int cond, const char *name)
{
    if (cond) {
        g_pass++;
    } else {
        printf("  FAIL: %s\n", name);
        g_fail++;
    }
}

struct real_adv {
    uint32_t t;
    int      rssi;
    size_t   len;
    uint8_t  d[32];
};

static const struct real_adv k_real[] = {
#include "fixtures/real_adverts.inc"
};

static void test_real_adverts(void)
{
    aap_ble_adv_t adv;
    int rc;

    check(sizeof(k_real) / sizeof(k_real[0]) == 5u, "fixture contains all 5 real adverts");

    /* real[0]: R-primary (status=0x15), L=80%+, R=100%+, C=60%, lid open, both in case */
    rc = aap_ble_parse_adv(k_real[0].d, k_real[0].len, NULL, &adv);
    check(rc == AAP_OK, "real[0] parse ok");
    check(adv.model_id == 0x2420u, "real[0] model 0x2420 (Pro 2 USB-C)");
    check(!adv.primary_left, "real[0] right pod is primary");
    check(adv.left_pct == 80 && adv.right_pct == 100 && adv.case_pct == 60,
          "real[0] coarse levels L=80 R=100 C=60");
    check((adv.flags & AAP_BLE_FLAG_CHG_L) != 0u &&
          (adv.flags & AAP_BLE_FLAG_CHG_R) != 0u &&
          (adv.flags & AAP_BLE_FLAG_CHG_C) == 0u,
          "real[0] charging flags L+R");
    check((adv.flags & AAP_BLE_FLAG_LID_OPEN) != 0u &&
          (adv.flags & AAP_BLE_FLAG_BOTH_IN_CASE) != 0u &&
          (adv.flags & AAP_BLE_FLAG_EXACT) == 0u,
          "real[0] lid open & both in case & not exact");

    /* real[1]: L-primary (status=0x75), same levels L=80%+, R=100%+, C=60% */
    rc = aap_ble_parse_adv(k_real[1].d, k_real[1].len, NULL, &adv);
    check(rc == AAP_OK && adv.primary_left &&
          adv.model_id == 0x2420u &&
          adv.left_pct == 80 && adv.right_pct == 100 && adv.case_pct == 60 &&
          (adv.flags & AAP_BLE_FLAG_CHG_L) != 0u &&
          (adv.flags & AAP_BLE_FLAG_CHG_R) != 0u &&
          (adv.flags & AAP_BLE_FLAG_LID_OPEN) != 0u,
          "real[1] L-primary agrees with real[0]");

    /* real[2]: R-primary (status=0x13), L=80%+ (in case), R=90% (in ear), C=60% */
    rc = aap_ble_parse_adv(k_real[2].d, k_real[2].len, NULL, &adv);
    check(rc == AAP_OK && !adv.primary_left &&
          adv.left_pct == 80 && adv.right_pct == 90 && adv.case_pct == 60 &&
          (adv.flags & AAP_BLE_FLAG_CHG_L) != 0u &&
          (adv.flags & AAP_BLE_FLAG_CHG_R) == 0u &&
          (adv.flags & AAP_BLE_FLAG_EAR_R) != 0u &&
          (adv.flags & AAP_BLE_FLAG_EAR_L) == 0u &&
          (adv.flags & AAP_BLE_FLAG_ONE_IN_CASE) != 0u,
          "real[2] R in ear, L charging in case");

    /* real[3]: L-primary (status=0x73), same state as real[2] */
    rc = aap_ble_parse_adv(k_real[3].d, k_real[3].len, NULL, &adv);
    check(rc == AAP_OK && adv.primary_left &&
          adv.left_pct == 80 && adv.right_pct == 90 && adv.case_pct == 60 &&
          (adv.flags & AAP_BLE_FLAG_CHG_L) != 0u &&
          (adv.flags & AAP_BLE_FLAG_CHG_R) == 0u &&
          (adv.flags & AAP_BLE_FLAG_EAR_R) != 0u &&
          (adv.flags & AAP_BLE_FLAG_EAR_L) == 0u,
          "real[3] L-primary agrees with real[2]");

    /* real[4]: both buds in ear, case battery unknown (0xF -> -1) */
    rc = aap_ble_parse_adv(k_real[4].d, k_real[4].len, NULL, &adv);
    check(rc == AAP_OK &&
          adv.left_pct == 80 && adv.right_pct == 90 && adv.case_pct == -1 &&
          (adv.flags & AAP_BLE_FLAG_EAR_L) != 0u &&
          (adv.flags & AAP_BLE_FLAG_EAR_R) != 0u &&
          (adv.flags & AAP_BLE_FLAG_CHG_L) == 0u &&
          (adv.flags & AAP_BLE_FLAG_CHG_R) == 0u,
          "real[4] both in ear, case unknown (-1)");

    /* Embedded inside a full BLE AD payload (e.g. Flags + Manufacturer Specific Data) */
    uint8_t wrapped[34];
    wrapped[0] = 0x02u; wrapped[1] = 0x01u; wrapped[2] = 0x1au;
    wrapped[3] = 0x1eu; wrapped[4] = 0xffu;
    memcpy(wrapped + 5u, k_real[0].d, 29u);
    rc = aap_ble_parse_adv(wrapped, sizeof(wrapped), NULL, &adv);
    check(rc == AAP_OK && adv.model_id == 0x2420u &&
          adv.left_pct == 80 && adv.right_pct == 100 && adv.case_pct == 60,
          "locate 4C 00 07 19 inside full BLE AD payload");

    /* AAP battery cross-check */
    check(aap_ble_match_aap_battery(&adv, 83, 95), "AAP battery cross-check within 15% passes");
    check(!aap_ble_match_aap_battery(&adv, 20, 95), "AAP battery cross-check mismatching L fails");
    check(!aap_ble_match_aap_battery(&adv, 80, 20), "AAP battery cross-check mismatching R fails");
    check(aap_ble_match_aap_battery(&adv, -1, 95), "AAP battery cross-check unknown L ignored");
}

static void test_encrypted_adverts(void)
{
    static const uint8_t key[16] = {
        0x00u,0x01u,0x02u,0x03u,0x04u,0x05u,0x06u,0x07u,
        0x08u,0x09u,0x0au,0x0bu,0x0cu,0x0du,0x0eu,0x0fu
    };
    /* n7airpods TEST_ENC ciphertext (L=83 charging, R=100, C=61, primary-left) */
    static const uint8_t test_enc[16] = {
        0xf9u,0xdbu,0x1au,0xd7u,0x7fu,0x6fu,0xbcu,0xf5u,
        0xbau,0xb1u,0xe3u,0xa9u,0x6cu,0xdfu,0xefu,0xa4u
    };

    uint8_t raw[29];
    raw[0]  = 0x4cu; raw[1] = 0x00u; raw[2] = 0x07u; raw[3] = 0x19u;
    raw[4]  = 0x01u; /* paired */
    raw[5]  = 0x24u; raw[6] = 0x20u; /* Pro 2 USB-C */
    raw[7]  = 0x75u; /* primary left (0x20), this in case (0x40), one+both in case */
    raw[8]  = 0xa8u; /* right nibble=10 (100%), left nibble=8 (80%) */
    raw[9]  = 0x36u; /* charging flags 3, case nibble=6 (60%) */
    raw[10] = 0x01u; /* lid open */
    raw[11] = 0x00u; /* white */
    raw[12] = 0x04u; /* conn state */
    memcpy(raw + 13u, test_enc, 16u);

    aap_ble_adv_t adv;
    int rc = aap_ble_parse_adv(raw, sizeof(raw), key, &adv);
    check(rc == AAP_OK, "TEST_ENC encrypted advert parses ok");
    check(adv.left_pct == 83 && adv.right_pct == 100 && adv.case_pct == 61,
          "TEST_ENC exact 1% levels L=83 R=100 C=61");
    check((adv.flags & AAP_BLE_FLAG_EXACT) != 0u &&
          (adv.flags & AAP_BLE_FLAG_VERIFIED) != 0u,
          "TEST_ENC EXACT and VERIFIED flags set");
    check((adv.flags & AAP_BLE_FLAG_CHG_L) != 0u &&
          (adv.flags & AAP_BLE_FLAG_CHG_R) == 0u &&
          (adv.flags & AAP_BLE_FLAG_CHG_C) == 0u,
          "TEST_ENC exact charging bits from decrypted block");

    /* Foreign advert with this key must fail with AAP_ERR_KEY_MISMATCH */
    rc = aap_ble_parse_adv(k_real[0].d, k_real[0].len, key, &adv);
    check(rc == AAP_ERR_KEY_MISMATCH, "foreign real advert rejected with wrong key");

    /* Synthetic encrypted advert with RIGHT pod primary (flip = true) + lid closed + case charging */
    static const uint8_t key2[16] = {
        0x2bu,0x7eu,0x15u,0x16u,0x28u,0xaeu,0xd2u,0xa6u,
        0xabu,0xf7u,0x15u,0x88u,0x09u,0xcfu,0x4fu,0x3cu
    };
    uint8_t pt[16];
    memset(pt, 0, sizeof(pt));
    /* When flip == true: d[1] is right pod, d[2] is left pod, d[3] is case */
    pt[1] = 47u;              /* right = 47%, not charging */
    pt[2] = (uint8_t)(0x80u | 91u); /* left = 91%, charging */
    pt[3] = (uint8_t)(0x80u | 23u); /* case = 23%, charging */

    uint8_t raw2[29];
    raw2[0]  = 0x4cu; raw2[1] = 0x00u; raw2[2] = 0x07u; raw2[3] = 0x19u;
    raw2[4]  = 0x01u;
    raw2[5]  = 0x27u; raw2[6] = 0x20u; /* AirPods Pro 3 */
    raw2[7]  = 0x00u; /* primary right (bit 5 == 0 -> flip = true) */
    raw2[8]  = 0x94u; /* flip=true: high nibble = left (9), low nibble = right (4) */
    raw2[9]  = 0x62u; /* flags=6 (L chg + case chg), case nibble=2 */
    raw2[10] = 0x08u; /* bit 3 == 1 => lid CLOSED */
    raw2[11] = 0x00u;
    raw2[12] = 0x04u;
    aes128_encrypt_block(key2, pt, raw2 + 13u);

    rc = aap_ble_parse_adv(raw2, sizeof(raw2), key2, &adv);
    check(rc == AAP_OK && adv.model_id == 0x2720u && !adv.primary_left &&
          adv.left_pct == 91 && adv.right_pct == 47 && adv.case_pct == 23 &&
          (adv.flags & AAP_BLE_FLAG_CHG_L) != 0u &&
          (adv.flags & AAP_BLE_FLAG_CHG_R) == 0u &&
          (adv.flags & AAP_BLE_FLAG_CHG_C) != 0u &&
          (adv.flags & AAP_BLE_FLAG_LID_OPEN) == 0u &&
          (adv.flags & AAP_BLE_FLAG_EXACT) != 0u,
          "synthetic right-primary encrypted advert with lid closed");

    /* Flipping 1 bit of ciphertext breaks decryption consistency */
    raw2[20] ^= 0x01u;
    rc = aap_ble_parse_adv(raw2, sizeof(raw2), key2, &adv);
    check(rc == AAP_ERR_KEY_MISMATCH, "tampered ciphertext returns AAP_ERR_KEY_MISMATCH");

    /* Case unknown (0x7F) in encrypted block is allowed */
    raw2[9] = 0x2fu; /* case nibble = 0xF unknown */
    pt[3] = 0x7fu;
    aes128_encrypt_block(key2, pt, raw2 + 13u);
    rc = aap_ble_parse_adv(raw2, sizeof(raw2), key2, &adv);
    check(rc == AAP_OK && adv.left_pct == 91 && adv.right_pct == 47 && adv.case_pct == -1,
          "encrypted advert with unknown case (0x7F)");
}

static void test_ble_errors(void)
{
    aap_ble_adv_t adv;

    check(aap_ble_parse_adv(NULL, 29u, NULL, &adv) == AAP_ERR_INVALID_ARG, "BLE NULL data");
    check(aap_ble_parse_adv(k_real[0].d, 29u, NULL, NULL) == AAP_ERR_INVALID_ARG, "BLE NULL out");

    /* Truncated lengths */
    check(aap_ble_parse_adv(k_real[0].d, 0u, NULL, &adv) == AAP_ERR_TRUNCATED, "BLE len 0");
    check(aap_ble_parse_adv(k_real[0].d, 3u, NULL, &adv) == AAP_ERR_TRUNCATED, "BLE len 3");
    check(aap_ble_parse_adv(k_real[0].d, 12u, NULL, &adv) == AAP_ERR_TRUNCATED, "BLE len 12");
    check(aap_ble_parse_adv(k_real[0].d, 28u, NULL, &adv) == AAP_ERR_TRUNCATED, "BLE len 28");

    /* Non-Apple or non-proximity header */
    uint8_t bad[29];
    memcpy(bad, k_real[0].d, 29u);
    bad[2] = 0x10u; /* Nearby Info, not 0x07 Proximity Pairing */
    check(aap_ble_parse_adv(bad, sizeof(bad), NULL, &adv) == AAP_ERR_BAD_HEADER,
          "BLE non-0x07 Apple type rejected");

    /* Unpaired (paired == 0) */
    memcpy(bad, k_real[0].d, 29u);
    bad[4] = 0x00u;
    check(aap_ble_parse_adv(bad, sizeof(bad), NULL, &adv) == AAP_ERR_UNPAIRED,
          "BLE paired==0 rejected");

    /* Non-AirPods model id */
    memcpy(bad, k_real[0].d, 29u);
    bad[5] = 0x12u; bad[6] = 0x34u;
    check(aap_ble_parse_adv(bad, sizeof(bad), NULL, &adv) == AAP_ERR_NOT_AIRPODS,
          "BLE non-AirPods model 0x1234 rejected");
    bad[5] = 0x00u; bad[6] = 0x20u;
    check(aap_ble_parse_adv(bad, sizeof(bad), NULL, &adv) == AAP_ERR_NOT_AIRPODS,
          "BLE model 0x0020 rejected");
}

int main(void)
{
    test_real_adverts();
    test_encrypted_adverts();
    test_ble_errors();
    printf("test_aap_ble: PASS=%d FAIL=%d\n", g_pass, g_fail);
    return g_fail != 0 ? 1 : 0;
}
