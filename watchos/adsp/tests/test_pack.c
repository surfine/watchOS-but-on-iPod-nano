/*
 * test_pack.c — 18 筆區段映射的打包公式與 slot 表
 *
 * 每一列都算三次：
 *   1. 函式庫的 adsp_region_pack；
 *   2. 另一種寫法：逐欄位位元運算（先切欄位再放到定位），不用位移與遮罩的組合式；
 *   3. 寫死的期望十六進位值（依規格公式手算）。
 */

#include "adsp_fw.h"

#include <stdio.h>

static int checks;
static int failures;

static void check_u32(const char *what, uint32_t got, uint32_t want)
{
    checks++;
    if (got == want) {
        printf("[PASS] %s = 0x%08x\n", what, got);
    } else {
        printf("[FAIL] %s: 期望 0x%08x 得到 0x%08x\n", what, want, got);
        failures++;
    }
}

static void check_rc(const char *what, int got, int want)
{
    checks++;
    if (got == want) {
        printf("[PASS] %s -> %d\n", what, got);
    } else {
        printf("[FAIL] %s: 期望 %d 得到 %d\n", what, want, got);
        failures++;
    }
}

/* 把 value 的低 width 位放到 shift 的位置。 */
static uint32_t field(uint32_t value, unsigned width, unsigned shift)
{
    uint32_t mask = (width >= 32u) ? 0xffffffffu : ((1u << width) - 1u);

    return (value & mask) << shift;
}

/* 另一種寫法：逐欄位位元運算。 */
static uint32_t pack_by_fields(int pool, uint32_t iram_offset, uint32_t dsp_first, uint32_t dsp_last)
{
    uint32_t stride = (pool == 1) ? 2u : 4u;
    uint32_t page = (iram_offset - stride * dsp_first) / 256u;
    uint32_t last_field = dsp_last / 128u;
    uint32_t first_field = dsp_first / 128u;
    uint32_t pool_bit = (pool == 1) ? 1u : 0u;

    return field(1u, 1u, 31u)
         | field(pool_bit, 1u, 30u)
         | field(page, 11u, 18u)
         | field(last_field, 9u, 9u)
         | field(first_field, 9u, 0u);
}

typedef struct {
    const char *name;
    unsigned slot;
    unsigned codec_mask; /* bit0 = codec 0，bit1 = codec 2 */
    int pool;
    uint32_t dsp_first;
    uint32_t dsp_last;
    uint32_t iram_offset;
    uint32_t expect;
} row;

static const row rows[] = {
    { "slot 2  codec 0/2 pool 0",  2u, 3u, 0, 0x0000u, 0x07ffu, 0x10000u, 0x84001e00u },
    { "slot 3  codec 0/2 pool 0",  3u, 3u, 0, 0x0800u, 0x0fffu, 0x12000u, 0x84003e10u },
    { "slot 4  codec 0/2 pool 0",  4u, 3u, 0, 0x1000u, 0x17ffu, 0x14000u, 0x84005e20u },
    { "slot 5  codec 0/2 pool 0",  5u, 3u, 0, 0x1800u, 0x1fffu, 0x16000u, 0x84007e30u },
    { "slot 10 codec 2   pool 1", 10u, 2u, 1, 0x0000u, 0x172du, 0x18000u, 0xc6005c00u },
    { "slot 11 codec 2   pool 0", 11u, 2u, 0, 0x1780u, 0x187fu, 0x1af00u, 0x8544602fu },
    { "slot 10 codec 0   pool 1", 10u, 1u, 1, 0x0000u, 0x2e6fu, 0x18000u, 0xc600b800u },
    { "slot 11 codec 0   pool 0", 11u, 1u, 0, 0x2e80u, 0x2effu, 0x1dd00u, 0x848cba5du },
    { "slot 12 codec 0/2 pool 1", 12u, 3u, 1, 0xfd80u, 0xfdffu, 0x1ff00u, 0xc013f7fbu }
};

int main(void)
{
    uint32_t map0[18];
    uint32_t map2[18];
    uint32_t want0[18];
    uint32_t want2[18];
    uint32_t guard[18];
    size_t i;
    int rc;

    printf("== 打包公式：slot 表每一列 ==\n");
    for (i = 0u; i < sizeof rows / sizeof rows[0]; i++) {
        const row *r = &rows[i];
        uint32_t lib = adsp_region_pack(r->pool, r->iram_offset, r->dsp_first, r->dsp_last);
        uint32_t alt = pack_by_fields(r->pool, r->iram_offset, r->dsp_first, r->dsp_last);
        char label[128];

        snprintf(label, sizeof label, "%s 期望值", r->name);
        check_u32(label, lib, r->expect);
        snprintf(label, sizeof label, "%s 交叉核對", r->name);
        check_u32(label, alt, r->expect);
    }

    printf("== 18 筆映射：codec type 0 與 type 2 ==\n");
    for (i = 0u; i < 18u; i++) {
        want0[i] = 0u;
        want2[i] = 0u;
    }
    for (i = 0u; i < sizeof rows / sizeof rows[0]; i++) {
        const row *r = &rows[i];

        if ((r->codec_mask & 1u) != 0u) {
            want0[r->slot] = r->expect;
        }
        if ((r->codec_mask & 2u) != 0u) {
            want2[r->slot] = r->expect;
        }
    }

    rc = adsp_region_map(0, map0);
    check_rc("adsp_region_map(0)", rc, ADSP_OK);
    rc = adsp_region_map(2, map2);
    check_rc("adsp_region_map(2)", rc, ADSP_OK);

    for (i = 0u; i < 18u; i++) {
        char label[64];

        snprintf(label, sizeof label, "codec 0 slot %u", (unsigned)i);
        check_u32(label, map0[i], want0[i]);
        snprintf(label, sizeof label, "codec 2 slot %u", (unsigned)i);
        check_u32(label, map2[i], want2[i]);
    }

    printf("== 不支援與參數檢查 ==\n");
    for (i = 0u; i < 18u; i++) {
        guard[i] = 0xdeadbeefu;
    }
    rc = adsp_region_map(1, guard);
    check_rc("adsp_region_map(1) 應回不支援", rc, ADSP_ERR_UNSUPPORTED);
    rc = adsp_region_map(5, guard);
    check_rc("adsp_region_map(5) 應回不支援", rc, ADSP_ERR_UNSUPPORTED);
    check_u32("不支援時不得改動輸出", guard[0], 0xdeadbeefu);
    rc = adsp_region_map(0, NULL);
    check_rc("adsp_region_map(0, NULL)", rc, ADSP_ERR_ARG);

    printf("test_pack: %d 項檢查，%d 項失敗\n", checks, failures);
    return (failures == 0) ? 0 : 1;
}
