/*
 * tristar.c - TriStar I2C 暫存器行為模型。
 *
 * 規格出處見 tristar.h 檔頭。標記：[O] = 規格直接看到；[I] = 推論，
 * 標 [I] 的行為在註解裡一律寫「推論」。
 * 零 malloc、無可變全域狀態（配件表是 static const）。
 */
#include "tristar.h"

#include <string.h>

/* ---- 配件 ID 回應表 ------------------------------------------------------ */

typedef struct {
    uint8_t responds; /* 1 = 配件會回 ID 回應 */
    uint8_t cmd;      /* 回應命令位元組 */
    uint8_t len;      /* 回應資料長度 n */
    uint8_t data[6];  /* 回應資料 b0..b5 */
} ts_acc_profile;

/* static const：不是可變全域狀態。 */
static const ts_acc_profile ts_profiles[] = {
    /* TS_ACC_NONE：沒插配件，不會有回應。 */
    { 0u, 0x00u, 0u, { 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u } },
    /*
     * TS_ACC_EARPODS：[O] 回應命令 0x75、資料長度 6（§1.2、§1.3）。
     * b0 = 0x04：[O] §1.3 的 type 解碼 idx = b0[4:3]<<2 | b0[2]<<1 | (b0[1:0] != 0)，
     * 0x04 → idx 2 → type 1 → 方向 0 時 lane A = 3，與 EarPods 的 reg 0x01 = 0x0b 一致。
     * 推論 [I]：b1..b5 規格沒有給值，填 0。
     */
    { 1u, TS_ID_CMD_RESPONSE, TS_ID_RESP_LEN,
      { 0x04u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u } },
    /* TS_ACC_VBUS：推論 [I] 規格沒有給 VBUS/USB 來源的 ID 回應 → 不回應。 */
    { 0u, 0x00u, 0u, { 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u } }
};

static const ts_acc_profile *ts_profile(ts_accessory acc)
{
    switch (acc) {
    case TS_ACC_EARPODS:
        return &ts_profiles[1];
    case TS_ACC_VBUS:
        return &ts_profiles[2];
    case TS_ACC_NONE:
    default:
        return &ts_profiles[0];
    }
}

/* ---- 內部工具 ------------------------------------------------------------ */

/*
 * 暫存器位址自動遞增（§1.1）[O]；0xFF 之後繞回 0x00（推論 [I]）。
 * tests/mutate.sh 的變異 (a) 會把這裡改成不遞增。
 */
static uint8_t ts_next_reg(uint8_t reg)
{
    return (uint8_t)(reg + 1u);
}

/*
 * reg 0x01 兩半的欄位位置（§1.2）[O]：A 路在低 nibble、B 路在高 nibble。
 * tests/mutate.sh 的變異 (b) 會把這裡的兩半對調。
 */
static void ts_lane_fields(ts_lane lane, uint8_t *en_bit, uint8_t *func_mask,
                           unsigned *shift)
{
    if (lane == TS_LANE_B) {
        *en_bit = TS_LANE_B_EN;
        *func_mask = TS_LANE_B_FUNC;
        *shift = 4u;
    } else {
        *en_bit = TS_LANE_A_EN;
        *func_mask = TS_LANE_A_FUNC;
        *shift = 0u;
    }
}

/*
 * reg 0x0C 連接狀態（§1.2）[O]：
 *   bit2 = 0 表示有配件插入；bit2:0 == 3 表示 VBUS/USB 類來源；bit6 = 插頭方向。
 * 推論 [I]：bit2 = 1（沒插）時 bit1:0 填 0 → 0x04；有配件但不是 VBUS 時 bit1:0 填 0 → 0x00。
 */
static uint8_t ts_condet_value(const ts_state *s)
{
    uint8_t v;

    switch (s->acc) {
    case TS_ACC_EARPODS:
        v = 0x00u;
        break;
    case TS_ACC_VBUS:
        v = TS_CONDET_VBUS;
        break;
    case TS_ACC_NONE:
    default:
        v = TS_CONDET_PLUGGED;
        break;
    }
    if (s->orientation != 0u)
        v |= TS_CONDET_ORIENT;
    return v;
}

