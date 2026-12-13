/*
 * test_autoinc.c - 工單測試 2：位址自動遞增（規格 §1.1 [O]）。
 * 從 0x20 讀 3 bytes 必須等同分三次讀；寫入也依序遞增（工單 API 定義）。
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

int main(void)
{
    ts_state s;
    ts_state t;
    uint8_t addr;
    uint8_t block[3];
    uint8_t single[3];
    uint8_t r[4];
    static const uint8_t tx5[5] = { 0x20u, 0x74u, 0x00u, 0x01u, 0xAAu };
    static const uint8_t wrapw[5] = { 0xFEu, 0x00u, 0x00u, 0x00u, 0x0bu };

    /* 寫入自動遞增 */
    ts_init(&s);
    check(ts_i2c_write(&s, tx5, 5u) == TS_OK, "寫 {0x20,0x74,0x00,0x01,0xAA}");
    check_eq("0x20 讀回", rd1(&s, 0x20u), 0x74u);
    check_eq("0x21 讀回", rd1(&s, 0x21u), 0x00u);
    check_eq("0x22 讀回", rd1(&s, 0x22u), 0x01u);
    check_eq("0x23 讀回", rd1(&s, 0x23u), 0xAAu);

    /* 一次讀 3 bytes == 分三次讀 */
    ts_init(&s);
    ts_init(&t);
    check(ts_i2c_write(&s, tx5, 5u) == TS_OK, "s: 寫入 TX");
    check(ts_i2c_write(&t, tx5, 5u) == TS_OK, "t: 寫入 TX");
    addr = 0x20u;
    check(ts_i2c_write(&s, &addr, 1u) == TS_OK, "s: 設定位址 0x20");
    check(ts_i2c_read(&s, block, 3u) == TS_OK, "s: 一次讀 3 bytes");
    addr = 0x20u;
    check(ts_i2c_write(&t, &addr, 1u) == TS_OK, "t: 設定位址 0x20");
    check(ts_i2c_read(&t, &single[0], 1u) == TS_OK, "t: 讀第 1 byte");
    check(ts_i2c_read(&t, &single[1], 1u) == TS_OK, "t: 讀第 2 byte");
    check(ts_i2c_read(&t, &single[2], 1u) == TS_OK, "t: 讀第 3 byte");
    check_eq("一次讀的第 1 byte", block[0], 0x74u);
    check_eq("一次讀的第 2 byte", block[1], 0x00u);
    check_eq("一次讀的第 3 byte", block[2], 0x01u);
    check(memcmp(block, single, 3u) == 0, "一次讀 3 bytes == 分三次讀");

    /* 讀完 3 bytes 後位址指標在 0x23 */
    check(ts_i2c_read(&s, r, 1u) == TS_OK, "s: 讀完 3 bytes 再讀 1 byte");
    check_eq("讀完 3 bytes 後的下一個 byte", r[0], 0xAAu);

    /* 只寫位址（n == 1）不寫值、不遞增 */
    ts_init(&s);
    check(ts_i2c_write(&s, tx5, 5u) == TS_OK, "寫入 TX");
    addr = 0x21u;
    check(ts_i2c_write(&s, &addr, 1u) == TS_OK, "只寫位址 0x21");
    check(ts_i2c_read(&s, r, 1u) == TS_OK, "從 0x21 讀 1 byte");
    check_eq("只寫位址不寫值", r[0], 0x00u);
    addr = 0x20u;
    check(ts_i2c_write(&s, &addr, 1u) == TS_OK, "設定位址 0x20");
    check(ts_i2c_read(&s, r, 1u) == TS_OK, "從 0x20 讀 1 byte");
    check_eq("0x20 內容沒被改動", r[0], 0x74u);

    /* 分兩次寫 == 一次寫 */
    ts_init(&s);
    ts_init(&t);
    {
        static const uint8_t wa[2] = { 0x20u, 0x74u };
        static const uint8_t wb[2] = { 0x21u, 0x00u };

        check(ts_i2c_write(&s, wa, 2u) == TS_OK, "s: 寫 {0x20,0x74}");
        check(ts_i2c_write(&s, wb, 2u) == TS_OK, "s: 寫 {0x21,0x00}");
        check(ts_i2c_write(&t, tx5, 3u) == TS_OK, "t: 寫 {0x20,0x74,0x00}");
    }
    check_eq("s 0x20", rd1(&s, 0x20u), 0x74u);
    check_eq("t 0x20", rd1(&t, 0x20u), 0x74u);
    check_eq("s 0x21", rd1(&s, 0x21u), 0x00u);
    check_eq("t 0x21", rd1(&t, 0x21u), 0x00u);

    /* 寫入繞回：0xFE、0xFF、0x00、0x01 → reg 0x01 = 0x0b */
    ts_init(&s);
    check(ts_i2c_write(&s, wrapw, 5u) == TS_OK, "寫 {0xFE,0,0,0,0x0b}");
    check_eq("寫入繞回後 reg 0x01", rd1(&s, TS_REG_LANE_MUX), 0x0bu);

    /* 讀取繞回：從 0xFF 讀 3 bytes → 0xFF、0x00、0x01 */
    addr = 0xFFu;
    check(ts_i2c_write(&s, &addr, 1u) == TS_OK, "設定位址 0xFF");
    check(ts_i2c_read(&s, r, 3u) == TS_OK, "從 0xFF 讀 3 bytes");
    check_eq("讀取繞回 0xFF", r[0], 0x00u);
    check_eq("讀取繞回 0x00", r[1], 0x00u);
    check_eq("讀取繞回 0x01", r[2], 0x0bu);

    printf("PASS=%d FAIL=%d\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
