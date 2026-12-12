/* ngsl_cache.c — load precompiled ngsl programs. See ngsl_cache.h and FORMAT.md. */
#include "ngsl_cache.h"

#include <stdlib.h>
#include <string.h>

/* ------------------------------------------------------------ SHA-256 (FIPS 180-4) */
static const uint32_t K256[64] = {
    0x428a2f98,0x71374491,0xb5c0fbcf,0xe9b5dba5,0x3956c25b,0x59f111f1,0x923f82a4,0xab1c5ed5,
    0xd807aa98,0x12835b01,0x243185be,0x550c7dc3,0x72be5d74,0x80deb1fe,0x9bdc06a7,0xc19bf174,
    0xe49b69c1,0xefbe4786,0x0fc19dc6,0x240ca1cc,0x2de92c6f,0x4a7484aa,0x5cb0a9dc,0x76f988da,
    0x983e5152,0xa831c66d,0xb00327c8,0xbf597fc7,0xc6e00bf3,0xd5a79147,0x06ca6351,0x14292967,
    0x27b70a85,0x2e1b2138,0x4d2c6dfc,0x53380d13,0x650a7354,0x766a0abb,0x81c2c92e,0x92722c85,
    0xa2bfe8a1,0xa81a664b,0xc24b8b70,0xc76c51a3,0xd192e819,0xd6990624,0xf40e3585,0x106aa070,
    0x19a4c116,0x1e376c08,0x2748774c,0x34b0bcb5,0x391c0cb3,0x4ed8aa4a,0x5b9cca4f,0x682e6ff3,
    0x748f82ee,0x78a5636f,0x84c87814,0x8cc70208,0x90befffa,0xa4506ceb,0xbef9a3f7,0xc67178f2 };
#define ROR(x, n) (((x) >> (n)) | ((x) << (32 - (n))))
static void sha_block(uint32_t h[8], const unsigned char *p) {
    uint32_t w[64], a, b, c, d, e, f, g, k, t1, t2;
    for (int i = 0; i < 16; i++) w[i] = (uint32_t)p[4*i] << 24 | (uint32_t)p[4*i+1] << 16 | (uint32_t)p[4*i+2] << 8 | p[4*i+3];
    for (int i = 16; i < 64; i++) {
        uint32_t s0 = ROR(w[i-15], 7) ^ ROR(w[i-15], 18) ^ (w[i-15] >> 3), s1 = ROR(w[i-2], 17) ^ ROR(w[i-2], 19) ^ (w[i-2] >> 10);
        w[i] = w[i-16] + s0 + w[i-7] + s1;
    }
    a = h[0]; b = h[1]; c = h[2]; d = h[3]; e = h[4]; f = h[5]; g = h[6]; k = h[7];
    for (int i = 0; i < 64; i++) {
        t1 = k + (ROR(e, 6) ^ ROR(e, 11) ^ ROR(e, 25)) + ((e & f) ^ (~e & g)) + K256[i] + w[i];
        t2 = (ROR(a, 2) ^ ROR(a, 13) ^ ROR(a, 22)) + ((a & b) ^ (a & c) ^ (b & c));
        k = g; g = f; f = e; e = d + t1; d = c; c = b; b = a; a = t1 + t2;
    }
    h[0] += a; h[1] += b; h[2] += c; h[3] += d; h[4] += e; h[5] += f; h[6] += g; h[7] += k;
}
void ngsl_sha256(const void *data, size_t n, unsigned char out[32]) {
    uint32_t h[8] = { 0x6a09e667,0xbb67ae85,0x3c6ef372,0xa54ff53a,0x510e527f,0x9b05688c,0x1f83d9ab,0x5be0cd19 };
    const unsigned char *p = (const unsigned char *)data;
    size_t i = 0;
    for (; i + 64 <= n; i += 64) sha_block(h, p + i);
    unsigned char t[128]; size_t r = n - i;
    memcpy(t, p + i, r); t[r] = 0x80;
    size_t tl = r + 1 + 8 <= 64 ? 64 : 128;
    memset(t + r + 1, 0, tl - r - 1);
    uint64_t bits = (uint64_t)n * 8;
    for (int k = 0; k < 8; k++) t[tl - 1 - k] = (unsigned char)(bits >> (8 * k));
    sha_block(h, t); if (tl == 128) sha_block(h, t + 64);
    for (int k = 0; k < 8; k++) { out[4*k] = (unsigned char)(h[k] >> 24); out[4*k+1] = (unsigned char)(h[k] >> 16); out[4*k+2] = (unsigned char)(h[k] >> 8); out[4*k+3] = (unsigned char)h[k]; }
}

