/*
 * test_rmw.c - 工單測試 3：ts_rmw（讀 → 改 → 寫）能改單一 nibble，
 * 不影響另一半（規格 §1.1 [O]、§1.2 reg 0x01 的 A/B 兩路 [O]）。
 */
#include "tristar.h"

#include <stdio.h>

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
    int en = 0;
    unsigned func = 0u;

    ts_init(&s);

    /* 從 0x00 出發：只改 A 半（低 nibble）→ 0x0b */
    check(ts_rmw(&s, TS_REG_LANE_MUX, 0x0fu, 0x0bu) == TS_OK, "rmw A 半 = 0x0b");
    check_eq("reg 0x01", rd1(&s, TS_REG_LANE_MUX), 0x0bu);

    /* 再改 B 半（高 nibble）：A 半不動 */
    check(ts_rmw(&s, TS_REG_LANE_MUX, 0xf0u, 0xb0u) == TS_OK, "rmw B 半 = 0xb0");
    check_eq("reg 0x01", rd1(&s, TS_REG_LANE_MUX), 0xbbu);

    /* 再改 A 半：B 半不動 */
    check(ts_rmw(&s, TS_REG_LANE_MUX, 0x0fu, 0x02u) == TS_OK, "rmw A 半 = 0x02");
    check_eq("reg 0x01", rd1(&s, TS_REG_LANE_MUX), 0xb2u);

    /* rmw 不碰別的暫存器 */
    check_eq("reg 0x02 讀回", rd1(&s, TS_REG_LANE_RESET), 0x00u);

    /* mask 只蓋到啟用位元：bit2:0 的功能碼保留 */
    wr1(&s, TS_REG_LANE_MUX, 0x0bu);
    check(ts_rmw(&s, TS_REG_LANE_MUX, TS_LANE_A_EN, 0x00u) == TS_OK, "rmw 只清 A 啟用位元");
    check_eq("reg 0x01", rd1(&s, TS_REG_LANE_MUX), 0x03u);

    /* val 在 mask 外的位元不寫進去 */
    wr1(&s, TS_REG_LANE_MUX, 0x00u);
    check(ts_rmw(&s, TS_REG_LANE_MUX, 0x0fu, 0xfbu) == TS_OK, "rmw A 半 val = 0xfb");
    check_eq("reg 0x01（mask 外的位元不寫入）", rd1(&s, TS_REG_LANE_MUX), 0x0bu);

    /* reg 0x01 兩半的編碼 / 解碼（§1.2）[O] */
    check_eq("pack A enable func 3", ts_lane_pack(0x00u, TS_LANE_A, 1, 3u), 0x0bu);
    check_eq("pack B enable func 3", ts_lane_pack(0x00u, TS_LANE_B, 1, 3u), 0xb0u);
    check_eq("pack A 關閉", ts_lane_pack(0x0bu, TS_LANE_A, 0, 0u), 0x00u);
    check_eq("pack A 不影響 B", ts_lane_pack(0xb0u, TS_LANE_A, 1, 3u), 0xbbu);
    check_eq("pack B 不影響 A", ts_lane_pack(0x0bu, TS_LANE_B, 1, 2u), 0xabu);
    check_eq("pack A func 只取 3 bit", ts_lane_pack(0x00u, TS_LANE_A, 1, 0x0fu), 0x0fu);
    check_eq("pack B func 只取 3 bit", ts_lane_pack(0x00u, TS_LANE_B, 1, 0x0fu), 0xf0u);

    ts_lane_unpack(0x0bu, TS_LANE_A, &en, &func);
    check(en == 1 && func == 3u, "unpack 0x0b A → enable=1 func=3");
    ts_lane_unpack(0x0bu, TS_LANE_B, &en, &func);
    check(en == 0 && func == 0u, "unpack 0x0b B → enable=0 func=0");
    ts_lane_unpack(0xb0u, TS_LANE_B, &en, &func);
    check(en == 1 && func == 3u, "unpack 0xb0 B → enable=1 func=3");
    ts_lane_unpack(0xa7u, TS_LANE_A, &en, &func);
    check(en == 0 && func == 7u, "unpack 0xa7 A → enable=0 func=7");
    ts_lane_unpack(0xa7u, TS_LANE_B, &en, &func);
    check(en == 1 && func == 2u, "unpack 0xa7 B → enable=1 func=2");
    func = 9u;
    ts_lane_unpack(0x0bu, TS_LANE_A, NULL, &func);
    check(func == 3u, "unpack 允許 enable = NULL");

    /* pack 出來的值直接餵 rmw，結果一致 */
    ts_init(&s);
    wr1(&s, TS_REG_LANE_MUX, 0x00u);
    check(ts_rmw(&s, TS_REG_LANE_MUX, 0x0fu,
                 ts_lane_pack(0x00u, TS_LANE_A, 1, TS_LANE_FUNC_MIKEYBUS)) == TS_OK,
          "rmw 用 pack 的值");
    check_eq("reg 0x01", rd1(&s, TS_REG_LANE_MUX), TS_LANE_EARPODS);

    printf("PASS=%d FAIL=%d\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
