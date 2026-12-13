/*
 * tristar.h - TriStar（Lightning 偵測與 ID 晶片）I2C 暫存器行為模型。
 *
 * 純狀態機：不碰硬體、無 malloc、無可變全域狀態、無平台相關標頭。
 * 給之後的 NanoEmu 裝置模型（nano7_tristar.c，不在本單）與核心驅動測試共用。
 *
 * 規格出處（唯一依據）：
 *   the project's hardware notes (not in this repository)
 *     §1.1 存取方式、§1.2 暫存器表、§1.3 ID 流程與配件 type、§1.4 中斷路徑
 *   the project's hardware notes (not in this repository)
 *     §3 Lightning 偵測與配件識別、§8 插拔
 *
 * 標記：[O] = 規格文件標示為反組譯或資料直接看到；[I] = 推論。
 * 程式註解裡標 [I] 的行為一律寫「推論」。本檔不含任何 Apple 程式碼或二進位資料。
 */
#ifndef TRISTAR_H
#define TRISTAR_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ---- 暫存器位址（lightning-p0-registers.md §1.2）[O] --------------------- */

#define TS_REG_LANE_MUX     0x01u /* R/W lane mux */
#define TS_REG_LANE_RESET   0x02u /* W   lane 重設序列中寫 0，用途不明 */
#define TS_REG_ID_CTRL      0x05u /* W   ID 控制 */
#define TS_REG_ID_STATE     0x06u /* R   bit1:0 = 開機時的 ID 狀態 */
#define TS_REG_ID_BUSY      0x0Bu /* R   bit0 = ID 匯流排忙 */
#define TS_REG_CONDET       0x0Cu /* R   連接狀態 */
#define TS_REG_IRQ          0x0Du /* R   中斷狀態 */
#define TS_REG_ID_BUF_BASE  0x20u /* ID TX/RX buffer 起點 */
#define TS_REG_ID_BUF_LAST  0x3Fu /* ID TX/RX buffer 終點 */
#define TS_REG_ID_START     0x40u /* W   ID 啟動 */
#define TS_REG_ID_LEN       0x41u /* R/W bits5:1 = 回應長度 */
#define TS_ID_BUF_LEN       32u   /* 0x20..0x3F 共 32 bytes */

/* ---- reg 0x01 lane mux 欄位（§1.2）[O] ---------------------------------- */

/* 低 nibble = A 路：bit3 啟用、bit2:0 功能；高 nibble = B 路：bit7 啟用、bit6:4 功能 */
#define TS_LANE_A_EN        0x08u
#define TS_LANE_A_FUNC      0x07u
#define TS_LANE_B_EN        0x80u
#define TS_LANE_B_FUNC      0x70u
/* 功能 3 = MikeyBus（§1.3，標 [I] 高信心） */
#define TS_LANE_FUNC_MIKEYBUS 3u
/* reg 0x01 = 0x0b：A 路功能 3 啟用、B 路關（§1.2）[O] */
#define TS_LANE_EARPODS     0x0bu

/* ---- reg 0x05 ID 控制寫入值（§1.2）[O] ---------------------------------- */

#define TS_ID_CTRL_REID      2u /* 硬體 re-ID */
#define TS_ID_CTRL_TERMINATE 4u /* 終止進行中的 ID 交易（配合 reg 0x41 = 1）；語義 [I] */

/* ---- reg 0x0C 連接狀態位元（§1.2）[O] ----------------------------------- */

#define TS_CONDET_PLUGGED   0x04u /* bit2：0 = 有配件插入（ts_condet() = !bit2） */
#define TS_CONDET_VBUS      0x03u /* bit2:0 == 3 = VBUS/USB 類來源（ts_vbus_present） */
#define TS_CONDET_ORIENT    0x40u /* bit6 = 插頭方向（type 解碼時選 A/B 路）；bit6 = 方向 [I] */

/* ---- reg 0x0D 中斷狀態位元（§1.2）[O]；各位元名稱 [I] -------------------- */

#define TS_IRQ_PLUG_CHANGE  0x01u /* bit0 = 插拔/VBUS 變化 */
#define TS_IRQ_OTHER        0x04u /* bit2 = 另一事件（用途不明） */
#define TS_IRQ_ID_DATA      0x08u /* bit3 = ID 回應資料已到 */
#define TS_IRQ_ID_DONE      0x10u /* bit4 = ID 交易完成 */
#define TS_IRQ_ID_ERROR     0x20u /* bit5 = ID 交易錯誤/逾時 */
#define TS_IRQ_ID_ALL       0x38u /* bit3|bit4|bit5 */

/* ---- reg 0x41 回應長度欄位（§1.2）[O] ----------------------------------- */

#define TS_ID_LEN_SHIFT     1u    /* bits5:1 */
#define TS_ID_LEN_FIELD     0x1Fu /* bits5:1 取出後的 5-bit 值 */
#define TS_ID_LEN_MASK      0x3Eu /* bits5:1 在位元組中的位置 */

/* ---- ID 流程常數（§1.2、§1.3）[O] --------------------------------------- */

#define TS_ID_CMD_REQUEST   0x74u /* Apple 標準 ID 請求 */
#define TS_ID_CMD_RESPONSE  0x75u /* 回應命令位元組 */
#define TS_ID_RESP_LEN      6u    /* 回應資料長度 6（reg 0x41 寫 0x0c） */
#define TS_ID_CMD_POWER     0x70u /* 配件電源命令（reg 0x41 寫 0 = 不期待回應） */