/* ------------------------------------------------------------ converter id */
/* NGSL_CONVERTER_SHA: 64 hex digits, SHA-256 of ngsl.h + ngsl.c + ngsl_cache.h + ngsl_cache.c,
 * passed by the build (tools/converter_id.sh). Without it the id is all zero and no blob
 * is ever accepted: the runtime compiler handles everything. */
static unsigned char g_conv[32]; static int g_conv_done;
static __attribute__((unused)) int hexv(char c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1; }
const unsigned char *ngsl_converter_id(void) {
    if (!g_conv_done) {
#ifdef NGSL_CONVERTER_SHA
        const char *s = NGSL_CONVERTER_SHA;
        for (int i = 0; i < 32; i++) {
            int a = hexv(s[2*i]), b = a < 0 ? -1 : hexv(s[2*i+1]);
            if (a < 0 || b < 0) { memset(g_conv, 0, 32); break; }
            g_conv[i] = (unsigned char)(a << 4 | b);
        }
#endif
        g_conv_done = 1;
    }
    return g_conv;
}

/* ------------------------------------------------------------ blob */
__attribute__((weak)) const unsigned char ngsl_cache_blob[1] = { 0 };
__attribute__((weak)) const unsigned ngsl_cache_blob_len = 0;
int ngsl_cache_disable;
unsigned (*ngsl_cache_clock)(void); unsigned ngsl_cache_tpu = 1;

static const unsigned char *g_blob; static uint32_t g_len, g_n, g_eoff;
static ngsl_cache_stats g_st; static int g_tried;

static uint32_t rd32(const unsigned char *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }
static uint32_t fnv32(const unsigned char *p, size_t n) { uint32_t h = 2166136261u; for (size_t i = 0; i < n; i++) { h ^= p[i]; h *= 16777619u; } return h; }

int ngsl_cache_attach(const void *blob, size_t len) {
    const unsigned char *b = (const unsigned char *)blob;
    g_blob = NULL; g_st.attached = 0;
    int why = 0;
    if (!b || len < NGSB_HEADER_SIZE || memcmp(b, "NGSB", 4) || (b[4] | b[5] << 8) != NGSB_VERSION || (b[6] | b[7] << 8) != NGSB_HEADER_SIZE) why = 1;
    else if (rd32(b + 20) != NGSB_ABI_TAG) why = 2;
    else {
        const unsigned char *cid = ngsl_converter_id(); int zero = 1;
        for (int i = 0; i < 32; i++) zero &= cid[i] == 0;
        if (zero || memcmp(b + 24, cid, 32)) why = 3;
        else {
            unsigned char h[NGSB_HEADER_SIZE]; memcpy(h, b, NGSB_HEADER_SIZE); memset(h + 116, 0, 4);
            if (fnv32(h, NGSB_HEADER_SIZE) != rd32(b + 116)) why = 4;
            else {
                uint32_t tot = rd32(b + 8), n = rd32(b + 12), eo = rd32(b + 16);
                if (tot != len || eo < NGSB_HEADER_SIZE || n > (tot - eo) / NGSB_ENTRY_SIZE) why = 5;
                else { g_blob = b; g_len = tot; g_n = n; g_eoff = eo; }
            }
        }
    }
    g_st.reject_reason = (unsigned)why; g_st.attached = why == 0; g_st.entries = why ? 0 : g_n;
    return why;
}

