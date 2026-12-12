/* ng_mbx.c - user-space client of AppleMBXDevice (newer, ios_ver>1 path) and the MBX
 * self-test (probe word "mbxq", MBX-PLAN.md M2a): one textured, modulated, bilinear quad
 * submitted through the kernel's cmdType 10 scene path, read back, hashed. The hash must
 * equal tools/mbxhost's "[G]" line (same words, same renderer in NanoEmu).
 * Protocol (AppleMBXDevice.cpp): shared client type 0 (sel 0 token, 3 alloc surface,
 * 5 free, 10 FinishSurface), context client type 1 (sel 0 bind, 2 get command buffer,
 * 3 submit). The kernel does not patch addresses: the target VA goes in the header,
 * the texture VA in layer word 1. Emulator only (D-011); nothing here is checked on hardware. */
#include <stdint.h>
#include "ngl_mbx_ta.h"

#define RTLD_DEFAULT ((void *)-2)
extern void *dlsym(void *, const char *);

typedef int (*call_t)(unsigned, uint32_t, const uint64_t *, uint32_t, const void *, unsigned long,
                      uint64_t *, uint32_t *, void *, unsigned long *);

static unsigned g_sh, g_cx;
static call_t g_call;
static void (*g_log)(const char *);

static void say(const char *a, uint32_t v)
{
    char b[160]; unsigned n = 0, i;
    static const char hx[] = "0123456789abcdef";
    while (a[n] && n < 140) { b[n] = a[n]; n++; }
    for (i = 0; i < 8; i++) b[n++] = hx[(v >> (28 - 4 * i)) & 15];
    b[n] = 0;
    if (g_log) g_log(b);
}

static int ngm_open(void)
{
    if (g_cx) return 1;
    unsigned (*matching)(const char *) = (unsigned (*)(const char *))dlsym(RTLD_DEFAULT, "IOServiceMatching");
    unsigned (*getsvc)(unsigned, unsigned) = (unsigned (*)(unsigned, unsigned))dlsym(RTLD_DEFAULT, "IOServiceGetMatchingService");
    int (*svcopen)(unsigned, unsigned, unsigned, unsigned *) =
        (int (*)(unsigned, unsigned, unsigned, unsigned *))dlsym(RTLD_DEFAULT, "IOServiceOpen");
    unsigned *self_port = (unsigned *)dlsym(RTLD_DEFAULT, "mach_task_self_");
    g_call = (call_t)dlsym(RTLD_DEFAULT, "IOConnectCallMethod");
    if (!matching || !getsvc || !svcopen || !self_port || !g_call) { say("[MBXQ] IOKit symbols missing ", 0); return 0; }
    unsigned dict = matching("AppleMBXDevice");
    unsigned svc = dict ? getsvc(0, dict) : 0;
    if (!svc) { say("[MBXQ] AppleMBXDevice not found ", 0); return 0; }
    int kr = svcopen(svc, *self_port, 0, &g_sh);
    if (kr) { say("[MBXQ] open shared kr=", (uint32_t)kr); return 0; }
    kr = svcopen(svc, *self_port, 1, &g_cx);
    if (kr) { say("[MBXQ] open context kr=", (uint32_t)kr); g_cx = 0; return 0; }
    uint64_t tok = 0; uint32_t one = 1, zero = 0;
    kr = g_call(g_sh, 0, 0, 0, 0, 0, &tok, &one, 0, 0);
    if (!kr) kr = g_call(g_cx, 0, &tok, 1, 0, 0, 0, &zero, 0, 0);
    if (kr) { say("[MBXQ] token/bind kr=", (uint32_t)kr); g_cx = 0; return 0; }
    return 1;
}

