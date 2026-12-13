/*
 * test_reid.c - 工單測試 5：re-ID（reg 0x05 = 2）之後的行為。
 * 規格有的部分（§1.2 寫 2 = 硬體 re-ID、§1.3 回應不是 0x75/長度 6 就 re-ID）照規格；
 * 規格未定的部分（交易如何完成、清不清舊結果、0x05 = 4 與任意值）寫成推論並在這裡測。
 */
#include "tristar.h"

#include <stdio.h>

static int g_pass = 0;
static int g_fail = 0;

static void check_src(const char *name, int cond, const char *src)
{
    if (cond) {
        g_pass++;
        printf("  PASS: %s  [%s]\n", name, src);
    } else {
        g_fail++;
        printf("  FAIL: %s  [%s]\n", name, src);
    }
}

static void check_val(const char *name, unsigned got, unsigned want, const char *src)
{
    if (got == want) {
        g_pass++;
        printf("  PASS: %s = 0x%02x  [%s]\n", name, got, src);
    } else {
        g_fail++;
        printf("  FAIL: %s = 0x%02x (expected 0x%02x)  [%s]\n", name, got, want, src);
    }
}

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
    uint8_t addr;
    uint8_t raw[7];
    static const uint8_t tx74[4] = { 0x20u, 0x74u, 0x00u, 0x01u };

    /* ---- re-ID 成功路徑 ------------------------------------------------- */
    ts_init(&s);
    ts_plug(&s, TS_ACC_EARPODS);
    (void)rd1(&s, TS_REG_IRQ);
    wr1(&s, TS_REG_LANE_MUX, TS_LANE_EARPODS);
    check_src("寫 TX = 74 00 01", ts_i2c_write(&s, tx74, 4u) == TS_OK, "§1.2");
    wr1(&s, TS_REG_ID_LEN, 0x0cu);
    wr1(&s, TS_REG_ID_START, 0x05u);
    check_val("第一次 ID 的 reg 0x0D", rd1(&s, TS_REG_IRQ), 0x18u,
              "§1.2 bit3 + bit4");

    wr1(&s, TS_REG_ID_CTRL, TS_ID_CTRL_REID);
    check_src("寫 reg 0x05 = 2 後中斷線成立", ts_irq_pending(&s) == 1,
              "§1.2 寫 2 = 硬體 re-ID（ts_reid）");
    check_val("re-ID 後 reg 0x0D", rd1(&s, TS_REG_IRQ), 0x18u,
              "§1.2 bit3 + bit4；交易在寫入的同一呼叫內完成 [I]");
    check_val("re-ID 後 reg 0x41", rd1(&s, TS_REG_ID_LEN), 0x0cu,
              "§1.2 讀 bits5:1 = 6");
    addr = 0x39u;
    check_src("設定位址 0x39", ts_i2c_write(&s, &addr, 1u) == TS_OK, "§1.2 0x3F-n");
    check_src("從 0x39 讀 7 bytes", ts_i2c_read(&s, raw, 7u) == TS_OK, "§1.1");
    check_val("re-ID 回應命令（0x3F）", raw[6], 0x75u,
              "§1.2 命令位元組在最後讀到的位置");
    check_val("re-ID 回應 data[0]（0x3E）", raw[5], 0x04u, "§1.2 倒序");
    check_val("re-ID 不改 lane", rd1(&s, TS_REG_LANE_MUX), 0x0bu,
              "§1.2 lane 由驅動寫入，模型不動");
    check_val("re-ID 不動 TX buffer", rd1(&s, 0x20u), 0x74u,
              "§1.2 TX/RX 共用空間");

    /* ---- re-ID 不看 reg 0x41 的期望長度 [I] ----------------------------- */
    ts_init(&s);
    ts_plug(&s, TS_ACC_EARPODS);
    (void)rd1(&s, TS_REG_IRQ);
    wr1(&s, TS_REG_ID_LEN, 0x00u);
    wr1(&s, TS_REG_ID_CTRL, TS_ID_CTRL_REID);
    check_val("reg 0x41 寫 0 後 re-ID 的 reg 0x0D", rd1(&s, TS_REG_IRQ), 0x18u,
              "硬體 re-ID 不看期望長度 [I]");
    check_val("reg 0x41 讀回", rd1(&s, TS_REG_ID_LEN), 0x0cu, "§1.2 實際回應長度 6");

    /* ---- re-ID 會清掉上一筆 ID 中斷 bit [I] ----------------------------- */
    ts_init(&s);
    ts_plug(&s, TS_ACC_EARPODS);
    check_src("寫 TX = 74 00 01", ts_i2c_write(&s, tx74, 4u) == TS_OK, "§1.2");
    wr1(&s, TS_REG_ID_LEN, 0x0cu);
    wr1(&s, TS_REG_ID_START, 0x05u); /* 不讀 reg 0x0D，bit3/bit4 還在 */
    ts_unplug(&s);                   /* bit0 立起來 */
    wr1(&s, TS_REG_ID_CTRL, TS_ID_CTRL_REID);
    check_val("拔除後 re-ID 的 reg 0x0D", rd1(&s, TS_REG_IRQ), 0x21u,
              "bit0 插拔保留、舊的 bit3/bit4 清掉、沒配件 → bit5 [I]");

    /* ---- 沒插配件時 re-ID [I] ------------------------------------------- */
    ts_init(&s);
    wr1(&s, TS_REG_ID_CTRL, TS_ID_CTRL_REID);
    check_val("沒插配件 re-ID 的 reg 0x0D", rd1(&s, TS_REG_IRQ), 0x20u,
              "§1.3 condet 不成立回錯 → bit5 [I]");
    check_val("沒插配件 re-ID 的 reg 0x41", rd1(&s, TS_REG_ID_LEN), 0x00u,
              "§1.2 實際回應長度 0");

    /* ---- reg 0x05 = 4（終止）與任意值：只存不動作 [O 寫入值 / I 行為] ---- */
    ts_init(&s);
    ts_plug(&s, TS_ACC_EARPODS);
    (void)rd1(&s, TS_REG_IRQ);
    check_src("寫 TX = 74 00 01", ts_i2c_write(&s, tx74, 4u) == TS_OK, "§1.2");
    wr1(&s, TS_REG_ID_LEN, 0x0cu);
    wr1(&s, TS_REG_ID_START, 0x05u);
    check_val("ID 交易 reg 0x0D", rd1(&s, TS_REG_IRQ), 0x18u, "§1.2 bit3 + bit4");
    wr1(&s, TS_REG_ID_CTRL, TS_ID_CTRL_TERMINATE);
    check_src("寫 reg 0x05 = 4 不產生中斷", ts_irq_pending(&s) == 0,
              "§1.2 寫 4 = 終止進行中的 ID 交易；模型沒有進行中的交易 [I]");
    check_val("寫 reg 0x05 = 4 後 reg 0x41", rd1(&s, TS_REG_ID_LEN), 0x0cu,
              "ID 結果不被清除 [I]");
    wr1(&s, TS_REG_ID_CTRL, 0x01u);
    check_src("寫 reg 0x05 = 1 不產生中斷", ts_irq_pending(&s) == 0,
              "§1.2 另有一處寫入任意值、非 0 時等 18 ms；模型不模擬時間 [I]");
    check_val("reg 0x05 讀回", rd1(&s, TS_REG_ID_CTRL), 0x00u,
              "§1.2 只定義寫入；讀回 0 [I]");
    addr = 0x39u;
    check_src("設定位址 0x39", ts_i2c_write(&s, &addr, 1u) == TS_OK, "§1.2");
    check_src("從 0x39 讀 7 bytes", ts_i2c_read(&s, raw, 7u) == TS_OK, "§1.1");
    check_val("寫 reg 0x05 後回應命令仍在", raw[6], 0x75u, "§1.2");

    printf("PASS=%d FAIL=%d\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
