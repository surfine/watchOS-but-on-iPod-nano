/* NanoTranslate runtime: VFPv4 fused multiply-add on binary64 for an ARMv6 VFPv2 core.
 *
 * ARMv7 VFMA/VFMS/VFNMA/VFNMS.F64 round once; VFPv2 has no fused op, so this computes
 * addend + op1 * op2 exactly in integers (106-bit product, 128-bit sum) and rounds once,
 * following ARMv7 FPMulAdd: NaN priority (signalling before quiet; addend, op1, op2),
 * default NaN for inf*0 even with a quiet NaN addend, FPSCR.DN, FPSCR.FZ (denormal
 * inputs and tiny-before-rounding results become signed zero), FPSCR.RMode, and the
 * sign of exact zeros. Cumulative exception flags in FPSCR are not updated.
 *
 * Integer code only (built with -mgeneral-regs-only): the asm entry __nt_fma64 in
 * xlate.RUNTIME_S saves every register and the flags around the call.
 * Regenerate runtime_fma64.s with tools/build_runtime.sh after editing.
 */
#include <stdint.h>

typedef struct { uint64_t hi, lo; } u128;

static int clz64(uint64_t x) {
    uint32_t h = (uint32_t)(x >> 32);
    return h ? __builtin_clz(h) : 32 + __builtin_clz((uint32_t)x);
}

static int clz128(u128 x) { return x.hi ? clz64(x.hi) : 64 + clz64(x.lo); }

static u128 mul64(uint64_t a, uint64_t b) {
    uint64_t a0 = (uint32_t)a, a1 = a >> 32, b0 = (uint32_t)b, b1 = b >> 32;
    uint64_t p00 = a0 * b0, p01 = a0 * b1, p10 = a1 * b0, p11 = a1 * b1;
    uint64_t mid = (p00 >> 32) + (uint32_t)p01 + (uint32_t)p10;
    u128 r;
    r.lo = (mid << 32) | (uint32_t)p00;
    r.hi = p11 + (p01 >> 32) + (p10 >> 32) + (mid >> 32);
    return r;
}

static u128 shl128(u128 x, int n) {
    u128 r;
    if (n == 0) return x;
    if (n >= 128) { r.hi = r.lo = 0; return r; }
    if (n >= 64) { r.hi = x.lo << (n - 64); r.lo = 0; return r; }
    r.hi = (x.hi << n) | (x.lo >> (64 - n));
    r.lo = x.lo << n;
    return r;
}

/* shift right; every bit shifted out is OR-ed into bit 0 (sticky) */
static u128 shr128_jam(u128 x, int n) {
    u128 r;
    if (n == 0) return x;
    if (n >= 128) { r.hi = 0; r.lo = (x.hi | x.lo) != 0; return r; }
    if (n >= 64) {
        uint64_t lost = (n == 64) ? x.lo : (x.lo | (x.hi << (128 - n)));
        r.lo = (n == 64) ? x.hi : (x.hi >> (n - 64));
        r.hi = 0;
        r.lo |= lost != 0;
        return r;
    }
    r.lo = (x.lo >> n) | (x.hi << (64 - n)) | ((x.lo << (64 - n)) != 0);
    r.hi = x.hi >> n;
    return r;
}

static u128 add128(u128 a, u128 b) {
    u128 r;
    r.lo = a.lo + b.lo;
    r.hi = a.hi + b.hi + (r.lo < a.lo);
    return r;
}

static u128 sub128(u128 a, u128 b) {
    u128 r;
    r.lo = a.lo - b.lo;
    r.hi = a.hi - b.hi - (a.lo < b.lo);
    return r;
}

static int lt128(u128 a, u128 b) { return a.hi < b.hi || (a.hi == b.hi && a.lo < b.lo); }

#define SIGN 0x8000000000000000ull
#define EXPM 0x7ff0000000000000ull
#define FRAC 0x000fffffffffffffull
#define QBIT 0x0008000000000000ull
#define DEFAULT_NAN 0x7ff8000000000000ull
#define INF 0x7ff0000000000000ull

static int is_nan(uint64_t x) { return (x & EXPM) == EXPM && (x & FRAC); }
static int is_snan(uint64_t x) { return is_nan(x) && !(x & QBIT); }
static int is_inf(uint64_t x) { return (x & ~SIGN) == INF; }
static int is_zero(uint64_t x) { return (x & ~SIGN) == 0; }

