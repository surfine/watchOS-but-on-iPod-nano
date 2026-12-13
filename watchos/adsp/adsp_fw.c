/*
 * adsp_fw.c — 見 adsp_fw.h
 *
 * 資料格式（adsp-p0-protocol.md「DSP 韌體與共用初始化」）：
 *   表：前兩個 word 是 entry 數與 entry 表 VA。
 *   entry：12 bytes，+0 是 tag（低位元組 = 地址空間 type，第二個位元組 = stage），
 *          +4 是宣告的 word 數，+8 指向首節點。
 *   節點：+0 是地址運算的起始值，+4 指向下個節點，+8 是 word 數，+0xc 開始是來源資料。
 *   節點的 next 為 0 代表串列結束。
 * 檔案位移 = VA - 0x07fffc00。
 */

#include "adsp_fw.h"

#include <string.h>

/* ---- 打包公式的欄位常數（規格公式） ---- */
#define ADSP_STRIDE_POOL0 4u   /* pool 0 的 word stride（bytes） */
#define ADSP_STRIDE_POOL1 2u   /* pool 1 的 word stride（bytes） */
#define ADSP_PACK_POOL_SHIFT 30
#define ADSP_PACK_PAGE_SHIFT 18
#define ADSP_PACK_LAST_SHIFT 9
#define ADSP_PACK_FIRST_SHIFT 0
#define ADSP_PACK_PAGE_MASK 0x7ffu  /* 11-bit 欄位 */
#define ADSP_PACK_RANGE_MASK 0x1ffu /* 9-bit 欄位 */
#define ADSP_PAGE_DIV_SHIFT 8       /* address_page = (…) >> 8 */
#define ADSP_RANGE_DIV_SHIFT 7      /* dsp_first／dsp_last 各 >> 7 */

/* ---- 小工具 ---- */

static uint32_t adsp_rd32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

/* VA 換算成檔案位移，並檢查 need 個 bytes 都在影像內。 */
static int adsp_va_to_off(uint32_t va, size_t fw_len, size_t need, size_t *off)
{
    uint64_t delta;

    if ((uint64_t)va < (uint64_t)ADSP_FW_BASE) {
        return ADSP_ERR_RANGE;
    }
    delta = (uint64_t)va - (uint64_t)ADSP_FW_BASE;
    if (delta > (uint64_t)fw_len) {
        return ADSP_ERR_RANGE;
    }
    if ((uint64_t)need > (uint64_t)fw_len - delta) {
        return ADSP_ERR_RANGE;
    }
    *off = (size_t)delta;
    return ADSP_OK;
}

/* 只讀節點的 next 欄位（標頭邊界檢查）。 */
static int adsp_node_next(const uint8_t *fw, size_t fw_len, uint32_t node_va, uint32_t *next_va)
{
    size_t off = 0u;
    int rc = adsp_va_to_off(node_va, fw_len, ADSP_NODE_HEADER_SIZE, &off);

    if (rc != ADSP_OK) {
        return rc;
    }
    *next_va = adsp_rd32(fw + off + 4u);
    return ADSP_OK;
}

/* 讀節點標頭，並檢查 count_words * 4 的來源資料也在影像內。 */
static int adsp_node_read(const uint8_t *fw, size_t fw_len, uint32_t node_va,
                          uint32_t *start_value, uint32_t *next_va,
                          uint32_t *count_words, size_t *data_off)
{
    size_t off = 0u;
    uint64_t bytes;
    int rc = adsp_va_to_off(node_va, fw_len, ADSP_NODE_HEADER_SIZE, &off);

    if (rc != ADSP_OK) {
        return rc;
    }
    *start_value = adsp_rd32(fw + off);
    *next_va = adsp_rd32(fw + off + 4u);
    *count_words = adsp_rd32(fw + off + 8u);

    bytes = (uint64_t)(*count_words) * 4u;
    if (bytes > (uint64_t)fw_len - (uint64_t)off - (uint64_t)ADSP_NODE_HEADER_SIZE) {
        return ADSP_ERR_RANGE; /* word 數過大 */
    }
    *data_off = off + ADSP_NODE_HEADER_SIZE;
    return ADSP_OK;
}

