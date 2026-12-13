/*
 * adsp_fw.h — ADSP（音訊協處理器）DSP 程式載入計畫
 *
 * 規格依據（唯一）：本專案的硬體筆記（不在公開 repo） 的「DSP 韌體與共用初始化」一節，
 * 以及同目錄的 adsp-retail.py（已能解析表，本函式庫把同一套邏輯改寫成 C）。
 *
 * 本函式庫不含任何 Apple 資料：執行時由呼叫端提供使用者自己的韌體影像緩衝。
 * 零 malloc、無全域可變狀態；所有讀取都先檢查 fw_len 邊界，不越界讀。
 *
 * 規格沒給細節的地方一律回報錯誤，不猜測：
 *   - loader 對 type 0 的 stage 0／1 有特殊分支（文件只說有，沒寫細節）；
 *   - 目的地寫入位址的換算（IRAM bank 偏移、位址轉換函式）文件未給。
 * 詳見 README.md 的「未解問題」。
 */

#ifndef ADSP_FW_H
#define ADSP_FW_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ---- 回傳碼 ---- */
#define ADSP_OK                0    /* 成功 */
#define ADSP_ERR_ARG          (-1)  /* 參數為 NULL 或無效 */
#define ADSP_ERR_RANGE        (-2)  /* 位址或長度超出影像範圍（含 word 數過大） */
#define ADSP_ERR_CYCLE        (-3)  /* 節點串列的 next 指標成環 */
#define ADSP_ERR_FORMAT       (-4)  /* 表格式不合法：entry 數超過上限、空串列、累計長度溢位 */
#define ADSP_ERR_CAPACITY     (-5)  /* 呼叫端提供的 chunk 緩衝不足 */
#define ADSP_ERR_UNSUPPORTED  (-6)  /* 規格未給細節，無法實作（loader 的 type 0 stage 0/1 分支） */
#define ADSP_ERR_DEST_UNKNOWN (-7)  /* 來源側完整，但目的地寫入位址規格未給，算不出來 */

/* ---- 規格常數（全部取自 adsp-p0-protocol.md） ---- */

/* 檔案位移 = VA - ADSP_FW_BASE */
#define ADSP_FW_BASE 0x07fffc00u

/* 兩張 codec 表的位址 */
#define ADSP_TABLE_VA_TYPE2 0x08678448u
#define ADSP_TABLE_VA_TYPE0 0x08689c74u

/* entry 固定 12 bytes；節點標頭 12 bytes，之後才是來源資料 */
#define ADSP_ENTRY_SIZE 12u
#define ADSP_NODE_HEADER_SIZE 12u

/* 零 malloc 的固定上限：表頭宣告的 entry 數超過這個值就回 ADSP_ERR_FORMAT */
#define ADSP_MAX_ENTRIES 64u

/* 區段映射共 18 筆（+0x938…+0x97c） */
#define ADSP_REGION_SLOTS 18u

/* ---- chunk 旗標 ---- */

/* 目的地寫入位址無法由規格算出，dest_addr 無效（固定為 0） */
#define ADSP_CHUNK_DEST_UNKNOWN 1u

/* 該 entry 屬 type 0 的 stage 0／1，loader 有規格未給細節的特殊分支 */
#define ADSP_CHUNK_BRANCH_UNKNOWN 2u

/* ---- 資料結構 ---- */

typedef struct {
    uint32_t type;            /* entry +0 的低位元組：地址空間 type */
    uint32_t stage;           /* entry +0 的第二個位元組：stage */
    uint32_t declared_words;  /* entry +4：宣告的 word 數 */
    uint32_t first_node_va;   /* entry +8：首節點 VA */
    uint32_t chunk_count;     /* 串列節點數 = 片段數 */
    uint32_t source_bytes;    /* 各節點 count_words * 4 的加總 */
    uint32_t env_begin;       /* 來源包絡起點（檔案位移，含） */
    uint32_t env_end;         /* 來源包絡終點（檔案位移，不含） */
} adsp_entry;

