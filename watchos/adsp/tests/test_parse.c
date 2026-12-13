/*
 * test_parse.c — 用自己合成的假韌體測解析與邊界檢查
 *
 * 假韌體是 256 bytes 的小 buffer，全部內容都是本測試自己寫的，
 * 不含任何真實韌體位元組。
 */

#define _POSIX_C_SOURCE 200809L

#include "adsp_fw.h"

#include <stdio.h>
#include <string.h>
#include <unistd.h>

#define FW_SIZE 256u

#define OFF_TABLE 0x000u
#define OFF_ENTRIES 0x010u
#define OFF_NODE_A 0x040u
#define OFF_NODE_B 0x060u
#define OFF_NODE_C 0x080u

#define VA(off) ((uint32_t)(ADSP_FW_BASE + (uint32_t)(off)))

static unsigned char fw[FW_SIZE];
static int checks;
static int failures;

static const char *rc_name(int rc)
{
    switch (rc) {
    case ADSP_OK: return "ADSP_OK";
    case ADSP_ERR_ARG: return "ADSP_ERR_ARG";
    case ADSP_ERR_RANGE: return "ADSP_ERR_RANGE";
    case ADSP_ERR_CYCLE: return "ADSP_ERR_CYCLE";
    case ADSP_ERR_FORMAT: return "ADSP_ERR_FORMAT";
    case ADSP_ERR_CAPACITY: return "ADSP_ERR_CAPACITY";
    case ADSP_ERR_UNSUPPORTED: return "ADSP_ERR_UNSUPPORTED";
    case ADSP_ERR_DEST_UNKNOWN: return "ADSP_ERR_DEST_UNKNOWN";
    default: return "?";
    }
}

static void check_rc(const char *what, int got, int want)
{
    checks++;
    if (got == want) {
        printf("[PASS] %s -> %s\n", what, rc_name(got));
    } else {
        printf("[FAIL] %s: 期望 %s 得到 %s\n", what, rc_name(want), rc_name(got));
        failures++;
    }
}

static void check_u32(const char *what, uint32_t got, uint32_t want)
{
    checks++;
    if (got == want) {
        printf("[PASS] %s = 0x%x\n", what, got);
    } else {
        printf("[FAIL] %s: 期望 0x%x 得到 0x%x\n", what, want, got);
        failures++;
    }
}

static void put32(unsigned char *p, uint32_t v)
{
    p[0] = (unsigned char)(v & 0xffu);
    p[1] = (unsigned char)((v >> 8) & 0xffu);
    p[2] = (unsigned char)((v >> 16) & 0xffu);
    p[3] = (unsigned char)((v >> 24) & 0xffu);
}

/*
 * 表頭：entry 數 3、entry 表在 OFF_ENTRIES。
 * entry 0：type 1、stage 0，串列 A -> B
 * entry 1：type 2、stage 0，串列 B
 * entry 2：type 0、stage 1，串列 C
 * 節點 A：起始值 0x1111、next = B、2 words；節點 B：0x2222、next = 0、1 word；
 * 節點 C：0x3333、next = 0、3 words。
 */
static void build_base(void)
{
    memset(fw, 0, sizeof fw);

    put32(fw + OFF_TABLE, 3u);
    put32(fw + OFF_TABLE + 4u, VA(OFF_ENTRIES));

    put32(fw + OFF_ENTRIES + 0u, 1u | (0u << 8));
    put32(fw + OFF_ENTRIES + 4u, 3u);
    put32(fw + OFF_ENTRIES + 8u, VA(OFF_NODE_A));

    put32(fw + OFF_ENTRIES + 12u, 2u | (0u << 8));
    put32(fw + OFF_ENTRIES + 16u, 1u);
    put32(fw + OFF_ENTRIES + 20u, VA(OFF_NODE_B));

    put32(fw + OFF_ENTRIES + 24u, 0u | (1u << 8));
    put32(fw + OFF_ENTRIES + 28u, 3u);
    put32(fw + OFF_ENTRIES + 32u, VA(OFF_NODE_C));

    put32(fw + OFF_NODE_A, 0x1111u);
    put32(fw + OFF_NODE_A + 4u, VA(OFF_NODE_B));
    put32(fw + OFF_NODE_A + 8u, 2u);

    put32(fw + OFF_NODE_B, 0x2222u);
    put32(fw + OFF_NODE_B + 4u, 0u);
    put32(fw + OFF_NODE_B + 8u, 1u);

    put32(fw + OFF_NODE_C, 0x3333u);
    put32(fw + OFF_NODE_C + 4u, 0u);
    put32(fw + OFF_NODE_C + 8u, 3u);
}

