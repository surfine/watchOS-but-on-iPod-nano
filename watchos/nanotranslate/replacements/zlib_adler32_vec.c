/* ARMv6 replacement for Apple libz's NEON `adler32_vec` (ARM-mode hand-written asm
 * in watchOS 2.x libz.1.dylib). Contract read from its only call site, the tail of
 * adler32(): r0 = adler (low half, < BASE), r1 = sum2 (< BASE), r2 = buf, r3 = len,
 * returns (sum2 << 16) | adler. Reduction without division, as zlib's NO_DIVIDE
 * MOD28/MOD macros (zlib adler32.c, Mark Adler, zlib licence). */
#define BASE 65521U
#define NMAX 5552
#define CHOP(a) do { unsigned int t_ = (a) >> 16; (a) &= 0xffffU; (a) += (t_ << 4) - t_; } while (0)
#define MOD(a) do { CHOP(a); CHOP(a); if ((a) >= BASE) (a) -= BASE; } while (0)

unsigned int nt_zlib_adler32_vec(unsigned int adler, unsigned int sum2, const unsigned char *buf, int len)
{
    while (len > 0) {
        int n = len < NMAX ? len : NMAX;
        len -= n;
        while (n >= 4) {
            adler += buf[0]; sum2 += adler;
            adler += buf[1]; sum2 += adler;
            adler += buf[2]; sum2 += adler;
            adler += buf[3]; sum2 += adler;
            buf += 4; n -= 4;
        }
        while (n--) { adler += *buf++; sum2 += adler; }
        MOD(adler);
        MOD(sum2);
    }
    return adler | (sum2 << 16);
}
