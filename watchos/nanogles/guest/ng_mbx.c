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
