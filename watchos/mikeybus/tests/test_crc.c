/*
 * test_crc.c - CRC-16/ARC 測試向量。
 *
 * 向量原樣取自 本專案的硬體筆記（不在公開 repo）
 * （該檔的出處說明見 lightning-p0-registers.md §3.4）：
 *   GetDeviceInfo seq=0 -> 82D4、seq=1 -> 4285、ACK seq=0 -> 6001、
 *   標準檢查字串 "123456789" -> BB3D。
 */
#include "mikeybus.h"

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

/* 檢查 mb_crc16(frame, covered) 等於預期值，且等於封包尾端自帶的 CRC 欄位 */
static void check_frame(const char *name, const uint8_t *frame, size_t size,
                        uint16_t expected)
{
    size_t covered;
    uint16_t embedded;
    uint16_t actual;
    int ok;

    if (size < MB_MIN_WIRE_LEN || size != (size_t)frame[1] + MB_MIN_WIRE_LEN) {
        printf("  FAIL: %s (向量長度與長度欄位不合)\n", name);
        g_fail++;
        return;
    }

    covered = size - MB_CRC_LEN;
    embedded = (uint16_t)(((unsigned)frame[covered] << 8) |
                          (unsigned)frame[covered + 1u]);
    actual = mb_crc16(frame, covered);
    ok = (actual == expected) && (embedded == expected);

    printf("  %s: %s CRC=%04X (expected %04X), covered=%lu, wire=%lu, order=high/low\n",
           ok ? "PASS" : "FAIL", name, (unsigned)actual, (unsigned)expected,
           (unsigned long)covered, (unsigned long)size);
    if (ok)
        g_pass++;
    else
        g_fail++;
}

int main(void)
{
    static const uint8_t get_info_0[] = {
        0x00u, 0x02u, 0x00u, 0x40u, 0x00u, 0x02u, 0x01u, 0x82u, 0xd4u
    };
    static const uint8_t get_info_1[] = {
        0x00u, 0x02u, 0x00u, 0x40u, 0x01u, 0x02u, 0x01u, 0x42u, 0x85u
    };
    static const uint8_t ack_0[] = {
        0x00u, 0x00u, 0x00u, 0x02u, 0x00u, 0x60u, 0x01u
    };
    static const uint8_t check_str[] = "123456789";
    uint8_t changed[16];
    size_t covered = sizeof get_info_0 - MB_CRC_LEN;
    size_t i;
    unsigned bit;
    int insensitive = 0;

    check_frame("GetDeviceInfo seq=0", get_info_0, sizeof get_info_0, 0x82d4u);
    check_frame("GetDeviceInfo seq=1", get_info_1, sizeof get_info_1, 0x4285u);
    check_frame("ACK seq=0", ack_0, sizeof ack_0, 0x6001u);

    check(mb_crc16(check_str, sizeof check_str - 1u) == 0xbb3du,
          "check string \"123456789\" -> BB3D");
    check(mb_crc16(check_str, 0u) == 0x0000u, "empty input -> 0000");
    check(mb_crc16(NULL, 0u) == 0x0000u, "NULL + n=0 -> 0000");

    /* 被涵蓋的每個 bit 翻轉都必須改變 CRC */
    for (i = 0; i < covered; ++i)
        changed[i] = get_info_0[i];
    for (i = 0; i < covered; ++i) {
        for (bit = 0; bit < 8u; ++bit) {
            changed[i] ^= (uint8_t)(1u << bit);
            if (mb_crc16(changed, covered) == 0x82d4u)
                insensitive++;
            changed[i] ^= (uint8_t)(1u << bit);
        }
    }
    check(insensitive == 0, "covered 範圍內每個 bit 翻轉都會改變 CRC");

    printf("PASS=%d FAIL=%d\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
