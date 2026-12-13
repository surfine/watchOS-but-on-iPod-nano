/*
 * mikeybus.c - MikeyBus 封包組裝 / 解析 / CRC / ACK 實作。
 *
 * 規格出處：本專案的硬體筆記（不在公開 repo） §0、§3。
 * 標記：[O] = 規格文件標示為直接觀察；[I] = 推論。
 * 純資料處理：不碰硬體暫存器、無 malloc、無可變全域狀態、無平台相關標頭。
 */
#include "mikeybus.h"

/* CRC-16/ARC 反射多項式；初值 0、無 xorout [O §3.2] */
#define MB_CRC_POLY 0xA001u

uint16_t mb_crc16(const uint8_t *p, size_t n)
{
    uint16_t crc = 0u;
    size_t i;
    unsigned bit;

    if (p == NULL)
        return 0u; /* 沒有錯誤通道：NULL 與空輸入都回傳初值 0 */

    for (i = 0; i < n; ++i) {
        crc ^= (uint16_t)p[i];
        for (bit = 0; bit < 8u; ++bit)
            crc = (uint16_t)((crc >> 1) ^ ((crc & 1u) ? MB_CRC_POLY : 0u));
    }
    return crc;
}

/* 把 frame[0..covered-1] 的 CRC 寫進 dst[0..1]，高位元組先送 [O §3.2] */
static void mb_put_crc(uint8_t *dst, const uint8_t *frame, size_t covered)
{
    uint16_t crc = mb_crc16(frame, covered);

    dst[0] = (uint8_t)(crc >> 8);
    dst[1] = (uint8_t)(crc & 0xffu);
}

/* 讀出封包尾端自帶的 CRC 欄位（高位元組在前） */
static uint16_t mb_get_crc(const uint8_t *wire, size_t covered)
{
    return (uint16_t)(((unsigned)wire[covered] << 8) |
                      (unsigned)wire[covered + 1u]);
}

int mb_build(uint8_t sub, uint8_t seq, const uint8_t *payload, size_t n,
             uint8_t *out, size_t cap)
{
    size_t total;
    size_t i;

    if (out == NULL)
        return MB_ERR_INVALID_ARG;
    if (payload == NULL && n != 0u)
        return MB_ERR_INVALID_ARG;
    if (n > MB_MAX_PAYLOAD)
        return MB_ERR_TOO_LONG;

    total = n + MB_MIN_WIRE_LEN;
    if (cap < total)
        return MB_ERR_BUF_TOO_SMALL;

    out[0] = 0x00u;             /* w[0] 固定 0 [O §3.1] */
    out[1] = (uint8_t)n;        /* w[1] payload 長度 N [O §3.1] */
    out[2] = sub;               /* w[2] sub [O §3.1] */
    out[3] = MB_FLAG_HOST_DATA; /* w[3] 0x40 主機送出的資料封包 [O §3.1] */
    out[4] = seq;               /* w[4] 序號 [O §3.1] */

    for (i = 0; i < n; ++i)
        out[MB_HEADER_LEN + i] = payload[i];

    /* CRC 涵蓋 w[0..N+4] = 5 byte header + payload [O §3.2] */
    mb_put_crc(out + MB_HEADER_LEN + n, out, n + MB_HEADER_LEN);

    return (int)total;
}

int mb_parse(const uint8_t *wire, size_t len, mb_packet *out)
{
    size_t covered;
    uint16_t expected;
    uint16_t actual;

    if (wire == NULL || out == NULL)
        return MB_ERR_INVALID_ARG;
    if (len < MB_MIN_WIRE_LEN)
        return MB_ERR_TRUNCATED;
    if ((size_t)wire[1] + MB_MIN_WIRE_LEN != len)
        return MB_ERR_LENGTH_MISMATCH;

    covered = len - MB_CRC_LEN;
    expected = mb_get_crc(wire, covered);
    actual = mb_crc16(wire, covered);
    if (actual != expected)
        return MB_ERR_BAD_CRC;

    /*
     * 這裡驗的是 TX wire 格式（總長 N+7）。
     * RX 路徑原廠讀到的是 N+8，多 1 byte 硬體狀態尾 [O §3.3]；
     * 原廠軟體不重算 RX CRC [O]，[I] 推論由 codec 硬體檢查並反映在狀態尾，
     * 而狀態尾 bit1 的意義未知（原廠忽略）[I]。本函式不處理狀態尾。
     */
    out->w0 = wire[0];
    out->payload_len = wire[1];
    out->sub = wire[2];
    out->flags = wire[3];
    out->seq = wire[4];
    out->payload = wire + MB_HEADER_LEN;

    return MB_OK;
}

int mb_build_ack(uint8_t seq, uint8_t out[7])
{
    if (out == NULL)
        return MB_ERR_INVALID_ARG;

    out[0] = 0x00u;           /* ACK 格式 00 00 00 02 seq [O §3.3] */
    out[1] = 0x00u;
    out[2] = 0x00u;
    out[3] = MB_FLAG_ACK;     /* 主機 ACK 的 w[3] 是 0x02，不是 0x40 [O §3.3] */
    out[4] = seq;

    /* CRC 一樣涵蓋前 5 byte [O §3.3] */
    mb_put_crc(out + MB_HEADER_LEN, out, MB_HEADER_LEN);

    return (int)MB_ACK_LEN;
}

int mb_is_ack(const uint8_t *wire, size_t len, uint8_t *seq)
{
    size_t covered;
    uint16_t expected;
    uint16_t actual;

    if (wire == NULL)
        return MB_ERR_INVALID_ARG;

    /* 不是 7 bytes 就不可能是 ACK；這不算錯誤 */
    if (len != MB_ACK_LEN)
        return 0;
    /* ACK 格式的 w[0..2] 固定為 0 [O §3.3] */
    if (wire[0] != 0x00u || wire[1] != 0x00u || wire[2] != 0x00u)
        return 0;
    /* RX 分派規則：r[3] 低 nibble == 2 視為 ACK [O §3.3] */
    if ((wire[3] & MB_FLAG_NIBBLE_MASK) != MB_FLAG_ACK)
        return 0;

    covered = MB_HEADER_LEN;
    expected = mb_get_crc(wire, covered);
    actual = mb_crc16(wire, covered);
    if (actual != expected)
        return 0;

    if (seq != NULL)
        *seq = wire[4]; /* 被確認的 TX 序號 [O §3.3] */

    return 1;
}