/* sel 3: out = [surfID, 0, gpuVA, syncPtr, userVA] */
static int ngm_surface(uint32_t bytes, uint32_t out[5])
{
    uint64_t in[2] = { bytes, 1 };
    unsigned long sz = 20; uint32_t zero = 0;
    int kr = g_call(g_sh, 3, in, 2, 0, 0, 0, &zero, out, &sz);
    if (kr || sz < 20 || !out[0] || !out[2] || !out[4]) { say("[MBXQ] alloc surface kr=", (uint32_t)kr); return 0; }
    return 1;
}

static void ngm_scalar(unsigned c, uint32_t sel, uint64_t a)
{
    uint32_t zero = 0;
    g_call(c, sel, &a, 1, 0, 0, 0, &zero, 0, 0);
}

void ngm_selftest(void (*log)(const char *line))
{
    enum { W = 240, H = 240 };
    static uint8_t img[314 * 314 * 4];
    uint32_t tex[5], rt[5], w0, w1, i;
    uint64_t buf = 0, next = 0, z = 0;
    uint32_t one = 1;
    ngm_quad q;

    g_log = log;
    if (!ngm_open()) return;
    if (!ngm_surface(512u * 512u * 4u, tex)) return;
    if (!ngm_surface(W * H * 4u, rt)) { ngm_scalar(g_sh, 5, tex[0]); return; }
    say("[MBXQ] tex gpuVA=", tex[2]);
    say("[MBXQ] rt gpuVA=", rt[2]);

    ngm_selftest_image(img);
    ngm_selftest_quad(&q);
    ngm_pot_copy((uint32_t *)(uintptr_t)tex[4], img, 314, 314);
    ngm_layer_pot(314, 314, tex[2], &w0, &w1);
    for (i = 0; i < W * H; i++) ((uint32_t *)(uintptr_t)rt[4])[i] = 0xdeadbeefu;  /* pool surfaces are not zeroed */

    int kr = g_call(g_cx, 2, 0, 0, 0, 0, &buf, &one, 0, 0);
    if (kr || buf < 0x1000u) { say("[MBXQ] get cmdbuf kr=", (uint32_t)kr); goto out; }
    {
        uint32_t *cmd = (uint32_t *)(uintptr_t)buf, *pkt = cmd + 4, *cc = pkt + 7, *ta = cc + 0x90 / 4;
        for (i = 0; i < 0x90 / 4; i++) cc[i] = 0;
        cc[0x14 / 4] = 0xe;                 /* PBE ARGB8888 linear */
        cc[0x18 / 4] = rt[2];               /* target GPU VA */
        cc[0x1c / 4] = W;                   /* stride, 32-bit words */
        cc[0x20 / 4] = (W - 1u) << 16;
        cc[0x24 / 4] = (H - 1u) << 16;
        cc[0x3c / 4] = W << 16;
        cc[0x40 / 4] = H << 16;
        cc[0x44 / 4] = cc[0x48 / 4] = 0x3727c5acu;
        cc[0x60 / 4] = 0x01000000u;         /* background, as mbxhost BG_ARGB */
        cc[0x7c / 4] = ((H / 16u - 1u) << 16) | (W / 8u - 1u);
        cc[0x8c / 4] = 2;                   /* clear, do not preserve */
        uint32_t n = ngm_build_ta(ta, &q, w0, w1, 314.f / 512, 314.f / 512, 1);
        pkt[1] = 10; pkt[3] = 2; pkt[4] = 2; pkt[5] = tex[0]; pkt[6] = rt[0];
        pkt[2] = 0x90u + 4u * n;
        pkt[0] = 16u + 8u + pkt[2];
        cmd[1] = 20u + 8u + pkt[2];
        say("[MBXQ] submit words=", n);
    }
    kr = g_call(g_cx, 3, &z, 1, 0, 0, &next, &one, 0, 0);
    if (kr) { say("[MBXQ] submit kr=", (uint32_t)kr); goto out; }
    ngm_scalar(g_sh, 10, rt[0]);            /* FinishSurface: wait for the ISP, clean+invalidate L1 */
    {
        const uint32_t *p = (const uint32_t *)(uintptr_t)rt[4];
        uint32_t beef = 0;
        for (i = 0; i < W * H; i++) beef += p[i] == 0xdeadbeefu;
        say("[MBXQ] untouched px=", beef);
        say("[MBXQ] px(0,0)=", p[0]);
        say("[MBXQ] px(120,120)=", p[120 * W + 120]);
        say("[MBXQ] px(239,239)=", p[W * H - 1]);
        say("[MBXQ] fnv=", ngm_fnv(p, W * H));
    }
out:
    ngm_scalar(g_sh, 5, tex[0]);
    ngm_scalar(g_sh, 5, rt[0]);
}

