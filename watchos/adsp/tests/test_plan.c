/*
 * test_plan.c — 載入計畫
 *
 * 用與 test_parse.c 相同的合成假韌體（內容都是本測試自己寫的）。
 * 規格沒有給目的地換算，所以這裡驗的是：來源側欄位、旗標與回傳值。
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

#define FLAG_DEST ADSP_CHUNK_DEST_UNKNOWN
#define FLAG_BRANCH (ADSP_CHUNK_DEST_UNKNOWN | ADSP_CHUNK_BRANCH_UNKNOWN)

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

static void check_chunk(const char *what, const adsp_chunk *c,
                        uint32_t src_off, uint32_t src_len, uint32_t node_va,
                        uint32_t start_value, uint32_t dest_type, uint32_t flags)
{
    char label[160];

    snprintf(label, sizeof label, "%s 來源位移", what);
    check_u32(label, c->src_off, src_off);
    snprintf(label, sizeof label, "%s 來源長度", what);
    check_u32(label, c->src_len, src_len);
    snprintf(label, sizeof label, "%s 節點 VA", what);
    check_u32(label, c->node_va, node_va);
    snprintf(label, sizeof label, "%s 起始值", what);
    check_u32(label, c->start_value, start_value);
    snprintf(label, sizeof label, "%s 目的 type", what);
    check_u32(label, c->dest_type, dest_type);
    snprintf(label, sizeof label, "%s 旗標", what);
    check_u32(label, c->flags, flags);
    snprintf(label, sizeof label, "%s 目的位址（規格未給，應為 0）", what);
    check_u32(label, c->dest_addr, 0u);
}

int main(void)
{
    adsp_table t;
    adsp_chunk chunks[8];
    size_t n = 99u;
    int rc;

    alarm(10); /* 看門狗 */

    build_base();
    rc = adsp_table_parse(fw, sizeof fw, VA(OFF_TABLE), &t);
    check_rc("解析合成韌體", rc, ADSP_OK);

    printf("== stage 0：entry 0（type 1）與 entry 1（type 2）==\n");
    memset(chunks, 0, sizeof chunks);
    rc = adsp_load_plan(&t, 0, chunks, 8u, &n);
    check_rc("stage 0 回傳值", rc, ADSP_ERR_DEST_UNKNOWN);
    check_u32("stage 0 chunk 數", (uint32_t)n, 3u);
    if (n == 3u) {
        check_chunk("stage 0 chunk 0", &chunks[0], 0x4cu, 8u, VA(OFF_NODE_A), 0x1111u, 1u, FLAG_DEST);
        check_chunk("stage 0 chunk 1", &chunks[1], 0x6cu, 4u, VA(OFF_NODE_B), 0x2222u, 1u, FLAG_DEST);
        check_chunk("stage 0 chunk 2", &chunks[2], 0x6cu, 4u, VA(OFF_NODE_B), 0x2222u, 2u, FLAG_DEST);
    }

    printf("== stage 1：entry 2（type 0，loader 特殊分支）==\n");
    memset(chunks, 0, sizeof chunks);
    rc = adsp_load_plan(&t, 1, chunks, 8u, &n);
    check_rc("stage 1 回傳值", rc, ADSP_ERR_UNSUPPORTED);
    check_u32("stage 1 chunk 數", (uint32_t)n, 1u);
    if (n == 1u) {
        check_chunk("stage 1 chunk 0", &chunks[0], 0x8cu, 12u, VA(OFF_NODE_C), 0x3333u, 0u, FLAG_BRANCH);
    }

    printf("== 沒有 entry 的 stage ==\n");
    rc = adsp_load_plan(&t, 7, chunks, 8u, &n);
    check_rc("stage 7 回傳值", rc, ADSP_OK);
    check_u32("stage 7 chunk 數", (uint32_t)n, 0u);

    printf("== 容量不足 ==\n");
    memset(chunks, 0, sizeof chunks);
    rc = adsp_load_plan(&t, 0, chunks, 2u, &n);
    check_rc("容量 2 回傳值", rc, ADSP_ERR_CAPACITY);
    check_u32("容量 2 已寫入數", (uint32_t)n, 2u);

    printf("== 參數 ==\n");
    rc = adsp_load_plan(NULL, 0, chunks, 8u, &n);
    check_rc("table 為 NULL", rc, ADSP_ERR_ARG);
    rc = adsp_load_plan(&t, 0, NULL, 8u, &n);
    check_rc("chunks 為 NULL", rc, ADSP_ERR_ARG);
    rc = adsp_load_plan(&t, 0, chunks, 8u, NULL);
    check_rc("n 為 NULL", rc, ADSP_ERR_ARG);

    t.fw = NULL;
    rc = adsp_load_plan(&t, 0, chunks, 8u, &n);
    check_rc("table 的 fw 為 NULL", rc, ADSP_ERR_ARG);

    printf("test_plan: %d 項檢查，%d 項失敗\n", checks, failures);
    return (failures == 0) ? 0 : 1;
}
