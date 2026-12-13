/*
 * test_regs.c - 規格表（lightning-p0-registers.md §1.2）每個 [O] 暫存器各至少一項讀寫測試，
 * 以及工單規定的「規格沒寫的暫存器一律讀回 0、寫入只存不動作」。
 */
#include "tristar.h"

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

static void check_eq(const char *name, unsigned got, unsigned want)
{
    if (got == want) {
        g_pass++;
        printf("  PASS: %s = 0x%02x\n", name, got);
    } else {
        g_fail++;
        printf("  FAIL: %s = 0x%02x (expected 0x%02x)\n", name, got, want);
    }
}

/* 規格 §1.1 的單 byte 讀：先寫 1 byte 位址，再讀 1 byte */
/* 輔助 I2C 操作的回傳值：成功不印、不計入 PASS；失敗才印並計入 FAIL */
static void check_op(const char *name, int cond)
{
    if (!cond) {
        printf("  FAIL: %s\n", name);
        g_fail++;
    }
}

static unsigned rd1(ts_state *s, uint8_t reg)
{
    uint8_t addr = reg;
    uint8_t v = 0u;

    check_op("設定位址", ts_i2c_write(s, &addr, 1u) == TS_OK);
    check_op("讀 1 byte", ts_i2c_read(s, &v, 1u) == TS_OK);
    return v;
}

/* 規格 §1.1 的寫：2 bytes {reg, val} */
static void wr1(ts_state *s, uint8_t reg, uint8_t val)
{
    uint8_t b[2];

    b[0] = reg;
    b[1] = val;
    check_op("寫 {reg, val}", ts_i2c_write(s, b, 2u) == TS_OK);
}

