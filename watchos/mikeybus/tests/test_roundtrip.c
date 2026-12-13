/*
 * test_roundtrip.c - build -> parse 往返與完整 wire 向量。
 *
 * N = 0、1、255（w[1] 可表示的最大值），sub 0x00 與 0xFF；
 * 另與 lightning-p0-registers.md §3.4 的兩筆完整 wire 逐 byte 比對。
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

static void roundtrip(uint8_t sub, uint8_t seq, size_t n, const char *label)
{
    static uint8_t payload[MB_MAX_PAYLOAD];
    uint8_t wire[MB_MAX_PAYLOAD + MB_MIN_WIRE_LEN];
    mb_packet pkt;
    size_t total = n + MB_MIN_WIRE_LEN;
    size_t i;
    uint16_t crc;
    int rc;
    int ok;

    for (i = 0; i < n; ++i)
        payload[i] = (uint8_t)((i * 7u + 3u) & 0xffu);

    rc = mb_build(sub, seq, payload, n, wire, sizeof wire);
    if (rc != (int)total) {
        printf("  FAIL: %s (build rc=%d, expected=%lu)\n", label, rc,
               (unsigned long)total);
        g_fail++;
        return;
    }

    crc = mb_crc16(wire, n + MB_HEADER_LEN);
    ok = wire[0] == 0x00u &&
         wire[1] == (uint8_t)n &&
         wire[2] == sub &&
         wire[3] == MB_FLAG_HOST_DATA &&
         wire[4] == seq &&
         wire[n + 5u] == (uint8_t)(crc >> 8) &&
         wire[n + 6u] == (uint8_t)(crc & 0xffu);

    if (mb_parse(wire, total, &pkt) != MB_OK) {
        ok = 0;
    } else if (pkt.w0 != 0x00u || pkt.payload_len != (uint8_t)n ||
               pkt.sub != sub || pkt.flags != MB_FLAG_HOST_DATA ||
               pkt.seq != seq) {
        ok = 0;
    } else if (n != 0u && memcmp(pkt.payload, payload, n) != 0) {
        ok = 0;
    }

    printf("  %s: %s (N=%lu, sub=%02X, seq=%02X, wire=%lu)\n",
           ok ? "PASS" : "FAIL", label, (unsigned long)n, (unsigned)sub,
           (unsigned)seq, (unsigned long)total);
    if (ok)
        g_pass++;
    else
        g_fail++;
}

int main(void)
{
    static const uint8_t get_info_payload[2] = {0x02u, 0x01u};
    static const uint8_t exp_seq0[9] = {
        0x00u, 0x02u, 0x00u, 0x40u, 0x00u, 0x02u, 0x01u, 0x82u, 0xd4u
    };
    static const uint8_t exp_seq1[9] = {
        0x00u, 0x02u, 0x00u, 0x40u, 0x01u, 0x02u, 0x01u, 0x42u, 0x85u
    };
    uint8_t wire[16];
    int rc;

    roundtrip(MB_SUB_STANDARD, 0x00u, 0u, "roundtrip N=0 sub=0x00");
    roundtrip(MB_SUB_STANDARD, 0x00u, 1u, "roundtrip N=1 sub=0x00");
    roundtrip(MB_SUB_STANDARD, 0x00u, MB_MAX_PAYLOAD, "roundtrip N=255 sub=0x00");
    roundtrip(MB_SUB_VENDOR, 0x00u, 0u, "roundtrip N=0 sub=0xFF");
    roundtrip(MB_SUB_VENDOR, 0x00u, 1u, "roundtrip N=1 sub=0xFF");
    roundtrip(MB_SUB_VENDOR, 0x00u, MB_MAX_PAYLOAD, "roundtrip N=255 sub=0xFF");
    roundtrip(MB_SUB_VENDOR, 0xffu, 3u, "roundtrip N=3 sub=0xFF seq=0xFF");

    rc = mb_build(MB_SUB_STANDARD, 0x00u, get_info_payload, 2u, wire, sizeof wire);
    check(rc == 9 && memcmp(wire, exp_seq0, sizeof exp_seq0) == 0,
          "build GetDeviceInfo seq=0 == 00 02 00 40 00 02 01 82 D4");

    rc = mb_build(MB_SUB_STANDARD, 0x01u, get_info_payload, 2u, wire, sizeof wire);
    check(rc == 9 && memcmp(wire, exp_seq1, sizeof exp_seq1) == 0,
          "build GetDeviceInfo seq=1 == 00 02 00 40 01 02 01 42 85");

    printf("PASS=%d FAIL=%d\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
