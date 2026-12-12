/*
 * test_aes128.c - Host unit tests for aes128.c.
 *
 * Includes FIPS-197 Appendix C.1, NIST SP 800-38A F.1.2, and the n7airpods
 * TEST_ENC vector (Copyright (c) 2026 Danilo Fragoso, MIT License).
 */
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

int main(void)
{
    /* 1. FIPS-197 Appendix C.1 (AES-128) */
    static const uint8_t k1[16] = {
        0x00u,0x01u,0x02u,0x03u,0x04u,0x05u,0x06u,0x07u,
        0x08u,0x09u,0x0au,0x0bu,0x0cu,0x0du,0x0eu,0x0fu
    };
    static const uint8_t pt1[16] = {
        0x00u,0x11u,0x22u,0x33u,0x44u,0x55u,0x66u,0x77u,
        0x88u,0x99u,0xaau,0xbbu,0xccu,0xddu,0xeeu,0xffu
    };
    static const uint8_t ct1[16] = {
        0x69u,0xc4u,0xe0u,0xd8u,0x6au,0x7bu,0x04u,0x30u,
        0xd8u,0xcdu,0xb7u,0x80u,0x70u,0xb4u,0xc5u,0x5au
    };

    uint8_t out[16];
    aes128_encrypt_block(k1, pt1, out);
    check(memcmp(out, ct1, 16) == 0, "FIPS-197 C.1 encrypt");

    aes128_decrypt_block(k1, ct1, out);
    check(memcmp(out, pt1, 16) == 0, "FIPS-197 C.1 decrypt");

    /* 2. NIST SP 800-38A F.1.1 / F.1.2 (ECB-AES128, block 1) */
    static const uint8_t k2[16] = {
        0x2bu,0x7eu,0x15u,0x16u,0x28u,0xaeu,0xd2u,0xa6u,
        0xabu,0xf7u,0x15u,0x88u,0x09u,0xcfu,0x4fu,0x3cu
    };
    static const uint8_t pt2[16] = {
        0x6bu,0xc1u,0xbeu,0xe2u,0x2eu,0x40u,0x9fu,0x96u,
        0xe9u,0x3du,0x7eu,0x11u,0x73u,0x93u,0x17u,0x2au
    };
    static const uint8_t ct2[16] = {
        0x3au,0xd7u,0x7bu,0xb4u,0x0du,0x7au,0x36u,0x60u,
        0xa8u,0x9eu,0xcau,0xf3u,0x24u,0x66u,0xefu,0x97u
    };

    aes128_encrypt_block(k2, pt2, out);
    check(memcmp(out, ct2, 16) == 0, "SP 800-38A F.1.1 encrypt");

    aes128_decrypt_block(k2, ct2, out);
    check(memcmp(out, pt2, 16) == 0, "SP 800-38A F.1.2 decrypt");

    /* 3. n7airpods TEST_ENC vector (k1 encrypts AirPods exact-battery plaintext) */
    static const uint8_t test_enc[16] = {
        0xf9u,0xdbu,0x1au,0xd7u,0x7fu,0x6fu,0xbcu,0xf5u,
        0xbau,0xb1u,0xe3u,0xa9u,0x6cu,0xdfu,0xefu,0xa4u
    };
    aes128_decrypt_block(k1, test_enc, out);
    check((out[1] & 0x7fu) == 83u, "TEST_ENC left exact level == 83");
    check((out[1] & 0x80u) != 0u,  "TEST_ENC left charging bit set");
    check((out[2] & 0x7fu) == 100u,"TEST_ENC right exact level == 100");
    check((out[3] & 0x7fu) == 61u, "TEST_ENC case exact level == 61");

    /* Re-encrypting the decrypted plaintext reproduces TEST_ENC */
    uint8_t reenc[16];
    aes128_encrypt_block(k1, out, reenc);
    check(memcmp(reenc, test_enc, 16) == 0, "TEST_ENC re-encrypt round-trip");

    /* 4. In-place operation (in == out) */
    uint8_t inplace[16];
    memcpy(inplace, pt1, 16);
    aes128_encrypt_block(k1, inplace, inplace);
    check(memcmp(inplace, ct1, 16) == 0, "in-place encrypt");
    aes128_decrypt_block(k1, inplace, inplace);
    check(memcmp(inplace, pt1, 16) == 0, "in-place decrypt");

    printf("test_aes128: PASS=%d FAIL=%d\n", g_pass, g_fail);
    return g_fail != 0 ? 1 : 0;
}
