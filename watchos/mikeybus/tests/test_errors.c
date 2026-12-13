/*
 * test_errors.c - 錯誤路徑：CRC 錯一個 bit、長度欄位與實際長度不合、
 * cap 不夠、payload 過長、輸入過短與參數錯誤。
 */
#include "mikeybus.h"

#include <stdio.h>
#include <string.h>

static int g_pass = 0;
static int g_fail = 0;

#define N_FIX 4u

static void check(int cond, const char *name)
{
    if (cond) {
        g_pass++;
    } else {
        printf("  FAIL: %s\n", name);
        g_fail++;
    }
}

static void check_rc(int actual, int expected, const char *name)
{
    if (actual == expected) {
        g_pass++;
    } else {
        printf("  FAIL: %s (rc=%d, expected=%d)\n", name, actual, expected);
        g_fail++;
    }
}

static void build_fixture(uint8_t *wire, size_t cap)
{
    static const uint8_t payload[N_FIX] = {0x11u, 0x22u, 0x33u, 0x44u};
    int rc = mb_build(MB_SUB_STANDARD, 0x07u, payload, N_FIX, wire, cap);

    if (rc != (int)(N_FIX + MB_MIN_WIRE_LEN)) {
        printf("  FAIL: fixture build (rc=%d)\n", rc);
        g_fail++;
    }
}

/* 逐一翻轉 wire 上每個 byte 的每個 bit，全部必須被 parse 擋下 */
static void test_bitflip(void)
{
    uint8_t base[MB_MAX_PAYLOAD + MB_MIN_WIRE_LEN];
    uint8_t wire[MB_MAX_PAYLOAD + MB_MIN_WIRE_LEN];
    mb_packet pkt;
    size_t len = N_FIX + MB_MIN_WIRE_LEN;
    size_t i;
    unsigned bit;
    int accepted = 0;
    int wrong_code = 0;

    build_fixture(base, sizeof base);

    for (i = 0; i < len; ++i) {
        for (bit = 0; bit < 8u; ++bit) {
            int rc;

            memcpy(wire, base, len);
            wire[i] ^= (uint8_t)(1u << bit);
            rc = mb_parse(wire, len, &pkt);
            if (rc == MB_OK)
                accepted++;
            /* w[1] 是長度欄位：翻轉後長度不合；其餘 byte 翻轉應造成 CRC 不符 */
            if (i == 1u) {
                if (rc != MB_ERR_LENGTH_MISMATCH)
                    wrong_code++;
            } else if (rc != MB_ERR_BAD_CRC) {
                wrong_code++;
            }
        }
    }

    check(accepted == 0, "任何單一 bit 翻轉都不得解析成功");
    check(wrong_code == 0,
          "bit 翻轉回傳碼正確（w[1]=LENGTH_MISMATCH，其餘=BAD_CRC）");
}

static void test_length_mismatch(void)
{
    uint8_t wire[MB_MAX_PAYLOAD + MB_MIN_WIRE_LEN];
    mb_packet pkt;
    size_t len = N_FIX + MB_MIN_WIRE_LEN;

    build_fixture(wire, sizeof wire);

    wire[1] = (uint8_t)(N_FIX + 1u);
    check_rc(mb_parse(wire, len, &pkt), MB_ERR_LENGTH_MISMATCH,
             "長度欄位比實際多 1");

    wire[1] = (uint8_t)(N_FIX - 1u);
    check_rc(mb_parse(wire, len, &pkt), MB_ERR_LENGTH_MISMATCH,
             "長度欄位比實際少 1");

    wire[1] = (uint8_t)N_FIX;
    check_rc(mb_parse(wire, len + 1u, &pkt), MB_ERR_LENGTH_MISMATCH,
             "實際長度多 1 byte");
    check_rc(mb_parse(wire, len - 1u, &pkt), MB_ERR_LENGTH_MISMATCH,
             "實際長度少 1 byte");

    check_rc(mb_parse(wire, MB_MIN_WIRE_LEN - 1u, &pkt), MB_ERR_TRUNCATED,
             "len < 7 -> TRUNCATED");
    check_rc(mb_parse(wire, 0u, &pkt), MB_ERR_TRUNCATED, "len = 0 -> TRUNCATED");
}

static void test_capacity(void)
{
    static const uint8_t payload[N_FIX] = {0x11u, 0x22u, 0x33u, 0x44u};
    static uint8_t big[MB_MAX_PAYLOAD + 1u];
    uint8_t wire[MB_MAX_PAYLOAD + MB_MIN_WIRE_LEN];

    check_rc(mb_build(MB_SUB_STANDARD, 0x01u, payload, N_FIX, wire,
                      N_FIX + MB_MIN_WIRE_LEN - 1u),
             MB_ERR_BUF_TOO_SMALL, "cap 比 N+7 少 1 byte");
    check_rc(mb_build(MB_SUB_STANDARD, 0x01u, payload, N_FIX, wire, 0u),
             MB_ERR_BUF_TOO_SMALL, "cap = 0");
    check_rc(mb_build(MB_SUB_STANDARD, 0x01u, payload, N_FIX, wire,
                      N_FIX + MB_MIN_WIRE_LEN),
             (int)(N_FIX + MB_MIN_WIRE_LEN), "cap 剛好 N+7");
    check_rc(mb_build(MB_SUB_STANDARD, 0x01u, big, MB_MAX_PAYLOAD + 1u, wire,
                      sizeof wire),
             MB_ERR_TOO_LONG, "n = 256 > 255");
}

static void test_arguments(void)
{
    static const uint8_t payload[N_FIX] = {0x11u, 0x22u, 0x33u, 0x44u};
    uint8_t wire[MB_MAX_PAYLOAD + MB_MIN_WIRE_LEN];
    mb_packet pkt;

    check_rc(mb_build(MB_SUB_STANDARD, 0x00u, payload, N_FIX, NULL, sizeof wire),
             MB_ERR_INVALID_ARG, "build out = NULL");
    check_rc(mb_build(MB_SUB_STANDARD, 0x00u, NULL, N_FIX, wire, sizeof wire),
             MB_ERR_INVALID_ARG, "build payload = NULL 且 n > 0");
    check_rc(mb_build(MB_SUB_STANDARD, 0x00u, NULL, 0u, wire, sizeof wire),
             (int)MB_MIN_WIRE_LEN, "build n = 0 且 payload = NULL");
    check_rc(mb_parse(NULL, sizeof wire, &pkt), MB_ERR_INVALID_ARG,
             "parse wire = NULL");
    check_rc(mb_parse(wire, sizeof wire, NULL), MB_ERR_INVALID_ARG,
             "parse out = NULL");
    check_rc(mb_build_ack(0x00u, NULL), MB_ERR_INVALID_ARG,
             "build_ack out = NULL");
    check_rc(mb_is_ack(NULL, MB_ACK_LEN, NULL), MB_ERR_INVALID_ARG,
             "is_ack wire = NULL");
}

int main(void)
{
    test_bitflip();
    test_length_mismatch();
    test_capacity();
    test_arguments();

    printf("PASS=%d FAIL=%d\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