/*
 * 把配件回應寫進 reg 0x20..0x3F 的共用 buffer（§1.2、§4 偽碼）[O]：
 * 長度 n 的回應放在 0x3F-n..0x3F、倒序，回應命令位元組在最後讀到的位置（0x3F）。
 * 也就是位址 0x3F-n+i 存 data[n-1-i]，原廠讀出後反轉。
 */
static void ts_rx_store(ts_state *s, const ts_acc_profile *p)
{
    unsigned n = p->len;
    unsigned i;

    s->idbuf[TS_ID_BUF_LEN - 1u] = p->cmd;
    for (i = 0u; i < n; ++i)
        s->idbuf[TS_ID_BUF_LEN - 1u - n + i] = p->data[n - 1u - i];
}

/*
 * 跑一次 ID 交易並把結果寫進狀態。
 * honor_expect != 0：遵守 reg 0x41 寫入的期望長度（寫 0x40 啟動的交易）。
 * honor_expect == 0：硬體 re-ID（reg 0x05 = 2），推論 [I] 不看期望長度。
 *
 * 推論 [I]：模型沒有時間軸，交易在呼叫內完成。
 * 推論 [I]：每次交易開始先清掉上一筆 ID 結果與 ID 相關中斷 bit（bit3/bit4/bit5），
 *          插拔 bit0 與 bit2 不動。
 * 推論 [I]：模型不檢查 TX buffer 的命令位元組與長度，配件回應只取決於插入的配件。
 */
static void ts_id_run(ts_state *s, int honor_expect)
{
    const ts_acc_profile *p = ts_profile(s->acc);

    s->irq &= (uint8_t)~TS_IRQ_ID_ALL;
    s->rx_len = 0u;

    if (p->responds == 0u) {
        /*
         * [O] §1.3：ID 交易的前提是 condet 成立，否則回錯。
         * 推論 [I]：沒插配件、或配件沒有 ID 回應（VBUS 來源）→ 只有 bit5。
         */
        s->irq |= TS_IRQ_ID_ERROR;
        return;
    }

    if (honor_expect != 0 && s->expect_len == 0u) {
        /*
         * [O] reg 0x41 寫 0 = 不期待回應（ID 命令 0x70）。
         * 推論 [I]：交易完成但沒有回應資料 → 只有 bit4。
         */
        s->irq |= TS_IRQ_ID_DONE;
        return;
    }

    if (p->len == 0u || p->len > TS_ID_BUF_LEN - 1u) {
        /* 推論 [I]：回應必須放得進 0x20..0x3F（0x3F-n >= 0x20），否則視為錯誤。 */
        s->irq |= TS_IRQ_ID_ERROR;
        return;
    }

    ts_rx_store(s, p);
    s->rx_len = p->len;
    /* [O] §1.2 bit3 = ID 回應資料已到、bit4 = ID 交易完成。 */
    s->irq |= (uint8_t)(TS_IRQ_ID_DATA | TS_IRQ_ID_DONE);
}

/* reg 0x05 寫 2 = 硬體 re-ID（§1.2）[O]。推論 [I]：由 TriStar 自己對配件做一次 ID。 */
static void ts_reid(ts_state *s)
{
    ts_id_run(s, 0);
}

