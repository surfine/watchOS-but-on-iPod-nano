/*
 * test_scenario.c - 工單測試 4：插入 EarPods → 中斷成立 → 讀狀態 → 寫 reg 0x01 = 0x0b
 * → 拔除 → 中斷 → 寫 reg 0x01 = 0x00。
 * 每一步印出的值與出處，在 README「規格表 → 程式」對照表都找得到。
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

    ts_init(&s);

    /* 1. 插入 EarPods → 中斷成立 */
    ts_plug(&s, TS_ACC_EARPODS);
    check_src("插入 EarPods 後中斷線成立", ts_irq_pending(&s) == 1,
              "§1.2 reg 0x0D bit0 / §1.4 TriStar INT → PMU reg4 bit2 → GPIO 0x56");

    /* 2. 讀狀態 */
    check_val("reg 0x0C 連接狀態", rd1(&s, TS_REG_CONDET), 0x00u,
              "§1.2 bit2 = 0 表示有配件插入");
    check_val("reg 0x0D 中斷狀態", rd1(&s, TS_REG_IRQ), 0x01u,
              "§1.2 bit0 = 插拔/VBUS 變化");
    check_src("讀 reg 0x0D 後中斷線釋放", ts_irq_pending(&s) == 0,
              "§1.4 TriStar 任務讀 reg 0x0D；讀即清 [I]");

    /* 3. 寫 reg 0x01 = 0x0b */
    wr1(&s, TS_REG_LANE_MUX, TS_LANE_EARPODS);
    check_val("reg 0x01 lane mux", rd1(&s, TS_REG_LANE_MUX), 0x0bu,
              "§1.2 reg 0x01 = 0x0b：A 路功能 3 啟用、B 路關");

    /* 4. 拔除 → 中斷 */
    ts_unplug(&s);
    check_src("拔除後中斷線成立", ts_irq_pending(&s) == 1, "§1.2 reg 0x0D bit0");
    check_val("reg 0x0C 連接狀態", rd1(&s, TS_REG_CONDET), 0x04u,
              "§1.2 bit2 = 1 無配件；bit1:0 = 0 [I]");
    check_val("reg 0x0D 中斷狀態", rd1(&s, TS_REG_IRQ), 0x01u, "§1.2 bit0");
    check_src("讀 reg 0x0D 後中斷線釋放", ts_irq_pending(&s) == 0, "讀即清 [I]");

    /* 5. 寫 reg 0x01 = 0x00 */
    wr1(&s, TS_REG_LANE_MUX, 0x00u);
    check_val("reg 0x01 lane mux", rd1(&s, TS_REG_LANE_MUX), 0x00u,
              "§1.2 reg 0x01 = 0x00 關掉兩路");

    /* 6. 模型不自動改 lane：插入 / 拔除都不動 reg 0x01 */
    ts_plug(&s, TS_ACC_EARPODS);
    check_val("再插入後 reg 0x01", rd1(&s, TS_REG_LANE_MUX), 0x00u,
              "§1.2 lane 由驅動寫入，模型不代寫");
    check_src("再插入後中斷線成立", ts_irq_pending(&s) == 1, "§1.2 reg 0x0D bit0");
    check_val("再插入後 reg 0x0D", rd1(&s, TS_REG_IRQ), 0x01u, "§1.2 bit0");

    printf("PASS=%d FAIL=%d\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
