/*
 * mikeybus.h - 可攜式 C99 MikeyBus（Lightning EarPods）封包組裝 / 解析 / CRC / ACK。
 *
 * 純資料處理：不碰任何硬體暫存器、無 malloc、無可變全域狀態、無平台相關標頭。
 *
 * 規格出處（唯一依據）：
 *   the project's hardware notes (not in this repository)
 *     §0 摘要表：wire = 5 byte header + payload + 2 byte CRC
 *     §3.1 TX wire 格式、§3.2 CRC、§3.3 ACK 與 RX、§3.4 測試向量
 *   測試向量出處：同目錄 lightning-crc-check.c
 *
 * 標記：[O] = 規格文件標示為反組譯或資料直接看到；[I] = 推論。
 * 本檔不含任何 Apple 程式碼或二進位資料。
 */
#ifndef MIKEYBUS_H
#define MIKEYBUS_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ---- wire 格式常數 ------------------------------------------------------- */

/* 5 byte header：w[0]=0、w[1]=N、w[2]=sub、w[3]=flags、w[4]=seq [O §0、§3.1] */
#define MB_HEADER_LEN        5u
/* 2 byte CRC，涵蓋 w[0..N+4]，高位元組先送 [O §3.2] */
#define MB_CRC_LEN           2u
/* 總長 N+7 [O §3.1] */
#define MB_MIN_WIRE_LEN      7u
/* ACK 固定 7 bytes：00 00 00 02 seq CRC_H CRC_L [O §3.3] */
#define MB_ACK_LEN           7u
/* w[1] 只有 1 byte，所以 N 上限 255 [O §3.1] */
#define MB_MAX_PAYLOAD       255u
/*
 * RX 路徑的長度上限：原廠讀 RX 時 N+3 > 0x98 視為錯誤 [O §3.3]，
 * 換算成 N 上限 0x95。mb_parse 目前「不」強制這個上限，見 README 未解問題。
 */
#define MB_RX_MAX_PAYLOAD    0x95u

/* w[2] sub：0x00 = 標準命令，0xFF = CS46L05 vendor 通道 [O §3.1] */
#define MB_SUB_STANDARD      0x00u
#define MB_SUB_VENDOR        0xFFu

/* w[3]：主機送出的資料封包固定 0x40 [O §3.1] */
#define MB_FLAG_HOST_DATA    0x40u
/* w[3]：主機 ACK 固定 0x02 [O §3.3] */
#define MB_FLAG_ACK          0x02u
/* RX 分派用 r[3] 低 nibble：2 = ACK、0 = 資料 [O §3.3] */
#define MB_FLAG_NIBBLE_MASK  0x0Fu
/* RX r[3] bit7 = 1 代表配件要求 TX 序號歸零 [O §3.3] */
#define MB_FLAG_RESYNC       0x80u

/* ---- 錯誤碼 -------------------------------------------------------------- */

typedef enum {
    MB_OK                   =  0,
    MB_ERR_INVALID_ARG      = -1, /* NULL 指標或矛盾的參數 */
    MB_ERR_BUF_TOO_SMALL    = -2, /* 呼叫端輸出緩衝區容量不足 */
    MB_ERR_TOO_LONG         = -3, /* payload 長度超過 w[1] 可表示的範圍 */
    MB_ERR_TRUNCATED        = -4, /* 輸入長度不足一個最小封包（< 7） */
    MB_ERR_LENGTH_MISMATCH  = -5, /* w[1] 長度欄位與實際長度不合 */
    MB_ERR_BAD_CRC          = -6  /* CRC 不符 */
} mb_err_t;

/* ---- 解析輸出 ----------------------------------------------------------- */

typedef struct {
    uint8_t        w0;          /* w[0]：格式固定為 0 */
    uint8_t        payload_len; /* w[1]：payload 長度 N */
    uint8_t        sub;         /* w[2]：0x00 標準命令 / 0xFF vendor 通道 */
    uint8_t        flags;       /* w[3]：主機資料封包為 0x40；ACK 為 0x02 */
    uint8_t        seq;         /* w[4]：序號 */
    const uint8_t *payload;     /* 指向 wire 內的 w[5..N+4]；payload_len == 0 時不讀取 */
} mb_packet;

/* ---- API ---------------------------------------------------------------- */

/*
 * CRC-16/ARC：反射多項式 0xA001、初值 0、無 xorout [O §3.2]。
 * p == NULL 或 n == 0 時回傳 0（空輸入的 CRC 就是初值 0；此函式沒有錯誤通道）。
 */
uint16_t mb_crc16(const uint8_t *p, size_t n);

/*
 * 組一封主機資料封包：00 N sub 40 seq payload CRC_H CRC_L，總長 N+7。
 * 回傳總長，錯誤回負值：
 *   out == NULL 或（payload == NULL 且 n > 0）  -> MB_ERR_INVALID_ARG
 *   n > 255                                      -> MB_ERR_TOO_LONG
 *   cap < N+7                                    -> MB_ERR_BUF_TOO_SMALL
 * 成功時 out[0..N+6] 全部寫入；容量不足時不寫入任何 byte。
 */
int mb_build(uint8_t sub, uint8_t seq, const uint8_t *payload, size_t n,
             uint8_t *out, size_t cap);

/*
 * 解析並驗證一封 wire 封包：檢查長度（len == w[1] + 7）與 CRC。
 * 成功回 MB_OK 並填入 out（payload 指向 wire 內部，不複製）；錯誤回負值。
 * 注意：只接受 TX wire 格式的 N+7；RX 路徑讀到的 N+8（含 1 byte 硬體狀態尾）
 * 不在這裡處理，見 README 未解問題。
 */
int mb_parse(const uint8_t *wire, size_t len, mb_packet *out);

/*
 * 組 ACK：00 00 00 02 seq CRC_H CRC_L（CRC 涵蓋前 5 byte）[O §3.3]。
 * 回傳 7（MB_ACK_LEN），out == NULL 回 MB_ERR_INVALID_ARG。
 */
int mb_build_ack(uint8_t seq, uint8_t out[7]);

/*
 * 辨識 ACK：回 1 = 是 ACK（seq 非 NULL 時寫入被確認的序號 w[4]）；
 * 回 0 = 不是 ACK（長度、欄位或 CRC 不符）；回負值 = 參數錯誤（wire == NULL）。
 * 判定條件：len == 7、w[0..2] == 0、w[3] 低 nibble == 2、CRC 正確 [O §3.3]。
 */
int mb_is_ack(const uint8_t *wire, size_t len, uint8_t *seq);

#ifdef __cplusplus
}
#endif

#endif /* MIKEYBUS_H */