ngsl_shader *ngsl_cache_load_record(const unsigned char *r, uint32_t len, int stage) {
    if (len < NGSB_REC_SIZE || memcmp(r, "NGSP", 4) || r[4] != stage || r[5] != 1) return NULL;
    int ncode = (int)rd32(r + 8), nregs = (int)rd32(r + 12), entry = (int)rd32(r + 16);
    int na = r[20] | r[21] << 8, nu = r[22] | r[23] << 8, nv = r[24] | r[25] << 8;
    if (ncode <= 0 || nregs <= 0 || ncode > 65535 || nregs > 65535 || na > NGSL_MAX_IFACE || nu > NGSL_MAX_IFACE || nv > NGSL_MAX_IFACE) return NULL;
    uint32_t co = rd32(r + 64), xo = rd32(r + 68), io = rd32(r + 72), vo = rd32(r + 76), lo = rd32(r + 80), ll = rd32(r + 84);
    uint64_t need[5][2] = { { co, (uint64_t)ncode * sizeof(ngsl_ins) }, { xo, (uint64_t)ncode }, { io, (uint64_t)nregs * 4 },
                            { vo, (uint64_t)(na + nu + nv) * sizeof(ngsl_var) }, { lo, (uint64_t)ll + 1 } };
    for (int i = 0; i < 5; i++) if (need[i][0] < NGSB_REC_SIZE || need[i][0] + need[i][1] > len) return NULL;
    if ((co | io | vo) & 3) return NULL;           /* borrowed arrays must be 4-aligned in the blob */
    if (r[lo + ll] != 0) return NULL;
    ngsl_shader *s = (ngsl_shader *)calloc(1, sizeof *s);
    if (!s) return NULL;
    s->stage = stage; s->ok = 1; s->borrowed = 1;
    s->writes_fragdata = r[6]; s->uses_discard = r[7];
    s->ncode = ncode; s->nregs = nregs; s->entry = entry;
    s->nattribs = na; s->nuniforms = nu; s->nvaryings = nv;
    int *bo[7] = { &s->pos_off, &s->psize_off, &s->fragcolor_off, &s->fragdata_off, &s->fragcoord_off, &s->frontfacing_off, &s->pointcoord_off };
    for (int i = 0; i < 7; i++) *bo[i] = (int)rd32(r + 28 + 4 * i);
    memcpy(&s->phash, r + 56, 8);
    s->code = (ngsl_ins *)(r + co);
    s->xop = (uint8_t *)(r + xo);
    s->init = (float *)(r + io);
    ngsl_var *v = (ngsl_var *)(r + vo);
    s->attribs = v; s->uniforms = v + na; s->varyings = v + na + nu;
    s->log = (char *)(r + lo);
    if (ngsl_check_loaded(s)) { free(s); return NULL; }
    ngsl_attach_aot(s);
    return s;
}

ngsl_shader *ngsl_cache_lookup(int stage, const char *src) {
    if (!g_tried) { g_tried = 1; if (!ngsl_cache_disable && ngsl_cache_blob_len) ngsl_cache_attach(ngsl_cache_blob, ngsl_cache_blob_len); }
    if (!g_blob || ngsl_cache_disable) return NULL;
    unsigned t0 = ngsl_cache_clock ? ngsl_cache_clock() : 0;
    unsigned char h[32]; ngsl_sha256(src, strlen(src), h);
    unsigned t1 = ngsl_cache_clock ? ngsl_cache_clock() : 0;
    g_st.hash_us += (t1 - t0) / ngsl_cache_tpu;
    uint32_t lo = 0, hi = g_n;
    const unsigned char *e = NULL;
    while (lo < hi) {
        uint32_t mid = (lo + hi) / 2; const unsigned char *m = g_blob + g_eoff + (size_t)mid * NGSB_ENTRY_SIZE;
        int c = memcmp(h, m, 32);
        if (!c) { e = m; break; }
        if (c < 0) hi = mid; else lo = mid + 1;
    }
    if (!e) { g_st.misses++; return NULL; }
    uint32_t off = rd32(e + 32), len = rd32(e + 36), fnv = rd32(e + 40), st = rd32(e + 44);
    if ((int)st != stage) { g_st.stage_mismatch++; return NULL; }
    if (off < g_eoff + g_n * NGSB_ENTRY_SIZE || (uint64_t)off + len > g_len || (off & 7) || fnv32(g_blob + off, len) != fnv) { g_st.bad_records++; return NULL; }
    ngsl_shader *s = ngsl_cache_load_record(g_blob + off, len, stage);
    if (!s) { g_st.bad_records++; return NULL; }
    g_st.hits++;
    g_st.load_us += ((ngsl_cache_clock ? ngsl_cache_clock() : 0) - t1) / ngsl_cache_tpu;
    return s;
}

ngsl_cache_stats ngsl_cache_get_stats(void) { return g_st; }
