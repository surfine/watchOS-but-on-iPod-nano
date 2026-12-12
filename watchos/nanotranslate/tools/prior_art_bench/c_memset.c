/* ARMv6 replacement for Apple's NEON memset (libsystem_platform, Swift variant).
 * void *memset(void *dst, int c, size_t n), returns dst. */
#include <stddef.h>
#include <stdint.h>

void *nt_memset(void *dst, int c, size_t n)
{
    unsigned char *d = dst;
    uint32_t v = (unsigned char)c;
    v |= v << 8;
    v |= v << 16;
    while (((uintptr_t)d & 3) && n) { *d++ = (unsigned char)c; n--; }
    uint32_t *dw = (uint32_t *)d;
    while (n >= 16) { dw[0] = v; dw[1] = v; dw[2] = v; dw[3] = v; dw += 4; n -= 16; }
    while (n >= 4) { *dw++ = v; n -= 4; }
    d = (unsigned char *)dw;
    while (n--) *d++ = (unsigned char)c;
    return dst;
}