int main(void)
{
    ts_state s;
    uint8_t buf[TS_ID_BUF_LEN];
    uint8_t w[TS_ID_BUF_LEN + 1u];
    uint8_t r[TS_ID_BUF_LEN];
    uint8_t addr;
    unsigned i;
    int all_zero = 1;

    ts_init(&s);

    /* reg 0x01 lane mux [O]：R/W 純儲存 */
    wr1(&s, TS_REG_LANE_MUX, 0x0bu);
    check_eq("reg 0x01 寫 0x0b 後讀回", rd1(&s, TS_REG_LANE_MUX), 0x0bu);
    wr1(&s, TS_REG_LANE_MUX, 0x00u);
    check_eq("reg 0x01 寫 0x00 後讀回", rd1(&s, TS_REG_LANE_MUX), 0x00u);
    wr1(&s, TS_REG_LANE_MUX, 0xa7u);
    check_eq("reg 0x01 寫 0xa7 後讀回", rd1(&s, TS_REG_LANE_MUX), 0xa7u);
    wr1(&s, TS_REG_LANE_MUX, 0x00u);

    /* reg 0x02 [O] 只定義寫入（lane 重設序列中寫 0）；讀回 0 [I] */
    wr1(&s, TS_REG_LANE_RESET, 0x00u);
    check_eq("reg 0x02 寫 0 後讀回", rd1(&s, TS_REG_LANE_RESET), 0x00u);
    wr1(&s, TS_REG_LANE_RESET, 0x5au);
    check_eq("reg 0x02 寫 0x5a 後讀回（只存不動作）", rd1(&s, TS_REG_LANE_RESET), 0x00u);
    check_eq("reg 0x02 寫入不影響 reg 0x01", rd1(&s, TS_REG_LANE_MUX), 0x00u);

    /* reg 0x05 [O] ID 控制：寫 4 = 終止，模型沒有進行中的交易 → 只存不動作 [I] */
    wr1(&s, TS_REG_ID_CTRL, TS_ID_CTRL_TERMINATE);
    check_eq("reg 0x05 寫 4 後讀回", rd1(&s, TS_REG_ID_CTRL), 0x00u);
    check(ts_irq_pending(&s) == 0, "reg 0x05 寫 4 不產生中斷");

    /* reg 0x06 [O] 開機 ID 狀態 bit1:0：模型固定 0 [I] */
    check_eq("reg 0x06 讀回", rd1(&s, TS_REG_ID_STATE), 0x00u);

    /* reg 0x0B [O] ID 匯流排忙 bit0：模型固定 0 [I] */
    check_eq("reg 0x0B 讀回", rd1(&s, TS_REG_ID_BUSY), 0x00u);

    /* reg 0x0C [O] 連接狀態 */
    check_eq("reg 0x0C 未插入", rd1(&s, TS_REG_CONDET), 0x04u);
    ts_plug(&s, TS_ACC_EARPODS);
    check_eq("reg 0x0C 插入 EarPods", rd1(&s, TS_REG_CONDET), 0x00u);
    ts_unplug(&s);
    ts_plug(&s, TS_ACC_VBUS);
    check_eq("reg 0x0C VBUS 來源（bit2:0 == 3）", rd1(&s, TS_REG_CONDET), 0x03u);
    ts_set_orientation(&s, 1);
    check_eq("reg 0x0C 方向 bit6 = 1", rd1(&s, TS_REG_CONDET), 0x43u);
    ts_set_orientation(&s, 0);
    ts_unplug(&s);
    check_eq("reg 0x0C 拔除後", rd1(&s, TS_REG_CONDET), 0x04u);

    /* reg 0x0D [O] 中斷狀態：插拔 bit0、讀即清 [I] */
    ts_plug(&s, TS_ACC_EARPODS);
    check_eq("reg 0x0D 插入後", rd1(&s, TS_REG_IRQ), 0x01u);
    check_eq("reg 0x0D 讀過後再讀（讀即清）", rd1(&s, TS_REG_IRQ), 0x00u);
    ts_unplug(&s);
    (void)rd1(&s, TS_REG_IRQ);

    /* reg 0x0D 寫入不改變中斷狀態（原廠只讀不寫）[O] */
    ts_plug(&s, TS_ACC_EARPODS);
    wr1(&s, TS_REG_IRQ, 0x00u);
    check_eq("reg 0x0D 寫 0 後讀回仍是插拔 bit0", rd1(&s, TS_REG_IRQ), 0x01u);
    ts_unplug(&s);
    (void)rd1(&s, TS_REG_IRQ);

    /* reg 0x20..0x3F [O] ID buffer：寫滿 32 bytes 後讀回同一塊（TX/RX 共用空間） */
    for (i = 0u; i < TS_ID_BUF_LEN; ++i)
        buf[i] = (uint8_t)(0x40u + i);
    w[0] = TS_REG_ID_BUF_BASE;
    memcpy(&w[1], buf, TS_ID_BUF_LEN);
    check(ts_i2c_write(&s, w, sizeof w) == TS_OK, "一次寫滿 0x20..0x3F");
    addr = TS_REG_ID_BUF_BASE;
    memset(r, 0, sizeof r);
    check(ts_i2c_write(&s, &addr, 1u) == TS_OK, "設定位址 0x20");
    check(ts_i2c_read(&s, r, sizeof r) == TS_OK, "從 0x20 讀 32 bytes");
    check(memcmp(r, buf, sizeof buf) == 0, "0x20..0x3F 讀回寫入值（共用 buffer）");

    /* reg 0x40 [O] ID 啟動：偶數 / 0 不啟動交易 [I] */
    wr1(&s, TS_REG_ID_START, 0x00u);
    check(ts_irq_pending(&s) == 0, "reg 0x40 寫 0 不啟動交易");
    wr1(&s, TS_REG_ID_START, 0x04u);
    check(ts_irq_pending(&s) == 0, "reg 0x40 寫偶數 4 不啟動交易");
    check_eq("reg 0x40 讀回", rd1(&s, TS_REG_ID_START), 0x00u);

    /* reg 0x41 [O] R/W：寫入期望長度 bits5:1；交易前讀回實際長度 0 */
    wr1(&s, TS_REG_ID_LEN, 0x0cu);
    check_eq("reg 0x41 寫 0x0c 後、交易前讀回", rd1(&s, TS_REG_ID_LEN), 0x00u);

    /* 工單：規格沒寫的暫存器一律讀回 0、寫入只存不動作 */
    {
        static const uint8_t undef[] = {
            0x00u, 0x03u, 0x04u, 0x07u, 0x08u, 0x09u, 0x0Au, 0x0Eu,
            0x10u, 0x1Fu, 0x42u, 0x7Fu, 0xFEu, 0xFFu
        };
        unsigned k;

        for (k = 0u; k < sizeof undef; ++k) {
            wr1(&s, undef[k], 0xa5u);
            if (rd1(&s, undef[k]) != 0x00u)
                all_zero = 0;
        }
        check(all_zero, "未定義暫存器寫 0xa5 後讀回 0");
    }
    check(ts_irq_pending(&s) == 0, "未定義暫存器寫入不產生中斷");
    check_eq("未定義暫存器寫入不影響 reg 0x01", rd1(&s, TS_REG_LANE_MUX), 0x00u);

    /* 參數錯誤 */
    check(ts_i2c_write(NULL, buf, 1u) == TS_ERR_INVALID_ARG, "write(s=NULL) → TS_ERR_INVALID_ARG");
    check(ts_i2c_write(&s, NULL, 1u) == TS_ERR_INVALID_ARG, "write(buf=NULL) → TS_ERR_INVALID_ARG");
    check(ts_i2c_read(&s, NULL, 1u) == TS_ERR_INVALID_ARG, "read(buf=NULL) → TS_ERR_INVALID_ARG");
    check(ts_i2c_write(&s, buf, 0u) == TS_ERR_EMPTY, "write(n=0) → TS_ERR_EMPTY");
    check(ts_i2c_read(&s, buf, 0u) == TS_ERR_EMPTY, "read(n=0) → TS_ERR_EMPTY");

    printf("PASS=%d FAIL=%d\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
