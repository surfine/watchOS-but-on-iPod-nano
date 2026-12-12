/* Host stub of QEMU's exec/memory.h: one flat "physical RAM" array
 * (mbxhost_ram, mapped at MBXHOST_RAM_BASE) behind the address_space_*
 * calls nano7_mbxr.c makes. The MBX MMU walk only accepts page-table
 * entries in 0x08000000..0x0c000000 (nano7_mbxr.c mmu_pa), so RAM sits
 * there. */
#ifndef MBXHOST_EXEC_MEMORY_H
#define MBXHOST_EXEC_MEMORY_H
#include <stdint.h>
#include <string.h>

typedef uint64_t hwaddr;
typedef struct MemTxAttrs { unsigned unspecified; } MemTxAttrs;
typedef int MemTxResult;
typedef struct AddressSpace { int dummy; } AddressSpace;
#define MEMTXATTRS_UNSPECIFIED ((MemTxAttrs){ .unspecified = 1 })
#define MEMTX_OK 0
#define MEMTX_ERROR 1

#define MBXHOST_RAM_BASE 0x08000000u
#define MBXHOST_RAM_SIZE (32u << 20)
extern uint8_t *mbxhost_ram;
extern AddressSpace address_space_memory;
extern unsigned long mbxhost_bad_access;

static inline uint8_t *mbxhost_pa(hwaddr pa, hwaddr len)
{
    if (pa < MBXHOST_RAM_BASE || pa + len > MBXHOST_RAM_BASE + MBXHOST_RAM_SIZE) {
        mbxhost_bad_access++;
        return NULL;
    }
    return mbxhost_ram + (pa - MBXHOST_RAM_BASE);
}

static inline MemTxResult address_space_read(AddressSpace *as, hwaddr pa,
                                             MemTxAttrs at, void *buf,
                                             hwaddr len)
{
    uint8_t *p = mbxhost_pa(pa, len);
    (void)as; (void)at;
    if (!p) {
        memset(buf, 0, len);
        return MEMTX_ERROR;
    }
    memcpy(buf, p, len);
    return MEMTX_OK;
}

static inline MemTxResult address_space_write(AddressSpace *as, hwaddr pa,
                                              MemTxAttrs at, const void *buf,
                                              hwaddr len)
{
    uint8_t *p = mbxhost_pa(pa, len);
    (void)as; (void)at;
    if (!p) {
        return MEMTX_ERROR;
    }
    memcpy(p, buf, len);
    return MEMTX_OK;
}

static inline uint32_t address_space_ldl_le(AddressSpace *as, hwaddr pa,
                                            MemTxAttrs at, MemTxResult *res)
{
    uint8_t b[4];
    MemTxResult r = address_space_read(as, pa, at, b, 4);
    if (res) {
        *res = r;
    }
    return (uint32_t)b[0] | (uint32_t)b[1] << 8 | (uint32_t)b[2] << 16 |
           (uint32_t)b[3] << 24;
}
#endif
