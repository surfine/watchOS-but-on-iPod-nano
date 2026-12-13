/*
 * test_id.c - ID 交易（規格 §1.2 reg 0x20..0x3F / 0x40 / 0x41、§1.3 ID 流程）[O]。
 * 涵蓋 ID 0x74 請求、配件電源命令 0x70、沒插配件、VBUS 來源、reg 0x40 非 2n-1 的寫入。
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
    uint8_t tx[4];
    unsigned b0;
    unsigned idx;

    /* ---- ID 0x74 請求（§1.3 step 2）[O] --------------------------------- */
    ts_init(&s);
    ts_plug(&s, TS_ACC_EARPODS);
    (void)rd1(&s, TS_REG_IRQ); /* 清掉插拔中斷 */

    /* TX = 74, (id>>2)&0xff, id&0xff；id = 1 是規格 §1.3 step 2 的預設值 [I] */
    tx[0] = TS_REG_ID_BUF_BASE;
    tx[1] = TS_ID_CMD_REQUEST;
    tx[2] = 0x00u;
    tx[3] = 0x01u;
    check_src("寫 TX = 74 00 01", ts_i2c_write(&s, tx, 4u) == TS_OK,
              "§1.2 命令位元組寫 0x20、資料依序 0x21、0x22");
    wr1(&s, TS_REG_ID_LEN, 0x0cu);   /* 期望回應長度 6 [O] */
    wr1(&s, TS_REG_ID_START, 0x05u); /* 2*3 - 1 = 5 [O] */

    check_src("ID 交易後中斷線成立", ts_irq_pending(&s) == 1,
              "§1.2 reg 0x0D bit3 + bit4");
    check_val("reg 0x0D", rd1(&s, TS_REG_IRQ), 0x18u,
              "§1.2 bit3 = ID 回應資料已到、bit4 = ID 交易完成");
    check_src("讀 reg 0x0D 後中斷線釋放", ts_irq_pending(&s) == 0, "讀即清 [I]");
    check_val("reg 0x41 實際回應長度", rd1(&s, TS_REG_ID_LEN), 0x0cu,
              "§1.2 讀 bits5:1 = 實際收到的回應長度 6");

    addr = 0x39u; /* 0x3F - n，n = 6 [O] */
    check_src("設定位址 0x39", ts_i2c_write(&s, &addr, 1u) == TS_OK, "§1.2 0x3F-n");
    check_src("從 0x39 讀 7 bytes", ts_i2c_read(&s, raw, 7u) == TS_OK, "§1.1 自動遞增");
    check_val("raw[6]（0x3F）= 回應命令", raw[6], 0x75u,
              "§1.2 回應命令位元組在最後讀到的位置");
    check_val("raw[5]（0x3E）= data[0]", raw[5], 0x04u,
              "§1.2 回應倒序、原廠讀出後反轉");

    /* 原廠讀出後反轉 → b0 = 0x04 → idx 2 → type 1（§1.3 type 解碼表）[O] */
    b0 = raw[5];
    idx = (((b0 >> 3) & 0x3u) << 2) | (((b0 >> 2) & 0x1u) << 1) |
          ((b0 & 0x3u) != 0u ? 1u : 0u);
    check_src("b0 = 0x04 → idx 2 → type 1（MikeyBus 類）", idx == 2u,
              "§1.3 idx = b0[4:3]<<2 | b0[2]<<1 | (b0[1:0] != 0)");

    /* TX 與 RX 共用空間：0x20..0x22 仍是 TX bytes */
    check_val("0x20 仍是 TX 命令", rd1(&s, 0x20u), 0x74u, "§1.2 TX/RX 共用空間");
    check_val("0x21 仍是 TX 資料", rd1(&s, 0x21u), 0x00u, "§1.2 TX/RX 共用空間");
    check_val("0x22 仍是 TX 資料", rd1(&s, 0x22u), 0x01u, "§1.2 TX/RX 共用空間");

    /* 模型不自動開 lane */
    check_val("reg 0x01（模型不代寫 lane）", rd1(&s, TS_REG_LANE_MUX), 0x00u,
              "§1.2 lane 由驅動寫入");

    /* ---- ID 命令 0x70（配件電源，§1.3 step 6）[O] ------------------------ */
    ts_init(&s);
    ts_plug(&s, TS_ACC_EARPODS);
    (void)rd1(&s, TS_REG_IRQ);
    tx[0] = TS_REG_ID_BUF_BASE;
    tx[1] = TS_ID_CMD_POWER;
    tx[2] = 0x80u; /* x = 1：(x&1)<<7 | ((x>>8)&1)<<6 */
    tx[3] = 0x00u;
    check_src("寫 TX = 70 80 00", ts_i2c_write(&s, tx, 4u) == TS_OK,
              "§1.3 step 6 TX = 70, (x&1)<<7 | ((x>>8)&1)<<6, 00");
    wr1(&s, TS_REG_ID_LEN, 0x00u);   /* 不期待回應 [O] */
    wr1(&s, TS_REG_ID_START, 0x05u);
    check_val("reg 0x0D（0x70 不期待回應）", rd1(&s, TS_REG_IRQ), 0x10u,
              "§1.2 bit4 交易完成；沒有 bit3 [I]");
    check_val("reg 0x41（0x70）", rd1(&s, TS_REG_ID_LEN), 0x00u,
              "§1.2 實際回應長度 0");

    /* ---- 沒插配件：condet 不成立 → 回錯（§1.3 step 7）[O] --------------- */
    ts_init(&s);
    tx[0] = TS_REG_ID_BUF_BASE;
    tx[1] = TS_ID_CMD_REQUEST;
    tx[2] = 0x00u;
    tx[3] = 0x01u;
    check_src("寫 TX = 74 00 01", ts_i2c_write(&s, tx, 4u) == TS_OK, "§1.2");
    wr1(&s, TS_REG_ID_LEN, 0x0cu);
    wr1(&s, TS_REG_ID_START, 0x05u);
    check_val("reg 0x0D（沒插配件）", rd1(&s, TS_REG_IRQ), 0x20u,
              "§1.3 condet 不成立回錯 → bit5 [I]");
    check_val("reg 0x41（沒插配件）", rd1(&s, TS_REG_ID_LEN), 0x00u,
              "§1.2 實際回應長度 0");

    /* ---- VBUS 來源：沒有 ID 回應 [I] ------------------------------------ */
    ts_init(&s);
    ts_plug(&s, TS_ACC_VBUS);
    check_val("reg 0x0C（VBUS）", rd1(&s, TS_REG_CONDET), 0x03u,
              "§1.2 bit2:0 == 3 表示 VBUS/USB 類來源");
    (void)rd1(&s, TS_REG_IRQ);
    check_src("寫 TX = 74 00 01", ts_i2c_write(&s, tx, 4u) == TS_OK, "§1.2");
    wr1(&s, TS_REG_ID_LEN, 0x0cu);
    wr1(&s, TS_REG_ID_START, 0x05u);
    check_val("reg 0x0D（VBUS）", rd1(&s, TS_REG_IRQ), 0x20u,
              "無 ID 回應 → bit5 [I]");

    /* ---- 期望長度與實際不符：回報實際長度 [I] --------------------------- */
    ts_init(&s);
    ts_plug(&s, TS_ACC_EARPODS);
    (void)rd1(&s, TS_REG_IRQ);
    check_src("寫 TX = 74 00 01", ts_i2c_write(&s, tx, 4u) == TS_OK, "§1.2");
    wr1(&s, TS_REG_ID_LEN, 0x02u); /* 期望 1 byte */
    wr1(&s, TS_REG_ID_START, 0x05u);
    check_val("reg 0x41（期望 1、實際 6）", rd1(&s, TS_REG_ID_LEN), 0x0cu,
              "§1.2 讀回實際長度；不符不判錯 [I]");

    /* ---- reg 0x40 非 2n-1 的寫入、reg 0x0B ------------------------------ */
    ts_init(&s);
    ts_plug(&s, TS_ACC_EARPODS);
    (void)rd1(&s, TS_REG_IRQ);
    wr1(&s, TS_REG_ID_START, 0x00u);
    wr1(&s, TS_REG_ID_START, 0x06u);
    check_src("reg 0x40 寫 0 / 偶數不啟動交易", ts_irq_pending(&s) == 0,
              "§1.2 寫 2n-1（一定是奇數）；其他值不啟動 [I]");
    check_val("reg 0x0B", rd1(&s, TS_REG_ID_BUSY), 0x00u,
              "§1.2 bit0 = ID 匯流排忙；模型交易瞬間完成 [I]");

    printf("PASS=%d FAIL=%d\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