/* ---- 錯誤碼 -------------------------------------------------------------- */

typedef enum {
    TS_OK              =  0,
    TS_ERR_INVALID_ARG = -1, /* s 或 buf 為 NULL */
    TS_ERR_EMPTY       = -2  /* n == 0：寫入沒有位址 byte、讀取沒有任何 byte */
} ts_err_t;

/* ---- 型別 ---------------------------------------------------------------- */

typedef enum {
    TS_LANE_A = 0, /* reg 0x01 低 nibble */
    TS_LANE_B = 1  /* reg 0x01 高 nibble */
} ts_lane;

typedef enum {
    TS_ACC_NONE    = 0, /* 沒插配件 */
    TS_ACC_EARPODS = 1, /* Lightning EarPods（MikeyBus 類，type 1） */
    TS_ACC_VBUS    = 2  /* VBUS / USB 類來源（reg 0x0C bit2:0 == 3） */
} ts_accessory;

/*
 * 模型全部狀態。呼叫端自行配置；沒有任何全域可變狀態，也沒有 malloc。
 * 欄位對應：
 *   acc         目前插入的配件
 *   ptr         目前位址指標（寫入的第 1 byte 設定，讀寫自動遞增）
 *   irq         reg 0x0D 中斷狀態（讀即清，推論 [I]）
 *   orientation reg 0x0C bit6（0 = A 路，1 = B 路；推論 [I]）
 *   expect_len  reg 0x41 寫入的期望回應長度 bits5:1
 *   rx_len      reg 0x41 讀回的實際回應長度 bits5:1
 *   idbuf       reg 0x20..0x3F 的 TX/RX 共用 buffer
 *   regs        寫入值影像；未定義暫存器只存不動作（讀回一律 0）
 */
typedef struct {
    ts_accessory acc;
    uint8_t      ptr;
    uint8_t      irq;
    uint8_t      orientation;
    uint8_t      expect_len;
    uint8_t      rx_len;
    uint8_t      idbuf[TS_ID_BUF_LEN];
    uint8_t      regs[256];
} ts_state;

/* ---- API ---------------------------------------------------------------- */

/* 清空狀態：沒插配件、位址指標 0、無中斷、方向 0。s == NULL 時不做事。 */
void ts_init(ts_state *s);

/*
 * I2C 寫入（§1.1）[O]：buf[0] 是暫存器位址，buf[1..n-1] 依序寫入並自動遞增。
 * n == 1 只設定位址指標（規格的讀取前置步驟）。
 * 回傳 TS_OK / TS_ERR_INVALID_ARG / TS_ERR_EMPTY。
 * 位址指標最後停在「最後寫入位址的下一個」；0xFF 之後繞回 0x00（推論 [I]）。
 */
int ts_i2c_write(ts_state *s, const uint8_t *buf, size_t n);

/*
 * I2C 讀取（§1.1）[O]：從上次設定的位址讀 n bytes，位址自動遞增。
 * 回傳 TS_OK / TS_ERR_INVALID_ARG / TS_ERR_EMPTY。
 * 讀 reg 0x0D 會把中斷狀態清掉（讀即清，推論 [I]）。
 */
int ts_i2c_read(ts_state *s, uint8_t *buf, size_t n);

/*
 * 讀改寫（§1.1）[O]：讀 reg 1 byte → (old & ~mask) | (val & mask) → 寫回。
 * 實作成三個 I2C 操作：寫位址、讀 1 byte、寫 {reg, 新值}。
 */
int ts_rmw(ts_state *s, uint8_t reg, uint8_t mask, uint8_t val);

/* 插入配件：設定連接狀態並立起 reg 0x0D bit0（§1.2、§1.3）[O]。 */
void ts_plug(ts_state *s, ts_accessory kind);

/* 拔除配件：清連接狀態並立起 reg 0x0D bit0（§1.2）[O]。 */
void ts_unplug(ts_state *s);

/*
 * 中斷線狀態：1 = 成立，0 = 不成立。
 * 對應規格 §1.4 的路徑 TriStar INT → PMU IRQ reg 4 bit2 → SoC GPIO 0x56 [O]；
 * 推論 [I]：模型只算 TriStar 這一端，PMU 端的遮罩（PMU reg 0x0D bit2）不在本模型內。
 */
int ts_irq_pending(const ts_state *s);

/*
 * reg 0x01 單一路的編碼（§1.2）[O]：把 cur 裡指定那一半換成 enable/func，
 * 另一半不動。func 只取低 3 bit。enable != 0 才設啟用位元。
 */
uint8_t ts_lane_pack(uint8_t cur, ts_lane lane, int enable, unsigned func);

/* reg 0x01 單一路的解碼（§1.2）[O]。enable / func 可為 NULL。 */
void ts_lane_unpack(uint8_t v, ts_lane lane, int *enable, unsigned *func);

/*
 * 設定 reg 0x0C bit6（插頭方向）。0 = A 路（預設），非 0 = B 路。
 * 規格只說 bit6 是方向（§1.2，bit6 = 方向 [I]），沒有給觸發方式；
 * 推論 [I]：模型提供這個 setter，讓驅動測試能覆蓋 A/B 兩路。
 */
void ts_set_orientation(ts_state *s, int reversed);

#ifdef __cplusplus
}
#endif

#endif /* TRISTAR_H */