/* ------------------------------------------------- M2b: ngl offload hook (probe words "mbx", "mbxchk") */
#include "ngl.h"

static uint32_t s_tex[5], s_texbytes, s_rt[5], s_rtbytes;
static volatile int s_lock;
static unsigned long long (*s_now)(void);
static unsigned s_tpu = 24;                 /* mach ticks per microsecond */
int ngm_keep_rt;                            /* probe word "mbxrt": keep the kernel's RT boost */
static int s_rt_fixed;
/* AppleMBXDevice gives the first context that submits a time-constraint (RT) policy on the
 * submitting thread (meant for the compositor; AppleMBXDevice.cpp ~1903). Here that is a
 * Carousel drawing thread, so put it back to the standard policy after the first submit. */
static void ngm_unboost(void)
{
    if (s_rt_fixed || ngm_keep_rt) return;
    s_rt_fixed = 1;
    unsigned (*self)(void) = (unsigned (*)(void))dlsym(RTLD_DEFAULT, "mach_thread_self");
    int (*set)(unsigned, int, int *, unsigned) = (int (*)(unsigned, int, int *, unsigned))dlsym(RTLD_DEFAULT, "thread_policy_set");
    if (!self || !set) { say("[MBX] thread_policy_set missing ", 0); return; }
    int dummy = 0;
    int kr = set(self(), 1 /* THREAD_STANDARD_POLICY */, &dummy, 0);
    say("[MBX] submit thread back to standard policy kr=", (uint32_t)kr);
}
static unsigned s_up_gen, s_up_surf, s_up_full, s_up_hits;   /* texture upload cache */
static int s_up_w, s_up_h;
static unsigned long s_n, s_us_up, s_us_gpu, s_us_copy, s_bad, s_ringbad, s_cmp, s_us_cpu;

static unsigned ngm_us(unsigned long long a, unsigned long long b) { return (unsigned)((b - a) / s_tpu); }

static int ngm_ensure(uint32_t s[5], uint32_t *have, uint32_t bytes)
{
    if (*have >= bytes) return 1;
    if (*have) { ngm_scalar(g_sh, 10, s[0]); ngm_scalar(g_sh, 5, s[0]); *have = 0; }
    if (!ngm_surface(bytes, s)) return 0;
    *have = bytes;
    return 1;
}

static void ngm_report(const char *why)
{
    say(why, (uint32_t)s_n);
    say("[MBX]   avg us upload=", s_n ? (uint32_t)(s_us_up / s_n) : 0);
    say("[MBX]   uploads skipped (same texture)=", s_up_hits);
    say("[MBX]   avg us scene+wait=", s_n ? (uint32_t)(s_us_gpu / s_n) : 0);
    say("[MBX]   avg us copy=", s_n ? (uint32_t)(s_us_copy / s_n) : 0);
    say("[MBX]   offered=", (uint32_t)ngl_mbx_stats[0]);
    say("[MBX]   drawn=", (uint32_t)ngl_mbx_stats[1]);
    say("[MBX]   hook rejected=", (uint32_t)ngl_mbx_stats[2]);
    say("[MBX]   compared=", (uint32_t)s_cmp);
    say("[MBX]   avg us CPU raster (compared)=", s_cmp ? (uint32_t)(s_us_cpu / s_cmp) : 0);
    say("[MBX]   compared max>1=", (uint32_t)s_bad);
    say("[MBX]   compared ring changed=", (uint32_t)s_ringbad);
}

