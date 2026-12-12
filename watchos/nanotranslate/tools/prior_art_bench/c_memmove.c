/* ARMv6 replacement for Apple's NEON memmove/memcpy (libsystem_platform, dyld).
 * Same contract: void *memmove(void *dst, const void *src, size_t n), returns dst,
 * handles overlap in both directions. Written for -march=armv6kz -marm; word loops
 * when src and dst share alignment, byte loops otherwise (the ARM1176 could do
 * unaligned word access with SCTLR.U=1, but the kernel setting is not settled yet). */
#include <stddef.h>
#include <stdint.h>

void *nt_memmove(void *dst, const void *src, size_t n)
{
    unsigned char *d = dst;
    const unsigned char *s = src;
    if (d == s || n == 0)
        return dst;
    if (d < s || d >= s + n) {                       /* forward */
        if ((((uintptr_t)d ^ (uintptr_t)s) & 3) == 0) {
            while (((uintptr_t)d & 3) && n) { *d++ = *s++; n--; }
            uint32_t *dw = (uint32_t *)d;
            const uint32_t *sw = (const uint32_t *)s;
            while (n >= 16) { uint32_t a = sw[0], b = sw[1], c = sw[2], e = sw[3];
                              dw[0] = a; dw[1] = b; dw[2] = c; dw[3] = e; dw += 4; sw += 4; n -= 16; }
            while (n >= 4) { *dw++ = *sw++; n -= 4; }
            d = (unsigned char *)dw; s = (const unsigned char *)sw;
        }
        while (n--) *d++ = *s++;
    } else {                                          /* backward: dst overlaps src's tail */
        d += n; s += n;
        if ((((uintptr_t)d ^ (uintptr_t)s) & 3) == 0) {
            while (((uintptr_t)d & 3) && n) { *--d = *--s; n--; }
            uint32_t *dw = (uint32_t *)d;
            const uint32_t *sw = (const uint32_t *)s;
            while (n >= 4) { *--dw = *--sw; n -= 4; }
            d = (unsigned char *)dw; s = (const unsigned char *)sw;
        }
        while (n--) *--d = *--s;
    }
    return dst;
}
