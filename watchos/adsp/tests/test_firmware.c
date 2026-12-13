/*
 * test_firmware.c — 真韌體核對（選用）
 *
 * 只讀使用者自己的韌體檔，比對片段數與來源位元組數等數字。
 * 不把任何韌體內容寫進檔案或輸出。
 *
 * 用法：test_firmware <韌體路徑>
 * SHA-256 由 tests/run.sh 先驗，不符就不會執行本程式。
 */

#include "adsp_fw.h"

#include <stdio.h>
#include <stdlib.h>

static int checks;
static int failures;

typedef struct {
    uint32_t stage;
    uint32_t type;
    uint32_t chunks;
    uint32_t bytes;
    uint32_t env_begin;
    uint32_t env_end;
} expect_row;

static const expect_row type2_rows[] = {
    { 0u, 0u,  4u, 0x90u,   0x66fee0u, 0x66ffa8u },
    { 0u, 1u, 25u, 0x143cu, 0x66ff94u, 0x671730u },
    { 0u, 2u, 24u, 0x1268u, 0x671560u, 0x672a4cu },
    { 1u, 0u,  4u, 0x5ea0u, 0x6740ecu, 0x679fbcu }
};

static const expect_row type0_rows[] = {
    { 0u, 0u,  4u, 0x98u,   0x67887cu, 0x67894cu },
    { 0u, 1u, 25u, 0x1a14u, 0x67893cu, 0x67a548u },
    { 0u, 2u, 77u, 0x7710u, 0x67a4dcu, 0x682258u },
    { 1u, 0u,  4u, 0x7f58u, 0x684088u, 0x68c018u }
};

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

static unsigned char *read_all(const char *path, size_t *len)
{
    FILE *f = fopen(path, "rb");
    unsigned char *buf;
    long size;

    if (f == NULL) {
        return NULL;
    }
    if (fseek(f, 0L, SEEK_END) != 0) {
        fclose(f);
        return NULL;
    }
    size = ftell(f);
    if (size <= 0L) {
        fclose(f);
        return NULL;
    }
    rewind(f);
    buf = (unsigned char *)malloc((size_t)size);
    if (buf == NULL) {
        fclose(f);
        return NULL;
    }
    if (fread(buf, 1u, (size_t)size, f) != (size_t)size) {
        free(buf);
        fclose(f);
        return NULL;
    }
    fclose(f);
    *len = (size_t)size;
    return buf;
}

static void check_table(const unsigned char *fw, size_t fw_len, const char *name,
                        uint32_t table_va, const expect_row *rows, size_t row_count,
                        uint32_t total_bytes)
{
    adsp_table t;
    uint32_t matched = 0u;
    uint32_t sum = 0u;
    size_t i;
    int rc;

    rc = adsp_table_parse(fw, fw_len, table_va, &t);
    checks++;
    if (rc != ADSP_OK) {
        printf("[FAIL] %s：解析失敗（%d）\n", name, rc);
        failures++;
        return;
    }
    printf("[PASS] %s：解析成功\n", name);

    check_u32("entry 數", t.entry_count, (uint32_t)row_count);

    for (i = 0u; i < row_count; i++) {
        const expect_row *r = &rows[i];
        uint32_t j;
        int found = 0;

        for (j = 0u; j < t.entry_count; j++) {
            const adsp_entry *e = &t.entries[j];
            char label[128];

            if (e->stage != r->stage || e->type != r->type) {
                continue;
            }
            found = 1;
            matched++;
            snprintf(label, sizeof label, "%s stage %u type %u 片段數", name, (unsigned)r->stage, (unsigned)r->type);
            check_u32(label, e->chunk_count, r->chunks);
            snprintf(label, sizeof label, "%s stage %u type %u 來源 bytes", name, (unsigned)r->stage, (unsigned)r->type);
            check_u32(label, e->source_bytes, r->bytes);
            snprintf(label, sizeof label, "%s stage %u type %u 包絡起點", name, (unsigned)r->stage, (unsigned)r->type);
            check_u32(label, e->env_begin, r->env_begin);
            snprintf(label, sizeof label, "%s stage %u type %u 包絡終點", name, (unsigned)r->stage, (unsigned)r->type);
            check_u32(label, e->env_end, r->env_end);
            sum += e->source_bytes;
        }
        checks++;
        if (found) {
            printf("[PASS] %s stage %u type %u 找到對應 entry\n", name, (unsigned)r->stage, (unsigned)r->type);
        } else {
            printf("[FAIL] %s stage %u type %u 找不到對應 entry\n", name, (unsigned)r->stage, (unsigned)r->type);
            failures++;
        }
    }

    check_u32("每個 entry 都對到一列", matched, (uint32_t)row_count);
    check_u32("來源 bytes 總和", sum, total_bytes);
}

int main(int argc, char **argv)
{
    unsigned char *fw;
    size_t fw_len = 0u;

    if (argc < 2) {
        printf("用法：%s <韌體路徑>\n", (argc > 0) ? argv[0] : "test_firmware");
        return 2;
    }

    fw = read_all(argv[1], &fw_len);
    if (fw == NULL) {
        printf("[FAIL] 讀不到韌體檔\n");
        return 1;
    }
    printf("影像長度 %lu bytes\n", (unsigned long)fw_len);

    check_table(fw, fw_len, "type 2", ADSP_TABLE_VA_TYPE2,
                type2_rows, sizeof type2_rows / sizeof type2_rows[0], 0x85d4u);
    check_table(fw, fw_len, "type 0", ADSP_TABLE_VA_TYPE0,
                type0_rows, sizeof type0_rows / sizeof type0_rows[0], 0x11114u);

    free(fw);

    printf("test_firmware: %d 項檢查，%d 項失敗\n", checks, failures);
    return (failures == 0) ? 0 : 1;
}