static int ngm_hw_draw(const ngl_mbx_quad *q, int copy)
{
    if (q->dw > 1024 || q->dh > 1024 || q->dw < 8 || q->dh < 16) return 0;
    while (__sync_lock_test_and_set(&s_lock, 1)) { }
    int ok = 0;
    unsigned lw = ngm_log2_ceil((unsigned)q->tw), lh = ngm_log2_ceil((unsigned)q->th);
    uint32_t tb = (4u << lw) << lh, W = (uint32_t)q->dw, H = (uint32_t)q->dh;
    unsigned long long t0 = s_now ? s_now() : 0, t1, t2;
    if (!ngm_open() || !ngm_ensure(s_tex, &s_texbytes, tb) || !ngm_ensure(s_rt, &s_rtbytes, W * H * 4u)) goto done;
    ngm_scalar(g_sh, 10, s_rt[0]);                       /* previous scene done before reusing the surfaces */
    /* The texture surface still holds the last upload; skip the copy when it is the same version of
     * the same texture (ngl bumps tex_gen on every write) and covers what this draw samples. */
    if (q->tex_gen && q->tex_gen == s_up_gen && s_tex[0] == s_up_surf && q->tw == s_up_w && q->th == s_up_h
        && (s_up_full || q->uv01)) {
        s_up_hits++;
    } else {
        if (q->uv01) ngm_pot_copy_part((uint32_t *)(uintptr_t)s_tex[4], q->tex, (unsigned)q->tw, (unsigned)q->th, (unsigned)q->tw + 1u, (unsigned)q->th + 1u);
        else ngm_pot_copy((uint32_t *)(uintptr_t)s_tex[4], q->tex, (unsigned)q->tw, (unsigned)q->th);
        s_up_gen = q->tex_gen; s_up_surf = s_tex[0]; s_up_w = q->tw; s_up_h = q->th; s_up_full = !q->uv01;
    }
    t1 = s_now ? s_now() : 0;
    {
        uint64_t buf = 0, next = 0, z = 0; uint32_t one = 1, w0, w1, i;
        float u[4], v[4];
        if (g_call(g_cx, 2, 0, 0, 0, 0, &buf, &one, 0, 0) || buf < 0x1000u) goto done;
        uint32_t *cmd = (uint32_t *)(uintptr_t)buf, *pkt = cmd + 4, *cc = pkt + 7, *ta = cc + 0x90 / 4;
        for (i = 0; i < 0x90 / 4; i++) cc[i] = 0;
        cc[0x14 / 4] = 0xe; cc[0x18 / 4] = s_rt[2]; cc[0x1c / 4] = W;
        cc[0x20 / 4] = (W - 1u) << 16; cc[0x24 / 4] = (H - 1u) << 16;
        cc[0x3c / 4] = W << 16; cc[0x40 / 4] = H << 16;
        cc[0x44 / 4] = cc[0x48 / 4] = 0x3727c5acu;
        cc[0x60 / 4] = 0xff000000u;
        cc[0x7c / 4] = (((H + 15u) / 16u - 1u) << 16) | ((W + 7u) / 8u - 1u);
        cc[0x8c / 4] = 2;
        ngm_layer_pot((unsigned)q->tw, (unsigned)q->th, s_tex[2], &w0, &w1);
        for (i = 0; i < 4; i++) { u[i] = q->u[i] * q->tw / (float)(1u << lw); v[i] = q->v[i] * q->th / (float)(1u << lh); }
        uint32_t n = ngm_build_ta_uv(ta, q->x0, q->y0, q->x1, q->y1, q->col, u, v, w0, w1, 1);
        pkt[1] = 10; pkt[3] = 2; pkt[4] = 2; pkt[5] = s_tex[0]; pkt[6] = s_rt[0];
        pkt[2] = 0x90u + 4u * n; pkt[0] = 16u + 8u + pkt[2]; cmd[1] = 20u + 8u + pkt[2];
        if (g_call(g_cx, 3, &z, 1, 0, 0, &next, &one, 0, 0)) goto done;
        ngm_unboost();
        ngm_scalar(g_sh, 10, s_rt[0]);
    }
    t2 = s_now ? s_now() : 0;
    if (copy) {
        const uint32_t *src = (const uint32_t *)(uintptr_t)s_rt[4];
        for (int y = q->cy0; y < q->cy1; y++) {
            const uint32_t *sp = src + (long)y * W + q->cx0;
            uint8_t *d = q->dst + ((long)y * q->dstride + q->cx0) * 4;
            for (int x = q->cx0; x < q->cx1; x++, d += 4) {
                uint32_t w = *sp++;
                d[0] = (uint8_t)(w >> 16); d[1] = (uint8_t)(w >> 8); d[2] = (uint8_t)w; d[3] = (uint8_t)(w >> 24);
            }
        }
    }
    if (s_now) {
        unsigned long long t3 = s_now();
        s_us_up += ngm_us(t0, t1); s_us_gpu += ngm_us(t1, t2); s_us_copy += ngm_us(t2, t3);
    }
    ok = 1;
    if (++s_n % 100 == 0) ngm_report("[MBX] draws=");
done:
    __sync_lock_release(&s_lock);
    return ok;
}

