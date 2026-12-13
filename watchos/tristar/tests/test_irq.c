/*
 * test_irq.c - 中斷線（ts_irq_pending）與 reg 0x0D 的讀即清（§1.2、§1.4）。
 * 變異 (c)「把中斷清除條件改掉」必須讓這裡失敗。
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
    uint8_t v;
    static const uint8_t tx74[4] = { 0x20u, 0x74u, 0x00u, 0x01u };

    ts_init(&s);
    check_src("初始沒有中斷", ts_irq_pending(&s) == 0, "ts_init 清空");

    /* 插入 → bit0 → 讀即清 */
    ts_plug(&s, TS_ACC_EARPODS);
    check_src("插入後中斷成立", ts_irq_pending(&s) == 1, "§1.2 reg 0x0D bit0");
    check_val("reg 0x0D", rd1(&s, TS_REG_IRQ), 0x01u, "§1.2 bit0");
    check_src("讀 reg 0x0D 後中斷釋放", ts_irq_pending(&s) == 0, "讀即清 [I]");
    check_val("再讀 reg 0x0D", rd1(&s, TS_REG_IRQ), 0x00u, "讀即清 [I]");

    /* 狀態沒變就沒有插拔變化 [I] */
    ts_plug(&s, TS_ACC_EARPODS);
    check_src("重複插入同一種配件不立中斷", ts_irq_pending(&s) == 0, "狀態沒變 [I]");
    ts_unplug(&s);
    check_src("拔除後中斷成立", ts_irq_pending(&s) == 1, "§1.2 bit0");
    check_val("reg 0x0D", rd1(&s, TS_REG_IRQ), 0x01u, "§1.2 bit0");
    ts_unplug(&s);
    check_src("沒插時再拔除不立中斷", ts_irq_pending(&s) == 0, "狀態沒變 [I]");

    /* VBUS 插入也是 bit0 */
    ts_plug(&s, TS_ACC_VBUS);
    check_val("VBUS 插入 reg 0x0D", rd1(&s, TS_REG_IRQ), 0x01u,
              "§1.2 bit0 = 插拔/VBUS 變化");

    /* 多個 bit 累積：插拔 bit0 + ID bit3/bit4，讀一次全部清掉 */
    ts_init(&s);
    ts_plug(&s, TS_ACC_EARPODS);
    check_src("寫 TX = 74 00 01", ts_i2c_write(&s, tx74, 4u) == TS_OK, "§1.2");
    wr1(&s, TS_REG_ID_LEN, 0x0cu);
    wr1(&s, TS_REG_ID_START, 0x05u);
    check_val("插拔 + ID 完成", rd1(&s, TS_REG_IRQ), 0x19u,
              "§1.2 bit0 + bit3 + bit4");
    check_val("讀過一次後再讀", rd1(&s, TS_REG_IRQ), 0x00u, "讀即清 [I]");

    /* bit2（另一事件）模型不產生 [I] */
    ts_init(&s);
    ts_plug(&s, TS_ACC_EARPODS);
    ts_unplug(&s);
    ts_plug(&s, TS_ACC_VBUS);
    v = (uint8_t)rd1(&s, TS_REG_IRQ);
    check_src("reg 0x0D bit2 模型不產生", (v & TS_IRQ_OTHER) == 0u,
              "§1.2 bit2 = 另一事件（用途不明）；沒有觸發來源 [I]");

    /* 寫 reg 0x0D 不改變中斷狀態（原廠只讀不寫）[O] */
    ts_init(&s);
    ts_plug(&s, TS_ACC_EARPODS);
    wr1(&s, TS_REG_IRQ, 0xffu);
    check_src("寫 reg 0x0D 後中斷仍在", ts_irq_pending(&s) == 1,
              "§1.2 原廠只讀不寫");
    check_val("reg 0x0D", rd1(&s, TS_REG_IRQ), 0x01u, "§1.2 bit0");

    check_src("ts_irq_pending(NULL) = 0", ts_irq_pending(NULL) == 0, "防呆");

    printf("PASS=%d FAIL=%d\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