static void ts_write_reg(ts_state *s, uint8_t reg, uint8_t v)
{
    /* 預設只存不動作：工單規定規格沒寫的暫存器寫入只存不動作。 */
    s->regs[reg] = v;

    switch (reg) {
    case TS_REG_LANE_MUX:
        /* [O] R/W 純儲存：兩半的編碼由呼叫端用 ts_lane_pack / ts_lane_unpack 處理。 */
        break;

    case TS_REG_LANE_RESET:
        /* [O] lane 重設序列中寫 0，用途不明；推論 [I]：只存不動作。 */
        break;

    case TS_REG_ID_CTRL:
        if (v == TS_ID_CTRL_REID)
            ts_reid(s);
        /*
         * [O] 寫 4 = 終止進行中的 ID 交易（配合 reg 0x41 = 1），語義 [I]。
         * 推論 [I]：模型沒有進行中的交易（交易在寫 0x40 的同一呼叫內完成），寫 4 只存不動作。
         * [O] 另有一處寫入任意值、非 0 時等 18 ms；推論 [I]：等待是驅動端行為，模型不模擬時間。
         */
        break;

    case TS_REG_ID_STATE:
    case TS_REG_ID_BUSY:
    case TS_REG_CONDET:
        /* [O] 這三個暫存器規格只定義讀取；推論 [I]：寫入只存不動作。 */
        break;

    case TS_REG_IRQ:
        /* [O] 原廠只讀不寫；推論 [I]：寫入不改變中斷狀態。 */
        break;

    case TS_REG_ID_START:
        /*
         * [O] 寫 2n-1（n = TX bytes 數）開始交易。
         * 推論 [I]：只接受奇數（2n-1 一定是奇數）；偶數與 0 不啟動交易、不產生中斷。
         */
        if ((v & 1u) != 0u)
            ts_id_run(s, 1);
        break;

    case TS_REG_ID_LEN:
        /* [O] 寫：bits5:1 = 期望的回應長度。 */
        s->expect_len = (uint8_t)((v >> TS_ID_LEN_SHIFT) & TS_ID_LEN_FIELD);
        break;

    default:
        if (reg >= TS_REG_ID_BUF_BASE && reg <= TS_REG_ID_BUF_LAST) {
            /* [O] ID TX buffer：命令位元組寫 0x20，資料依序寫 0x21、0x22…（與 RX 共用空間）。 */
            s->idbuf[reg - TS_REG_ID_BUF_BASE] = v;
        }
        break;
    }
}

static uint8_t ts_read_reg(ts_state *s, uint8_t reg)
{
    uint8_t v;

    switch (reg) {
    case TS_REG_LANE_MUX:
        /* [O] R/W。 */
        return s->regs[reg];

    case TS_REG_ID_STATE:
        /*
         * [O] bit1:0 = 開機時的 ID 狀態；語義 [I]。
         * 推論 [I]：模型沒有開機 ID 狀態來源，固定回 0
         *（規格：為 0 且 condet 成立時，開機流程主動送 ID 0x74）。
         */
        return 0x00u;

    case TS_REG_ID_BUSY:
        /*
         * [O] bit0 = ID 匯流排忙；「忙」為 [I]。
         * 推論 [I]：模型的交易在寫 0x40 的同一呼叫內完成，沒有進行中的交易 → 固定回 0。
         */
        return 0x00u;

    case TS_REG_CONDET:
        return ts_condet_value(s);

    case TS_REG_IRQ:
        v = s->irq;
        /* 推論 [I]：讀即清（規格 §5 未解問題 3）。tests/mutate.sh 的變異 (c) 改這裡。 */
        s->irq = 0u;
        return v;

    case TS_REG_ID_LEN:
        /* [O] 讀：bits5:1 = 實際收到的回應長度；推論 [I]：其他 bit 回 0。 */
        return (uint8_t)((s->rx_len << TS_ID_LEN_SHIFT) & TS_ID_LEN_MASK);

    default:
        if (reg >= TS_REG_ID_BUF_BASE && reg <= TS_REG_ID_BUF_LAST) {
            /* [O] ID RX buffer（與 TX 共用空間）。 */
            return s->idbuf[reg - TS_REG_ID_BUF_BASE];
        }
        /*
         * 工單：規格沒寫的暫存器一律讀回 0。
         * 推論 [I]：0x02 / 0x05 / 0x40 規格只定義寫入，讀取回 0。
         */
        return 0x00u;
    }
}

/* ---- 公開 API ------------------------------------------------------------ */

void ts_init(ts_state *s)
{
    if (s == NULL)
        return;
    memset(s, 0, sizeof *s);
    s->acc = TS_ACC_NONE;
    s->ptr = 0u;
    s->orientation = 0u; /* 推論 [I]：預設方向 0 = A 路。 */
}

int ts_i2c_write(ts_state *s, const uint8_t *buf, size_t n)
{
    size_t i;
    uint8_t reg;

    if (s == NULL || buf == NULL)
        return TS_ERR_INVALID_ARG;
    if (n == 0u)
        return TS_ERR_EMPTY;

    reg = buf[0];
    s->ptr = reg;
    for (i = 1u; i < n; ++i) {
        ts_write_reg(s, reg, buf[i]);
        reg = ts_next_reg(reg);
    }
    /* 推論 [I]：位址指標停在最後寫入位址的下一個。 */
    s->ptr = reg;
    return TS_OK;
}