typedef struct {
    const uint8_t *fw;        /* 借用呼叫端的影像緩衝，不擁有也不複製 */
    size_t fw_len;            /* 影像長度；adsp_table 存活期間 fw 必須保持有效且不變 */
    uint32_t table_va;        /* 表的 VA */
    uint32_t entry_count;     /* 表頭第一個 word */
    uint32_t entry_table_va;  /* 表頭第二個 word：entry 表的 VA */
    adsp_entry entries[ADSP_MAX_ENTRIES];
} adsp_table;

typedef struct {
    uint32_t src_off;      /* 來源檔案位移 */
    uint32_t src_len;      /* 來源長度（bytes）= 節點 count_words * 4 */
    uint32_t node_va;      /* 節點 VA */
    uint32_t start_value;  /* 節點 +0：地址運算的起始值（原始欄位，未做任何換算） */
    uint32_t dest_type;    /* 目的地地址空間 type（= entry 的 type） */
    uint32_t dest_addr;    /* 目的地寫入位址；flags 含 ADSP_CHUNK_DEST_UNKNOWN 時無效 */
    uint32_t flags;        /* ADSP_CHUNK_* */
} adsp_chunk;

/* 編譯期檢查：API 宣告用 18，實作也用 ADSP_REGION_SLOTS，兩者必須一致 */
typedef char adsp_static_assert_region_slots[(ADSP_REGION_SLOTS == 18u) ? 1 : -1];

/* ---- API ---- */

/*
 * 解析韌體裡的 DSP 表。table_va 傳 ADSP_TABLE_VA_TYPE2 或 ADSP_TABLE_VA_TYPE0。
 * 成功回 ADSP_OK 並填滿 out；失敗回錯誤碼且 out 保持不變。
 * 影像必須小於 4 GiB（位移以 uint32 表示），否則回 ADSP_ERR_RANGE。
 */
int adsp_table_parse(const uint8_t *fw, size_t fw_len, uint32_t table_va, adsp_table *out);

/*
 * 18 筆區段映射的打包公式。pool 為 0 或 1（pool 1 的 word stride 是 2 bytes，pool 0 是 4 bytes）。
 * dsp_first／dsp_last 是含首尾的 DSP word index，iram_offset 是相對 0x22020000 的 byte 位址。
 */
uint32_t adsp_region_pack(int pool, uint32_t iram_offset, uint32_t dsp_first, uint32_t dsp_last);

/*
 * 依規格的 slot 表產生 18 筆映射。codec_type 只接受 0 與 2，其他值回 ADSP_ERR_UNSUPPORTED。
 * 未在 slot 表列出的 slot 填 0（推論：初始停用值，規格未給數值）。
 * 推論：規格以 [I] 推論 type 2 是 MP3、type 0 是 AAC-LC 的主要候選；
 * 這裡只把 codec_type 當成「哪一張表」，不依賴這個身分。
 */
int adsp_region_map(int codec_type, uint32_t out[18]);

/*
 * 產生 stage 的載入計畫：依 entry 表順序、串列節點順序輸出 chunk。
 * 回傳值：
 *   ADSP_OK                每個 chunk 的來源與目的地都已確定
 *   ADSP_ERR_UNSUPPORTED   計畫含 type 0 的 stage 0／1 entry（loader 特殊分支）
 *   ADSP_ERR_DEST_UNKNOWN  來源側完整，但目的地寫入位址規格未給
 *   ADSP_ERR_CAPACITY      chunks 容量不足（*n 為已寫入的數量）
 * 非 ADSP_OK 時 chunks 仍會填好來源側欄位，但呼叫端不得直接寫入。
 */
int adsp_load_plan(const adsp_table *t, int stage, adsp_chunk *chunks, size_t cap, size_t *n);

#ifdef __cplusplus
}
#endif

#endif /* ADSP_FW_H */
