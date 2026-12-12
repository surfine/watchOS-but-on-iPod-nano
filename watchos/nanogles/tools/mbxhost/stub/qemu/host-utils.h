/* Host stub of QEMU's qemu/host-utils.h (the two helpers nano7_mbxr.c uses). */
#ifndef MBXHOST_QEMU_HOST_UTILS_H
#define MBXHOST_QEMU_HOST_UTILS_H
#include <stdint.h>
static inline int ctpop32(uint32_t v) { return __builtin_popcount(v); }
static inline int ctz32(uint32_t v) { return v ? __builtin_ctz(v) : 32; }
#endif