int ts_i2c_read(ts_state *s, uint8_t *buf, size_t n)
{
    size_t i;
    uint8_t reg;

    if (s == NULL || buf == NULL)
        return TS_ERR_INVALID_ARG;
    if (n == 0u)
        return TS_ERR_EMPTY;

    reg = s->ptr;
    for (i = 0u; i < n; ++i) {
        buf[i] = ts_read_reg(s, reg);
        reg = ts_next_reg(reg);
    }
    s->ptr = reg;
    return TS_OK;
}

int ts_rmw(ts_state *s, uint8_t reg, uint8_t mask, uint8_t val)
{
    uint8_t addr = reg;
    uint8_t old = 0u;
    uint8_t w[2];
    int rc;

    if (s == NULL)
        return TS_ERR_INVALID_ARG;

    rc = ts_i2c_write(s, &addr, 1u);
    if (rc != TS_OK)
        return rc;
    rc = ts_i2c_read(s, &old, 1u);
    if (rc != TS_OK)
        return rc;

    w[0] = reg;
    w[1] = (uint8_t)((old & (uint8_t)~mask) | (val & mask));
    return ts_i2c_write(s, w, 2u);
}

void ts_plug(ts_state *s, ts_accessory kind)
{
    if (s == NULL)
        return;

    /* 推論 [I]：沒給的配件種類視同沒插；TS_ACC_NONE 等同拔除。 */
    if (kind != TS_ACC_EARPODS && kind != TS_ACC_VBUS) {
        ts_unplug(s);
        return;
    }
    /* 推論 [I]：狀態沒變就沒有插拔變化，不立 bit0。 */
    if (s->acc == kind)
        return;

    s->acc = kind;
    /* [O] §1.2 reg 0x0D bit0 = 插拔/VBUS 變化。 */
    s->irq |= TS_IRQ_PLUG_CHANGE;
}

void ts_unplug(ts_state *s)
{
    if (s == NULL)
        return;
    /* 推論 [I]：本來就沒插就沒有插拔變化，不立 bit0。 */
    if (s->acc == TS_ACC_NONE)
        return;

    s->acc = TS_ACC_NONE;
    /* [O] §1.2 reg 0x0D bit0 = 插拔/VBUS 變化。 */
    s->irq |= TS_IRQ_PLUG_CHANGE;
}

int ts_irq_pending(const ts_state *s)
{
    if (s == NULL)
        return 0;
    /*
     * [O] §1.4：TriStar INT → PMU IRQ 狀態 reg 4 bit2 → SoC GPIO 0x56。
     * 推論 [I]：模型只算 TriStar 這一端，reg 0x0D 有未讀的位元就代表中斷線成立。
     */
    return s->irq != 0u ? 1 : 0;
}

uint8_t ts_lane_pack(uint8_t cur, ts_lane lane, int enable, unsigned func)
{
    uint8_t en_bit;
    uint8_t func_mask;
    unsigned shift;
    uint8_t v;

    ts_lane_fields(lane, &en_bit, &func_mask, &shift);

    v = (uint8_t)(cur & (uint8_t)~(en_bit | func_mask));
    if (enable != 0)
        v |= en_bit;
    v |= (uint8_t)(((func & 0x7u) << shift) & func_mask);
    return v;
}

void ts_lane_unpack(uint8_t v, ts_lane lane, int *enable, unsigned *func)
{
    uint8_t en_bit;
    uint8_t func_mask;
    unsigned shift;

    ts_lane_fields(lane, &en_bit, &func_mask, &shift);

    if (enable != NULL)
        *enable = (v & en_bit) != 0u ? 1 : 0;
    if (func != NULL)
        *func = (unsigned)(v & func_mask) >> shift;
}

void ts_set_orientation(ts_state *s, int reversed)
{
    if (s == NULL)
        return;
    s->orientation = reversed != 0 ? 1u : 0u;
}