static void ngm_hw_compare(const ngl_mbx_quad *q, int ring)
{
    const uint32_t *src = (const uint32_t *)(uintptr_t)s_rt[4];
    int maxe = 0;
    for (int y = q->cy0; y < q->cy1; y++)
        for (int x = q->cx0; x < q->cx1; x++) {
            uint32_t w = src[(long)y * q->dw + x];
            const uint8_t *d = q->dst + ((long)y * q->dstride + x) * 4;
            int e[4] = { d[0] - (int)(w >> 16 & 255), d[1] - (int)(w >> 8 & 255), d[2] - (int)(w & 255), d[3] - (int)(w >> 24) };
            for (int k = 0; k < 4; k++) { int a = e[k] < 0 ? -e[k] : e[k]; if (a > maxe) maxe = a; }
        }
    s_cmp++;
    s_us_cpu += q->cpu_us;
    if (maxe > 1) s_bad++;
    if (ring) s_ringbad++;
    if ((maxe > 1 || ring) && s_bad + s_ringbad <= 8) {
        say("[MBX] mbxchk MISMATCH max=", (uint32_t)maxe);
        say("[MBX]   ring changed=", (uint32_t)ring);
        say("[MBX]   rect x0y0=", (uint32_t)(q->cx0 << 16 | (q->cy0 & 0xffff)));
        say("[MBX]   rect x1y1=", (uint32_t)(q->cx1 << 16 | (q->cy1 & 0xffff)));
        say("[MBX]   tex wh=", (uint32_t)(q->tw << 16 | q->th));
    }
    if (s_cmp % 50 == 0) ngm_report("[MBX] mbxchk compared=");
}

void ngm_install(void (*log)(const char *line), int check)
{
    g_log = log;
    unsigned long long (*now)(void) = (unsigned long long (*)(void))dlsym(RTLD_DEFAULT, "mach_absolute_time");
    int (*tbi)(unsigned *) = (int (*)(unsigned *))dlsym(RTLD_DEFAULT, "mach_timebase_info");
    unsigned tb[2] = { 0, 0 };
    if (now && tbi && tbi(tb) == 0 && tb[0] && tb[1]) { s_now = now; s_tpu = (1000u * tb[1]) / tb[0]; if (!s_tpu) s_tpu = 1; }
    ngl_mbx_compare = ngm_hw_compare;
    ngl_mbx_check = check ? 2000000000 : 0;
    ngl_mbx_draw = ngm_hw_draw;
    say(check ? "[MBX] offload installed, mbxchk (CPU result kept) " : "[MBX] offload installed ", 0);
}
