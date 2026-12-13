/*
 * test_ack.c - ACK 的組裝與辨識（格式：00 00 00 02 seq CRC_H CRC_L）。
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

int main(void)
{
    static const uint8_t exp_ack0[MB_ACK_LEN] = {
        0x00u, 0x00u, 0x00u, 0x02u, 0x00u, 0x60u, 0x01u
    };
    static const uint8_t payload[2] = {0x02u, 0x01u};
    uint8_t ack[MB_ACK_LEN];
    uint8_t buf[MB_ACK_LEN];
    uint8_t data[16];
    mb_packet pkt;
    uint8_t seq = 0u;
    int rc;

    rc = mb_build_ack(0x00u, ack);
    check(rc == (int)MB_ACK_LEN && memcmp(ack, exp_ack0, sizeof exp_ack0) == 0,
          "build_ack seq=0 == 00 00 00 02 00 60 01");

    check(mb_build_ack(0xabu, ack) == (int)MB_ACK_LEN,
          "build_ack seq=0xAB 回傳 7");
    seq = 0u;
    check(mb_is_ack(ack, MB_ACK_LEN, &seq) == 1 && seq == 0xabu,
          "is_ack 辨識自己組的 ACK 並取回 seq=0xAB");
    check(mb_is_ack(ack, MB_ACK_LEN, NULL) == 1, "is_ack 的 seq 指標可為 NULL");

    check(mb_parse(ack, MB_ACK_LEN, &pkt) == MB_OK &&
          pkt.payload_len == 0u && pkt.sub == MB_SUB_STANDARD &&
          pkt.flags == MB_FLAG_ACK && pkt.seq == 0xabu,
          "parse 接受 ACK 封包（N=0、flags=0x02、seq=0xAB）");

    memcpy(buf, ack, MB_ACK_LEN);
    buf[5] ^= 0x01u;
    check(mb_is_ack(buf, MB_ACK_LEN, &seq) == 0, "is_ack：CRC 錯一個 bit -> 0");

    rc = mb_build(MB_SUB_STANDARD, 0x00u, payload, 2u, data, sizeof data);
    check(rc == 9 && mb_is_ack(data, (size_t)rc, &seq) == 0,
          "is_ack：資料封包 -> 0");

    check(mb_is_ack(ack, MB_ACK_LEN - 1u, &seq) == 0, "is_ack：長度 6 -> 0");
    check(mb_is_ack(ack, MB_ACK_LEN + 1u, &seq) == 0, "is_ack：長度 8 -> 0");

    memcpy(buf, ack, MB_ACK_LEN);
    buf[3] = MB_FLAG_HOST_DATA;
    check(mb_is_ack(buf, MB_ACK_LEN, &seq) == 0, "is_ack：w[3]=0x40 -> 0");

    /* 上一項的 CRC 已失效，可能只被 CRC 擋下。N=0 的資料封包同樣是 7 bytes、
     * w[0..2]=0 且 CRC 正確，只有 w[3]=0x40 能把它和 ACK 分開。 */
    rc = mb_build(MB_SUB_STANDARD, 0x00u, NULL, 0u, data, sizeof data);
    check(rc == (int)MB_ACK_LEN && mb_is_ack(data, (size_t)rc, &seq) == 0,
          "is_ack：N=0 資料封包（CRC 正確、w[3]=0x40）-> 0");

    printf("PASS=%d FAIL=%d\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