/* round the exact value (-1)^s * r * 2^e (r != 0) to binary64 */
static uint64_t round_pack(uint64_t s, u128 r, int e, uint32_t fpscr) {
    int rmode = (fpscr >> 22) & 3;
    int msb = 127 - clz128(r);
    int E = msb + e + 1023;            /* biased exponent if normal */
    uint64_t sign = s ? SIGN : 0;
    if (E < 1 && (fpscr & (1u << 24)))  /* FZ: tiny before rounding -> signed zero */
        return sign;
    int shift = msb - 52 + (E < 1 ? 1 - E : 0);   /* bits below the kept mantissa */
    uint64_t m, half = 0, sticky = 0;
    if (shift <= 0) {
        m = shl128(r, -shift).lo;
    } else if (shift > 128) {
        m = 0;
        sticky = 1;
    } else {
        if (shift == 128) m = 0;
        else if (shift >= 64) m = r.hi >> (shift - 64);
        else m = (r.lo >> shift) | (r.hi << (64 - shift));
        u128 low = shl128(r, 128 - shift);   /* the dropped bits, moved to the top */
        half = low.hi >> 63;
        sticky = ((low.hi << 1) | low.lo) != 0;
    }
    int up = 0;
    if (half || sticky) {
        switch (rmode) {
        case 0: up = half && (sticky || (m & 1)); break;
        case 1: up = !s; break;
        case 2: up = s; break;
        default: up = 0;
        }
    }
    m += up;
    uint64_t Ef = E < 1 ? 0 : (uint64_t)E;
    if (Ef && m >> 53) { m >>= 1; Ef++; }
    if (Ef >= 2047) {                   /* overflow */
        if (rmode == 0 || (rmode == 1 && !s) || (rmode == 2 && s)) return sign | INF;
        return sign | 0x7fefffffffffffffull;
    }
    if (Ef == 0)   /* subnormal (m < 2^52), or rounded up into the smallest normal (m == 2^52) */
        return sign | m;
    return sign | (((Ef - 1) << 52) + m);
}

/* unpack a finite nonzero operand: value = mant * 2^exp, mant normalised to [2^52, 2^53) */
static void unpack(uint64_t x, uint64_t *mant, int *exp) {
    int be = (int)((x >> 52) & 0x7ff);
    uint64_t f = x & FRAC;
    if (be == 0) {
        int sh = clz64(f) - 11;
        *mant = f << sh;
        *exp = 1 - 1075 - sh;
    } else {
        *mant = f | (1ull << 52);
        *exp = be - 1075;
    }
}

/* buf[0] = addend (in) / result (out), buf[1] = op1, buf[2] = op2.
   op bit 0: negate op1 (VFMS, VFNMA); bit 1: negate the addend (VFNMA, VFNMS). */
void nt_fma64_c(uint32_t op, uint64_t *buf, uint32_t fpscr) {
    uint64_t a = buf[0], n = buf[1], m = buf[2];
    int dn = (fpscr >> 25) & 1, fz = (fpscr >> 24) & 1, rmode = (fpscr >> 22) & 3;
    if (op & 1) n ^= SIGN;
    if (op & 2) a ^= SIGN;
    if (fz) {   /* denormal inputs -> signed zero */
        if (!(a & EXPM) && (a & FRAC)) a &= SIGN;
        if (!(n & EXPM) && (n & FRAC)) n &= SIGN;
        if (!(m & EXPM) && (m & FRAC)) m &= SIGN;
    }
    int infzero = (is_inf(n) && is_zero(m)) || (is_zero(n) && is_inf(m));
    if (is_nan(a) || is_nan(n) || is_nan(m)) {
        uint64_t r;
        if (is_snan(a)) r = a;
        else if (is_snan(n)) r = n;
        else if (is_snan(m)) r = m;
        else if (infzero) r = DEFAULT_NAN;   /* qNaN addend + inf*0: invalid */
        else if (is_nan(a)) r = a;
        else if (is_nan(n)) r = n;
        else r = m;
        buf[0] = dn ? DEFAULT_NAN : (r | QBIT);
        return;
    }
    uint64_t sp = (n ^ m) & SIGN, sa = a & SIGN;
    int infp = is_inf(n) || is_inf(m), zerop = is_zero(n) || is_zero(m);
    if (infzero || (is_inf(a) && infp && sa != sp)) { buf[0] = DEFAULT_NAN; return; }
    if (is_inf(a)) { buf[0] = a; return; }
    if (infp) { buf[0] = sp | INF; return; }
    if (zerop && is_zero(a)) {
        buf[0] = (sa == sp) ? sa : (rmode == 2 ? SIGN : 0);
        return;
    }
    if (zerop) { buf[0] = a; return; }           /* a + 0: exact */
    uint64_t mn, mm, ma;
    int en, em, ea;
    unpack(n, &mn, &en);
    unpack(m, &mm, &em);
    u128 P = shl128(mul64(mn, mm), 19);          /* < 2^125 */
    int eP = en + em - 19;
    if (is_zero(a)) {
        buf[0] = round_pack(sp != 0, P, eP, fpscr);
        return;
    }
    unpack(a, &ma, &ea);
    u128 A = { ma << 8, 0 };                     /* ma * 2^72: < 2^125 */
    int eA = ea - 72;
    int e;
    if (eP >= eA) { A = shr128_jam(A, eP - eA > 200 ? 200 : eP - eA); e = eP; }
    else { P = shr128_jam(P, eA - eP > 200 ? 200 : eA - eP); e = eA; }
    u128 R;
    uint64_t s;
    if (sp == sa) { R = add128(P, A); s = sp; }
    else if (lt128(P, A)) { R = sub128(A, P); s = sa; }
    else { R = sub128(P, A); s = sp; }
    if (!R.hi && !R.lo) { buf[0] = rmode == 2 ? SIGN : 0; return; }
    buf[0] = round_pack(s != 0, R, e, fpscr);
}