/*
 * 以 Floyd 龜兔法偵測 next 指標成環：不需要額外記憶體，也不會無窮迴圈。
 * 走訪過程中每個節點標頭都會做邊界檢查。
 */
static int adsp_check_cycle(const uint8_t *fw, size_t fw_len, uint32_t first_va, int *cyclic)
{
    uint32_t slow = first_va;
    uint32_t fast = first_va;

    *cyclic = 0;

    for (;;) {
        uint32_t step1 = 0u;
        uint32_t step2 = 0u;
        int rc;

        /* 慢指標走一步 */
        if (slow == 0u) {
            return ADSP_OK;
        }
        rc = adsp_node_next(fw, fw_len, slow, &step1);
        if (rc != ADSP_OK) {
            return rc;
        }
        if (step1 == 0u) {
            return ADSP_OK;
        }
        slow = step1;

        /* 快指標走兩步 */
        if (fast == 0u) {
            return ADSP_OK;
        }
        rc = adsp_node_next(fw, fw_len, fast, &step1);
        if (rc != ADSP_OK) {
            return rc;
        }
        if (step1 == 0u) {
            return ADSP_OK;
        }
        rc = adsp_node_next(fw, fw_len, step1, &step2);
        if (rc != ADSP_OK) {
            return rc;
        }
        if (step2 == 0u) {
            return ADSP_OK;
        }
        fast = step2;

        if (slow == fast) {
            *cyclic = 1;
            return ADSP_OK;
        }
    }
}

/*
 * 走一條節點串列：先檢查成環，再逐節點處理。
 * chunks 為 NULL 時只統計；否則把每個節點寫成一個 chunk。
 */
static int adsp_walk_list(const uint8_t *fw, size_t fw_len, uint32_t first_va,
                          adsp_chunk *chunks, size_t cap, size_t *written,
                          uint32_t *chunk_count, uint64_t *source_bytes,
                          uint32_t *env_begin, uint32_t *env_end,
                          uint32_t dest_type, unsigned flags)
{
    uint32_t node;
    uint32_t count = 0u;
    uint64_t total = 0u;
    uint32_t begin = 0xffffffffu;
    uint32_t end = 0u;
    int cyclic = 0;
    int rc;

    if (first_va == 0u) {
        return ADSP_ERR_FORMAT; /* 空串列 */
    }

    rc = adsp_check_cycle(fw, fw_len, first_va, &cyclic);
    if (rc != ADSP_OK) {
        return rc;
    }
    if (cyclic) return ADSP_ERR_CYCLE;

    for (node = first_va; node != 0u; ) {
        uint32_t start_value = 0u;
        uint32_t next_va = 0u;
        uint32_t count_words = 0u;
        size_t data_off = 0u;
        uint64_t bytes;

        rc = adsp_node_read(fw, fw_len, node, &start_value, &next_va, &count_words, &data_off);
        if (rc != ADSP_OK) {
            return rc;
        }

        bytes = (uint64_t)count_words * 4u;
        total += bytes;
        if (total > 0xffffffffu) {
            return ADSP_ERR_FORMAT; /* 累計長度溢位 */
        }
        if ((uint32_t)data_off < begin) {
            begin = (uint32_t)data_off;
        }
        if ((uint64_t)data_off + bytes > (uint64_t)end) {
            end = (uint32_t)((uint64_t)data_off + bytes);
        }
        count++;

        if (chunks != NULL) {
            adsp_chunk *c;

            if (*written >= cap) {
                return ADSP_ERR_CAPACITY;
            }
            c = &chunks[*written];
            c->src_off = (uint32_t)data_off;
            c->src_len = (uint32_t)bytes;
            c->node_va = node;
            c->start_value = start_value;
            c->dest_type = dest_type;
            c->dest_addr = 0u; /* 規格未給目的地換算，固定 0 並以旗標標示 */
            c->flags = flags;
            (*written)++;
        }

        node = next_va;
    }

    if (chunk_count != NULL) {
        *chunk_count = count;
    }
    if (source_bytes != NULL) {
        *source_bytes = total;
    }
    if (env_begin != NULL) {
        *env_begin = begin;
    }
    if (env_end != NULL) {
        *env_end = end;
    }
    return ADSP_OK;
}