static void reset_out(adsp_table *t)
{
    memset(t, 0, sizeof *t);
    t->entry_count = 0xabcdefu;
}

static void check_out_untouched(const char *what, const adsp_table *t)
{
    checks++;
    if (t->entry_count == 0xabcdefu) {
        printf("[PASS] %s：失敗時 out 保持不變\n", what);
    } else {
        printf("[FAIL] %s：失敗時 out 被改動\n", what);
        failures++;
    }
}

int main(void)
{
    adsp_table t;
    int rc;

    alarm(10); /* 看門狗：若成環檢查失效，測試要失敗而不是無窮迴圈 */

    printf("== 正常解析 ==\n");
    build_base();
    reset_out(&t);
    rc = adsp_table_parse(fw, sizeof fw, VA(OFF_TABLE), &t);
    check_rc("解析合成韌體", rc, ADSP_OK);
    check_u32("entry 數", t.entry_count, 3u);
    check_u32("entry 表 VA", t.entry_table_va, VA(OFF_ENTRIES));

    check_u32("entry 0 type", t.entries[0].type, 1u);
    check_u32("entry 0 stage", t.entries[0].stage, 0u);
    check_u32("entry 0 宣告 word 數", t.entries[0].declared_words, 3u);
    check_u32("entry 0 片段數", t.entries[0].chunk_count, 2u);
    check_u32("entry 0 來源 bytes", t.entries[0].source_bytes, 12u);
    check_u32("entry 0 包絡起點", t.entries[0].env_begin, 0x4cu);
    check_u32("entry 0 包絡終點", t.entries[0].env_end, 0x70u);

    check_u32("entry 1 type", t.entries[1].type, 2u);
    check_u32("entry 1 stage", t.entries[1].stage, 0u);
    check_u32("entry 1 片段數", t.entries[1].chunk_count, 1u);
    check_u32("entry 1 來源 bytes", t.entries[1].source_bytes, 4u);
    check_u32("entry 1 包絡起點", t.entries[1].env_begin, 0x6cu);
    check_u32("entry 1 包絡終點", t.entries[1].env_end, 0x70u);

    check_u32("entry 2 type", t.entries[2].type, 0u);
    check_u32("entry 2 stage", t.entries[2].stage, 1u);
    check_u32("entry 2 片段數", t.entries[2].chunk_count, 1u);
    check_u32("entry 2 來源 bytes", t.entries[2].source_bytes, 12u);
    check_u32("entry 2 包絡起點", t.entries[2].env_begin, 0x8cu);
    check_u32("entry 2 包絡終點", t.entries[2].env_end, 0x98u);

    printf("== 截斷 ==\n");
    build_base();
    reset_out(&t);
    rc = adsp_table_parse(fw, 0u, VA(OFF_TABLE), &t);
    check_rc("長度 0", rc, ADSP_ERR_RANGE);
    check_out_untouched("長度 0", &t);
    rc = adsp_table_parse(fw, 7u, VA(OFF_TABLE), &t);
    check_rc("長度 7（表頭不足）", rc, ADSP_ERR_RANGE);
    rc = adsp_table_parse(fw, 8u, VA(OFF_TABLE), &t);
    check_rc("長度 8（entry 表超出）", rc, ADSP_ERR_RANGE);
    rc = adsp_table_parse(fw, 0x30u, VA(OFF_TABLE), &t);
    check_rc("長度 0x30（entry 表被截斷）", rc, ADSP_ERR_RANGE);
    rc = adsp_table_parse(fw, 0x50u, VA(OFF_TABLE), &t);
    check_rc("長度 0x50（節點 B 超出）", rc, ADSP_ERR_RANGE);
    rc = adsp_table_parse(fw, 0x90u, VA(OFF_TABLE), &t);
    check_rc("長度 0x90（節點 C 的資料被截斷）", rc, ADSP_ERR_RANGE);

    printf("== word 數過大 ==\n");
    build_base();
    put32(fw + OFF_NODE_C + 8u, 0x40000000u);
    reset_out(&t);
    rc = adsp_table_parse(fw, sizeof fw, VA(OFF_TABLE), &t);
    check_rc("節點 C word 數 0x40000000", rc, ADSP_ERR_RANGE);
    check_out_untouched("word 數過大", &t);

    build_base();
    put32(fw + OFF_NODE_C + 8u, 0xffffffffu);
    rc = adsp_table_parse(fw, sizeof fw, VA(OFF_TABLE), &t);
    check_rc("節點 C word 數 0xffffffff（乘 4 會溢位）", rc, ADSP_ERR_RANGE);

    printf("== 循環的 next 指標 ==\n");
    build_base();
    put32(fw + OFF_NODE_A + 4u, VA(OFF_NODE_B));
    put32(fw + OFF_NODE_B + 4u, VA(OFF_NODE_A));
    reset_out(&t);
    rc = adsp_table_parse(fw, sizeof fw, VA(OFF_TABLE), &t);
    check_rc("A -> B -> A", rc, ADSP_ERR_CYCLE);
    check_out_untouched("A -> B -> A", &t);

    build_base();
    put32(fw + OFF_NODE_A + 4u, VA(OFF_NODE_A));
    rc = adsp_table_parse(fw, sizeof fw, VA(OFF_TABLE), &t);
    check_rc("A -> A（自環）", rc, ADSP_ERR_CYCLE);

    build_base();
    put32(fw + OFF_NODE_A + 4u, VA(OFF_NODE_B));
    put32(fw + OFF_NODE_B + 4u, VA(OFF_NODE_C));
    put32(fw + OFF_NODE_C + 4u, VA(OFF_NODE_A));
    rc = adsp_table_parse(fw, sizeof fw, VA(OFF_TABLE), &t);
    check_rc("A -> B -> C -> A", rc, ADSP_ERR_CYCLE);

    printf("== 格式與位址 ==\n");
    build_base();
    put32(fw + OFF_ENTRIES + 8u, 0u);
    reset_out(&t);
    rc = adsp_table_parse(fw, sizeof fw, VA(OFF_TABLE), &t);
    check_rc("空串列（首節點為 0）", rc, ADSP_ERR_FORMAT);
    check_out_untouched("空串列", &t);

    build_base();
    put32(fw + OFF_TABLE, (uint32_t)ADSP_MAX_ENTRIES + 1u);
    rc = adsp_table_parse(fw, sizeof fw, VA(OFF_TABLE), &t);
    check_rc("entry 數超過上限", rc, ADSP_ERR_FORMAT);

    build_base();
    put32(fw + OFF_TABLE, 0xffffffffu);
    rc = adsp_table_parse(fw, sizeof fw, VA(OFF_TABLE), &t);
    check_rc("entry 數 0xffffffff", rc, ADSP_ERR_FORMAT);

    build_base();
    put32(fw + OFF_TABLE, 0u);
    rc = adsp_table_parse(fw, sizeof fw, VA(OFF_TABLE), &t);
    check_rc("entry 數 0（空表）", rc, ADSP_OK);
    check_u32("空表的 entry 數", t.entry_count, 0u);

    build_base();
    put32(fw + OFF_TABLE + 4u, 0u);
    rc = adsp_table_parse(fw, sizeof fw, VA(OFF_TABLE), &t);
    check_rc("entry 表 VA 為 0", rc, ADSP_ERR_RANGE);

    build_base();
    rc = adsp_table_parse(fw, sizeof fw, ADSP_FW_BASE - 1u, &t);
    check_rc("表 VA 低於基底", rc, ADSP_ERR_RANGE);

    build_base();
    put32(fw + OFF_ENTRIES + 8u, ADSP_FW_BASE - 4u);
    rc = adsp_table_parse(fw, sizeof fw, VA(OFF_TABLE), &t);
    check_rc("節點 VA 低於基底", rc, ADSP_ERR_RANGE);

    build_base();
    put32(fw + OFF_ENTRIES + 8u, VA(0x10000u));
    rc = adsp_table_parse(fw, sizeof fw, VA(OFF_TABLE), &t);
    check_rc("節點 VA 超出影像", rc, ADSP_ERR_RANGE);

    printf("== 參數 ==\n");
    build_base();
    rc = adsp_table_parse(NULL, sizeof fw, VA(OFF_TABLE), &t);
    check_rc("fw 為 NULL", rc, ADSP_ERR_ARG);
    rc = adsp_table_parse(fw, sizeof fw, VA(OFF_TABLE), NULL);
    check_rc("out 為 NULL", rc, ADSP_ERR_ARG);

    printf("test_parse: %d 項檢查，%d 項失敗\n", checks, failures);
    return (failures == 0) ? 0 : 1;
}