/* ---- API ---- */

int adsp_table_parse(const uint8_t *fw, size_t fw_len, uint32_t table_va, adsp_table *out)
{
    adsp_table tmp;
    size_t header_off = 0u;
    size_t entries_off = 0u;
    uint32_t entry_count;
    uint32_t entry_table_va;
    uint32_t i;
    int rc;

    if (fw == NULL || out == NULL) {
        return ADSP_ERR_ARG;
    }
    if ((uint64_t)fw_len > 0xffffffffu) {
        return ADSP_ERR_RANGE; /* 位移以 uint32 表示 */
    }

    memset(&tmp, 0, sizeof tmp);

    rc = adsp_va_to_off(table_va, fw_len, 8u, &header_off);
    if (rc != ADSP_OK) {
        return rc;
    }
    entry_count = adsp_rd32(fw + header_off);
    entry_table_va = adsp_rd32(fw + header_off + 4u);

    if (entry_count > ADSP_MAX_ENTRIES) {
        return ADSP_ERR_FORMAT;
    }
    if (entry_count > 0u) {
        rc = adsp_va_to_off(entry_table_va, fw_len, (size_t)entry_count * ADSP_ENTRY_SIZE, &entries_off);
        if (rc != ADSP_OK) {
            return rc;
        }
    }

    tmp.fw = fw;
    tmp.fw_len = fw_len;
    tmp.table_va = table_va;
    tmp.entry_count = entry_count;
    tmp.entry_table_va = entry_table_va;

    for (i = 0u; i < entry_count; i++) {
        const uint8_t *e = fw + entries_off + (size_t)i * ADSP_ENTRY_SIZE;
        adsp_entry *dst = &tmp.entries[i];
        uint32_t tag = adsp_rd32(e);
        uint64_t source_bytes = 0u;

        /* 規格只說 +0／+1 是 type 與 stage；高位元組依 adsp-retail.py 的做法忽略。 */
        dst->type = tag & 0xffu;
        dst->stage = (tag >> 8) & 0xffu;
        dst->declared_words = adsp_rd32(e + 4u);
        dst->first_node_va = adsp_rd32(e + 8u);

        rc = adsp_walk_list(fw, fw_len, dst->first_node_va, NULL, 0u, NULL,
                            &dst->chunk_count, &source_bytes,
                            &dst->env_begin, &dst->env_end, dst->type, 0u);
        if (rc != ADSP_OK) {
            return rc;
        }
        dst->source_bytes = (uint32_t)source_bytes;
    }

    *out = tmp; /* 成功才寫回，失敗時 out 不變 */
    return ADSP_OK;
}

uint32_t adsp_region_pack(int pool, uint32_t iram_offset, uint32_t dsp_first, uint32_t dsp_last)
{
    const uint32_t stride = (pool == 1) ? ADSP_STRIDE_POOL1 : ADSP_STRIDE_POOL0;
    const uint32_t address_page = (iram_offset - stride * dsp_first) >> ADSP_PAGE_DIV_SHIFT;
    uint32_t packed;

    /*
     * 推論：規格只定義 pool 0／1，這裡把 pool 限制在 1 bit，避免非 0／1 的值
     * 蓋掉 bit 31 的啟用位。stride 的選擇仍照規格公式（pool == 1 用 2，否則 4）。
     */
    packed = (1u << 31) | (((uint32_t)pool & 1u) << ADSP_PACK_POOL_SHIFT)
           | ((address_page & ADSP_PACK_PAGE_MASK) << ADSP_PACK_PAGE_SHIFT);
    packed |= (((dsp_last >> ADSP_RANGE_DIV_SHIFT) & ADSP_PACK_RANGE_MASK) << ADSP_PACK_LAST_SHIFT)
            | (((dsp_first >> ADSP_RANGE_DIV_SHIFT) & ADSP_PACK_RANGE_MASK) << ADSP_PACK_FIRST_SHIFT);
    return packed;
}

/*
 * 規格的 slot 表。codec_mask 的 bit0 代表 codec type 0，bit1 代表 codec type 2。
 * 「0／2」兩格共用同一列。
 */
typedef struct {
    uint32_t slot;
    uint32_t codec_mask;
    uint32_t pool;
    uint32_t dsp_first;
    uint32_t dsp_last;
    uint32_t iram_offset;
} adsp_region_row;

static const adsp_region_row adsp_region_rows[] = {
    {  2u, 3u, 0u, 0x0000u, 0x07ffu, 0x10000u },
    {  3u, 3u, 0u, 0x0800u, 0x0fffu, 0x12000u },
    {  4u, 3u, 0u, 0x1000u, 0x17ffu, 0x14000u },
    {  5u, 3u, 0u, 0x1800u, 0x1fffu, 0x16000u },
    { 10u, 2u, 1u, 0x0000u, 0x172du, 0x18000u }, /* codec 2 */
    { 11u, 2u, 0u, 0x1780u, 0x187fu, 0x1af00u }, /* codec 2 */
    { 10u, 1u, 1u, 0x0000u, 0x2e6fu, 0x18000u }, /* codec 0 */
    { 11u, 1u, 0u, 0x2e80u, 0x2effu, 0x1dd00u }, /* codec 0 */
    { 12u, 3u, 1u, 0xfd80u, 0xfdffu, 0x1ff00u }
};

/*
 * 推論：文件以 [I] 推論 type 2 是 MP3、type 0 是 AAC-LC 的主要候選；
 * 本函式庫只把 codec_type 當成「哪一張表」，不依賴這個身分。
 */
int adsp_region_map(int codec_type, uint32_t out[18])
{
    uint32_t codec_bit;
    size_t i;

    if (out == NULL) {
        return ADSP_ERR_ARG;
    }
    if (codec_type == 0) {
        codec_bit = 1u;
    } else if (codec_type == 2) {
        codec_bit = 2u;
    } else {
        return ADSP_ERR_UNSUPPORTED; /* 規格只定義 type 0 與 type 2 的映射分支 */
    }

    /* 推論：規格說未列出的 slot「維持初始停用值」但沒給數值，這裡填 0。 */
    for (i = 0u; i < ADSP_REGION_SLOTS; i++) {
        out[i] = 0u;
    }

    for (i = 0u; i < sizeof adsp_region_rows / sizeof adsp_region_rows[0]; i++) {
        const adsp_region_row *row = &adsp_region_rows[i];

        if ((row->codec_mask & codec_bit) == 0u) {
            continue;
        }
        out[row->slot] = adsp_region_pack((int)row->pool, row->iram_offset, row->dsp_first, row->dsp_last);
    }
    return ADSP_OK;
}

int adsp_load_plan(const adsp_table *t, int stage, adsp_chunk *chunks, size_t cap, size_t *n)
{
    size_t written = 0u;
    uint32_t i;
    int status = ADSP_OK;
    int rc;

    if (t == NULL || chunks == NULL || n == NULL || t->fw == NULL) {
        return ADSP_ERR_ARG;
    }
    *n = 0u;

    for (i = 0u; i < t->entry_count; i++) {
        const adsp_entry *e = &t->entries[i];
        unsigned flags = ADSP_CHUNK_DEST_UNKNOWN;

        if ((int)e->stage != stage) {
            continue;
        }

        /*
         * 規格說 loader 對 type 0 的 stage 0／1 有特殊分支但沒寫細節，
         * 這裡不猜測，只標旗標並讓回傳值回報不支援。
         * 推論：文件裡的「type 0」讀成 entry 的地址空間 type；
         * 若讀成 codec type 0，判定範圍會不同，見 README 的未解問題。
         */
        if (e->type == 0u) {
            flags |= ADSP_CHUNK_BRANCH_UNKNOWN;
        }

        rc = adsp_walk_list(t->fw, t->fw_len, e->first_node_va, chunks, cap, &written,
                            NULL, NULL, NULL, NULL, e->type, flags);
        if (rc != ADSP_OK) {
            *n = written;
            return rc;
        }

        if ((flags & ADSP_CHUNK_BRANCH_UNKNOWN) != 0u) {
            status = ADSP_ERR_UNSUPPORTED;
        } else if (status == ADSP_OK) {
            status = ADSP_ERR_DEST_UNKNOWN;
        }
    }

    *n = written;
    return status;
}
