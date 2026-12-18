/* ng_route.c — route the stock GLES2 + EAGL entry points of one guest process onto
 * NanoGLES ngl (software GLES2) and present frames through Core Animation.
 *
 * Scope (ADR-007): only the process named Carousel, and only when
 * /var/mobile/n31_probe contains "nglr". Every other process, and Carousel
 * without the flag, is untouched: the constructor returns before doing anything.
 *
 * 1. GL entry points. Every _gl* export of OpenGLES.framework (sw/gl_exports.inc,
 *    457 names) gets an absolute-jump trampoline written over its first 8 or 10
 *    bytes (same in-place cache patch idiom caprobe.c uses for
 *    IOMobileFramebufferRequestPowerChange). Implemented names jump to ngl_<name>;
 *    the rest jump to a per-name trap that logs the name once, records
 *    GL_INVALID_OPERATION in the current context and returns 0. Callers that bound
 *    the symbol through stubs, lazy pointers or dlsym all land in the patch.
 *
 * 2. EAGLContext. The stock initialiser fails (F-001) and, on failure, releases
 *    the object it was given. F-014 returned that object to the caller anyway,
 *    which is a use-after-free. Here the stock initialisers are never called:
 *    every EAGLContext instance method is replaced, -initWithAPI:* initialise the
 *    object as a plain NSObject and attach an ngl context in a side table, and
 *    -dealloc tears that down and calls NSObject's -dealloc. API 2 is supported;
 *    API 1 and 3 return nil (the object is released) — nothing is faked.
 *    Methods with no implementation here get a trap IMP that logs the selector
 *    and returns 0/NO.
 *
 * 3. Drawable. -renderbufferStorage:fromDrawable: sizes the renderbuffer from
 *    layer.bounds * contentsScale. -presentRenderbuffer: copies the renderbuffer
 *    into a CGImage (rows flipped: GL is bottom-up) and sets it as the layer's
 *    contents on the main thread, so the existing CPU compositor
 *    (-[CALayer renderInContext:] in caprobe.c) composites it like any layer.
 */
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "ngl.h"
#include "ngsl.h"
#include "ng_blit.h"

extern void *dlsym(void *, const char *);
extern void *dlopen(const char *, int);
#define RTLD_DEFAULT ((void *)-2)
#define RTLD_NOW 2

/* ------------------------------------------------------------ libc via dlsym */
static int (*p_open)(const char *, int, ...);
static long (*p_write)(int, const void *, unsigned long);
static long (*p_read)(int, void *, unsigned long);
static int (*p_close)(int);
static int (*p_getpid)(void);
static int (*p_mprotect)(void *, unsigned long, int);
static void (*p_dflush)(void *, unsigned long);
static void (*p_iflush)(void *, unsigned long);
static int (*p_key_create)(unsigned long *, void (*)(void *));
static void *(*p_getspecific)(unsigned long);
static int (*p_setspecific)(unsigned long, const void *);
static void *(*p_pthread_self)(void);
static int (*p_pthread_main_np)(void);
static int (*p_mutex_lock)(void *);
static struct { long sig; char opaque[40]; } g_rr_mu = { 0x32AAABA7, { 0 } };   /* PTHREAD_MUTEX_INITIALIZER (Darwin, ILP32) */
static int (*p_mutex_unlock)(void *);

static int g_con = -1, g_logfd = -1;
static unsigned long g_key_obj, g_key_ngl;

static char g_lb[512];
static int g_ln;
static void lb_s(const char *s) { while (s && *s && g_ln < (int)sizeof g_lb - 2) g_lb[g_ln++] = *s++; }
static void lb_d(long v) {
    char t[24]; int i = 0; unsigned long u = v < 0 ? (unsigned long)-v : (unsigned long)v;
    if (v < 0) lb_s("-");
    do { t[i++] = (char)('0' + u % 10); u /= 10; } while (u && i < 23);
    while (i) { char c[2] = { t[--i], 0 }; lb_s(c); }
}
static void lb_x(unsigned long v) {
    char t[12]; int i = 0;
    lb_s("0x");
    do { t[i++] = "0123456789abcdef"[v & 15]; v >>= 4; } while (v && i < 11);
    while (i) { char c[2] = { t[--i], 0 }; lb_s(c); }
}
static void lb_flush(void) {
    g_lb[g_ln++] = '\n';
    if (g_con >= 0 && p_write) p_write(g_con, g_lb, (unsigned long)g_ln);
    if (g_logfd >= 0 && p_write) p_write(g_logfd, g_lb, (unsigned long)g_ln);
    g_ln = 0;
}
static void lg(const char *a) { g_ln = 0; lb_s("[NGLR] "); lb_s(a); lb_flush(); }
static void lgs(const char *a, const char *b) { g_ln = 0; lb_s("[NGLR] "); lb_s(a); lb_s(b); lb_flush(); }
#ifdef NB05_PROF
/* NB-05: per-program cost lines and the precompiled-cache counters (sw/ngsl_cache.c) */
#include "ngsl_cache.h"
static void nb05_dump(const char *why) {
    extern int ngl_shprof_line(int i, char *b, int cap); char sb[200];
    g_ln = 0; lb_s("[NGLR] nb05 "); lb_s(why);
    ngsl_cache_stats cs = ngsl_cache_get_stats();
    lb_s(" cache attached "); lb_d((long)cs.attached); lb_s(" reject "); lb_d((long)cs.reject_reason); lb_s(" entries "); lb_d((long)cs.entries);
    lb_s(" hits "); lb_d((long)cs.hits); lb_s(" misses "); lb_d((long)cs.misses); lb_s(" bad "); lb_d((long)cs.bad_records); lb_s(" load_us "); lb_d((long)cs.load_us);
    lb_s(" native "); lb_d((long)ngsl_aot_count); lb_flush();
    char pb[200]; extern void ngl_perf_line(char *, int); ngl_perf_line(pb, sizeof pb); lgs("perf ", pb);
    for (int i = 0; ngl_shprof_line(i, sb, sizeof sb); i++) lgs("shprof ", sb);
#ifdef NB05_CACHECHECK
    { extern int nb05_cc_n, nb05_cc_bad; extern char nb05_cc_msg[8][96];
      g_ln = 0; lb_s("[NGLR] nb05 cachecheck compared "); lb_d(nb05_cc_n); lb_s(" differ "); lb_d(nb05_cc_bad); lb_flush();
      for (int i = 0; i < nb05_cc_bad && i < 8; i++) lgs("nb05 cachecheck ", nb05_cc_msg[i]); }
#endif
}
#endif
static void lgd(const char *a, long v) { g_ln = 0; lb_s("[NGLR] "); lb_s(a); lb_d(v); lb_flush(); }
static void lgx(const char *a, unsigned long v) { g_ln = 0; lb_s("[NGLR] "); lb_s(a); lb_x(v); lb_flush(); }
static void ngl_log_sink(const char *m) { lg(m); }
static unsigned long long (*p_mat)(void);
static unsigned clk_lo(void) { return (unsigned)p_mat(); }

/* ------------------------------------------------------------ objc via dlsym */
typedef void *id;
typedef void *SEL;
typedef void *Class;
typedef void *Method;
typedef void (*IMP)(void);
struct objc_super { id receiver; Class super_class; };

static id (*p_msg)(void);
static id (*p_msgSuper)(void);
static Class (*p_getClass)(const char *);
static SEL (*p_sel)(const char *);
static const char *(*p_selName)(SEL);
static Class (*p_superclass)(Class);
static Class (*p_objGetClass)(id);
static Method *(*p_copyMethods)(Class, unsigned *);
static SEL (*p_methName)(Method);
static const char *(*p_methTypes)(Method);
static IMP (*p_replace)(Class, SEL, IMP, const char *);
static id (*p_retain)(id);
static void (*p_release)(id);
static void (*p_free)(void *);
#define MSG(ret, ...) ((ret(*)(__VA_ARGS__))p_msg)
#define SELR(n) p_sel(n)

static Class g_EAGLContext, g_EAGLSharegroup, g_NSObject;

/* ------------------------------------------------------------- side table */
#define MAXCTX 32
typedef struct ectx { id obj; ngl_ctx *ngl; int api; id sharegroup; id label; int multithreaded; void *thread; void **mc; int seq; void *who[14]; } ectx;
typedef struct esg { id obj; ngl_ctx *first; int refs; id label; } esg;
static ectx g_ctx[MAXCTX];
static esg g_sg[MAXCTX];
static ectx *find_ctx(id o) { for (int i = 0; i < MAXCTX; i++) if (g_ctx[i].obj && g_ctx[i].obj == o) return &g_ctx[i]; return NULL; }
static esg *find_sg(id o) { for (int i = 0; i < MAXCTX; i++) if (g_sg[i].obj && g_sg[i].obj == o) return &g_sg[i]; return NULL; }
static ectx *new_ctx_slot(void) { for (int i = 0; i < MAXCTX; i++) if (!g_ctx[i].obj) return &g_ctx[i]; return NULL; }
static esg *new_sg_slot(void) { for (int i = 0; i < MAXCTX; i++) if (!g_sg[i].obj) return &g_sg[i]; return NULL; }

/* drawable bindings: renderbuffer name (per share group) -> CALayer */
#define MAXDRAW 16
typedef struct drawable { ngl_ctx *share_key; unsigned rb; id layer; int w, h; unsigned presents; } drawable;
static drawable g_draw[MAXDRAW];

static void *tls_obj(void) { return p_getspecific ? p_getspecific(g_key_obj) : NULL; }
static void *tls_ngl(void) { return p_getspecific ? p_getspecific(g_key_ngl) : NULL; }
static void tls_ngl_set(void *v) { if (p_setspecific) p_setspecific(g_key_ngl, v); }

/* ------------------------------------------------------------ GL traps */
static void route_trap(const char *name) {
    static const char *seen[128]; static int nseen;
    int dup = 0;
    for (int i = 0; i < nseen; i++) if (seen[i] == name) dup = 1;
    if (!dup) { if (nseen < 128) seen[nseen++] = name; lgs("unimplemented GL entry point called: ", name); }
    ngl_set_error(0x0502u);   /* GL_INVALID_OPERATION: the call did nothing */
}
#define NGL_EXPORT(name) static long trap_##name(void) { route_trap(#name); return 0; }
#include "gl_exports.inc"
#undef NGL_EXPORT

typedef struct route_ent { const char *name; void *target; } route_ent;

/* guest wrappers: same behaviour as ngl, plus evidence in the log */
static void route_glCompileShader(unsigned sh) {
    ngl_glCompileShader(sh);
    int ok = 0, len = 0;
    ngl_glGetShaderiv(sh, 0x8B81, &ok);
    static unsigned ncomp;
    ncomp++;
    if (!ok || ncomp <= 3) {
        char log[400]; log[0] = 0;
        ngl_glGetShaderInfoLog(sh, sizeof log, &len, log);
        lgd(ok ? "compile ok #" : "COMPILE FAILED #", (long)ncomp);
        if (log[0]) lgs("  log: ", log);
        if (!ok) {
            static char src[2048]; int sl = 0;
            ngl_glGetShaderSource(sh, sizeof src, &sl, src);
            /* source in chunks: the console line buffer is short */
            for (int o = 0; o < sl; o += 200) {
                char c[201]; int n = sl - o < 200 ? sl - o : 200;
                memcpy(c, src + o, (unsigned long)n); c[n] = 0;
                for (int k = 0; k < n; k++) if (c[k] == '\n') c[k] = ' ';
                lgs("  src: ", c);
            }
        }
    }
}
static void route_glLinkProgram(unsigned p) {
    ngl_glLinkProgram(p);
    int ok = 0;
    ngl_glGetProgramiv(p, 0x8B82, &ok);
    if (!ok) { char log[400]; log[0] = 0; ngl_glGetProgramInfoLog(p, sizeof log, NULL, log); lgs("LINK FAILED: ", log); }
}

static const route_ent g_impl[] = {
#define NGL_API(ret, name, args) { #name, (void *)ngl_##name },
#include "ngl_api.inc"
#undef NGL_API
};
static const route_ent g_override[] = {
    { "glCompileShader", (void *)route_glCompileShader },
    { "glLinkProgram", (void *)route_glLinkProgram },
};
static const route_ent g_traps[] = {
#define NGL_EXPORT(name) { #name, (void *)trap_##name },
#include "gl_exports.inc"
#undef NGL_EXPORT
};

static const route_ent *g_traps_fwd(void) { return g_traps; }
static unsigned g_traps_count(void) { return sizeof g_traps / sizeof g_traps[0]; }
static int streq(const char *a, const char *b) { while (*a && *a == *b) { a++; b++; } return *a == *b; }
static void *impl_for(const char *name) {
    for (unsigned i = 0; i < sizeof g_override / sizeof g_override[0]; i++) if (streq(g_override[i].name, name)) return g_override[i].target;
    for (unsigned i = 0; i < sizeof g_impl / sizeof g_impl[0]; i++) if (streq(g_impl[i].name, name)) return g_impl[i].target;
    return NULL;
}

/* Write an absolute jump at a Thumb function entry.
 *   addr % 4 == 0:  ldr.w pc, [pc, #0] ; .word target|1          (8 bytes)
 *   addr % 4 == 2:  nop ; ldr.w pc, [pc, #0] ; .word target|1    (10 bytes)
 * Every OpenGLES gl* export is at least 12 bytes long (measured), so the patch
 * never runs into the next function. */
static unsigned g_patched_addr[512];
static void *g_patched_tgt[512];
static int g_npatched;
static int patch_entry(void *fn, void *target) {
    unsigned a = (unsigned)fn & ~1u;
    unsigned t = (unsigned)target | 1u;
    for (int i = 0; i < g_npatched; i++) if (g_patched_addr[i] == a) return g_patched_tgt[i] == target ? 1 : -2;
    unsigned page0 = a & ~0xfffu, page1 = (a + 12) & ~0xfffu;
    if (p_mprotect((void *)page0, 0x1000u, 7) != 0) return -1;
    if (page1 != page0 && p_mprotect((void *)page1, 0x1000u, 7) != 0) return -1;
    uint16_t *h = (uint16_t *)a;
    int n = 0;
    if (a & 2) h[n++] = 0xBF00;          /* nop: aligns the ldr.w */
    h[n++] = 0xF8DF; h[n++] = 0xF000;     /* ldr.w pc, [pc, #0] */
    h[n++] = (uint16_t)(t & 0xffff); h[n++] = (uint16_t)(t >> 16);
    if (p_dflush) p_dflush((void *)a, (unsigned long)(n * 2));
    if (p_iflush) p_iflush((void *)a, (unsigned long)(n * 2));
    if (g_npatched < 512) { g_patched_addr[g_npatched] = a; g_patched_tgt[g_npatched] = target; g_npatched++; }
    return 1;
}

static void *g_gles;
static void install_gl_routes(void) {
    g_gles = dlopen("/System/Library/Frameworks/OpenGLES.framework/OpenGLES", RTLD_NOW);
    if (!g_gles) { lg("OpenGLES could not be opened; GL routes NOT installed"); return; }
    int routed = 0, trapped = 0, missing = 0, failed = 0, alias = 0;
    for (unsigned i = 0; i < sizeof g_traps / sizeof g_traps[0]; i++) {
        const char *nm = g_traps[i].name;
        void *fn = dlsym(g_gles, nm);
        if (!fn) { missing++; lgs("export not found: ", nm); continue; }
        void *impl = impl_for(nm);
        int rc = patch_entry(fn, impl ? impl : g_traps[i].target);
        if (rc == -2) { alias++; lgs("export aliases an already patched address, left as first patch: ", nm); continue; }
        if (rc < 0) { failed++; lgs("patch FAILED: ", nm); continue; }
        if (impl) routed++; else trapped++;
    }
    lgd("gl exports routed to ngl: ", routed);
    lgd("gl exports trapped (unimplemented): ", trapped);
    lgd("gl exports missing / failed / aliased: ", missing * 10000 + failed * 100 + alias);
}

/* ------------------------------------------------------------ CoreGraphics */
static void *(*p_CGColorSpaceCreateDeviceRGB)(void);
static void *(*p_CGDataProviderCreateWithData)(void *, const void *, unsigned long, void (*)(void *, const void *, unsigned long));
static void *(*p_CGImageCreate)(unsigned long, unsigned long, unsigned long, unsigned long, unsigned long, void *, unsigned, void *, const float *, int, int);
static void (*p_CGImageRelease)(void *);
static void (*p_CGDataProviderRelease)(void *);
static void *g_rgb;
static void (*p_dispatch_async_f)(void *, void *, void (*)(void *));
static void *p_main_q;
static char g_selface[40];  /* probe word "selface=<class substring>": test-only face selection */
static int g_cxscale;        /* complications one size up (default on; "nocxscale" turns it off) */
static int g_modfit;         /* 2: stretch Modular to the screen (default), 1: "modlog" log only, 0: "nomodfit" */
static int g_novidfill;  /* probe word "novidfill": keep AVPlayerLayer's default gravity */
static int g_noavc;      /* probe word "noavc": leave avc1 without a decoder (ng_avc.c) */
static int g_vidlog, g_novidfix;      /* probe word "vidlog": AVPlayerItem status/error for the Motion and Time-Lapse faces */
static int g_wdlog;       /* probe word "wdlog": log what Carousel's transaction watchdog fires on (F-030) */
static int g_mbxrt;       /* probe word "mbxrt": keep the RT boost AppleMBXDevice gives the first submitter */
static int g_mbxq;        /* probe word "mbxq": MBX scene self-test (MBX-PLAN M2a) */
extern void ngm_selftest(void (*log)(const char *));
extern void ngm_install(void (*log)(const char *), int check);
static int g_mbx = 1;     /* MBX offload of opaque ctex quads (M2b), on by default (D-036); "nombx" off, "mbxchk" compare only */
static int g_acceltest;   /* probe word "acceltest": ask the accelerometer for 50 ms samples (0032 check) */
static int g_blitgl;      /* probe word "blitgl": NanoGLES drawables and glClear on the blitter */
static int g_blitu;       /* probe word "blitu": user-space N31Blit self-test (ng_blit.c) */
static int g_audiotest;   /* probe word "audiotest": Carousel plays a generated 440 Hz tone (minimal sound test) */
static int g_anim_pct;    /* probe word "anim=NN": scale CAAnimation/CATransaction durations to NN% */
static int g_fps_cap;     /* probe word "fps=NN": cap CADisplayLink frame interval to 60/NN */
static void *(*p_malloc)(unsigned long);
static int (*p_IOSurfaceLock)(void *, unsigned, unsigned *);
static int (*p_IOSurfaceUnlock)(void *, unsigned, unsigned *);
static void *(*p_IOSurfaceGetBaseAddressOfPlane)(void *, unsigned long);
static unsigned long (*p_IOSurfaceGetBytesPerRowOfPlane)(void *, unsigned long);
static unsigned long (*p_IOSurfaceGetWidthOfPlane)(void *, unsigned long);
static unsigned long (*p_IOSurfaceGetHeightOfPlane)(void *, unsigned long);
static unsigned (*p_IOSurfaceGetPixelFormat)(void *);

static void free_pixels(void *info, const void *data, unsigned long size) { (void)info; (void)size; if (p_free) p_free((void *)data); }

typedef struct present_job { id layer; void *image; } present_job;
static void set_contents_main(void *arg) {
    present_job *j = (present_job *)arg;
    MSG(void, id, SEL, void *)(j->layer, SELR("setContents:"), j->image);
    p_CGImageRelease(j->image);
    p_release(j->layer);
    if (p_free) p_free(j);
}

/* ------------------------------------------------------------- EAGL IMPs */
static id super_init(id self) {
    struct objc_super s = { self, g_NSObject };
    return ((id(*)(struct objc_super *, SEL))p_msgSuper)(&s, SELR("init"));
}
static void super_dealloc(id self) {
    struct objc_super s = { self, g_NSObject };
    ((void (*)(struct objc_super *, SEL))p_msgSuper)(&s, SELR("dealloc"));
}

static id sg_create(ngl_ctx *first) {
    esg *slot = new_sg_slot();
    if (!slot) { lg("sharegroup table full"); return NULL; }
    id o = MSG(id, Class, SEL)(g_EAGLSharegroup, SELR("alloc"));   /* -init is replaced below: never stock */
    o = MSG(id, id, SEL)(o, SELR("init"));
    if (!o) return NULL;
    slot->obj = o; slot->first = first; slot->refs = 0;
    return o;
}

/* F-016 diagnostic (read only, runs once): which image-loading path returns nil
 * for the NanoTimeKit hand textures? +[NTKClockHand createTexturesAtlas] stores
 * NTKImageNamed(@"hrhand3") in a dictionary and the nil value aborts Carousel. */
static id nsstr(const char *c) {
    return MSG(id, id, SEL, const char *)(p_getClass("NSString"), SELR("stringWithUTF8String:"), c);
}
static void img_line(const char *what, const char *name, id img) {
    g_ln = 0; lb_s("[NGLR] img "); lb_s(what); lb_s(" "); lb_s(name); lb_s(" -> "); lb_x((unsigned long)img);
    if (img) {
        typedef struct { float w, h; } sz;
        sz z = ((sz(*)(id, SEL))p_msg)(img, SELR("size"));
        float sc = ((float(*)(id, SEL))p_msg)(img, SELR("scale"));
        lb_s(" size "); lb_d((long)z.w); lb_s("x"); lb_d((long)z.h); lb_s(" scale "); lb_d((long)sc);
    }
    lb_flush();
}
static void image_probe(void) {
    const char *dir = "/System/Library/PrivateFrameworks/NanoTimeKit.framework";
    id bundle = MSG(id, id, SEL, id)(p_getClass("NSBundle"), SELR("bundleWithPath:"), nsstr(dir));
    lgx("img NTK bundle ", (unsigned long)bundle);
    id scr = MSG(id, id, SEL)(p_getClass("UIScreen"), SELR("mainScreen"));
    float sc = scr ? ((float(*)(id, SEL))p_msg)(scr, SELR("scale")) : -1;
    lgd("img main screen scale x100 = ", (long)(sc * 100));
    lgd("img on main thread = ", p_pthread_main_np ? p_pthread_main_np() : -1);
    id dev = MSG(id, id, SEL)(p_getClass("UIDevice"), SELR("currentDevice"));
    if (dev && MSG(int, id, SEL, SEL)(dev, SELR("respondsToSelector:"), SELR("puic_deviceVariant")))
        lgd("img puic_deviceVariant = ", (long)MSG(int, id, SEL)(dev, SELR("puic_deviceVariant")));
    {   /* where does the 1.0 come from: GraphicsServices, MobileGestalt or the screen mode? */
        float (*gs_scale)(void) = (float (*)(void))dlsym(RTLD_DEFAULT, "GSMainScreenScaleFactor");
        if (gs_scale) lgd("img GSMainScreenScaleFactor x100 = ", (long)(gs_scale() * 100));
        id (*mg)(id) = (id (*)(id))dlsym(RTLD_DEFAULT, "MGCopyAnswer");
        static const char *keys[] = { "main-screen-scale", "main-screen-width", "main-screen-height",
                                      "ProductType", "HWModelStr", "DeviceClass", "main-screen-class" };
        for (unsigned i = 0; mg && i < sizeof keys / sizeof keys[0]; i++) {
            id v = mg(nsstr(keys[i]));
            id d = v ? MSG(id, id, SEL)(v, SELR("description")) : NULL;
            const char *c = d ? MSG(const char *, id, SEL)(d, SELR("UTF8String")) : "(nil)";
            g_ln = 0; lb_s("[NGLR] img MG "); lb_s(keys[i]); lb_s(" = "); lb_s(c); lb_flush();
        }
    }
    static const char *names[] = { "hrhand3", "hrhand3-Compact", "minhand3", "Second_Hand_vertup", "BigCircle" };
    Class UIImage = p_getClass("UIImage"), PUIC = p_getClass("PUICResources");
    for (unsigned i = 0; i < sizeof names / sizeof names[0]; i++) {
        id n = nsstr(names[i]);
        img_line("UIImage imageNamed:inBundle:", names[i],
                 MSG(id, id, SEL, id, id, id)(UIImage, SELR("imageNamed:inBundle:compatibleWithTraitCollection:"), n, bundle, NULL));
        if (PUIC && MSG(int, id, SEL, SEL)(PUIC, SELR("respondsToSelector:"), SELR("imageNamed:inBundle:shouldCache:")))
            img_line("PUICResources imageNamed:inBundle:shouldCache:", names[i],
                     MSG(id, id, SEL, id, id, int)(PUIC, SELR("imageNamed:inBundle:shouldCache:"), n, bundle, 0));
        char path[200]; int k = 0;
        for (const char *q = dir; *q && k < 150; ) path[k++] = *q++;
        path[k++] = '/';
        for (const char *q = names[i]; *q && k < 190; ) path[k++] = *q++;
        for (const char *q = "@2x.png"; *q && k < 199; ) path[k++] = *q++;
        path[k] = 0;
        img_line("UIImage imageWithContentsOfFile:", path,
                 MSG(id, id, SEL, id)(UIImage, SELR("imageWithContentsOfFile:"), nsstr(path)));
    }
    lg("img probe done");
}

static int g_live_ctx;
static void memwarn_check(void);
typedef struct { float x, y, w, h; } cg_rect;
/* Carousel's own resident / virtual size (task_info TASK_BASIC_INFO_32 = 4) */
static long rss_kb(long *vkb) {
    static int (*ti)(unsigned, int, int *, unsigned *); static unsigned *self_port;
    if (!ti) { ti = (int (*)(unsigned, int, int *, unsigned *))dlsym(RTLD_DEFAULT, "task_info"); self_port = (unsigned *)dlsym(RTLD_DEFAULT, "mach_task_self_"); }
    if (!ti || !self_port) return -1;
    int info[10] = {0}; unsigned cnt = 8;
    if (ti(*self_port, 4, info, &cnt) != 0) return -1;
    if (vkb) *vkb = (long)((unsigned)info[1] >> 10);
    return (long)((unsigned)info[2] >> 10);
}
static id ctx_init(id self, int api, id sharegroup, const char *via) {
    if (api != 2) {
        lgd("initWithAPI refused (only API 2 is implemented), api=", api);
        p_release(self);
        return NULL;
    }
    self = super_init(self);
    if (!self) return NULL;
    ectx *slot = new_ctx_slot();
    esg *sg = sharegroup ? find_sg(sharegroup) : NULL;
    if (sharegroup && !sg) lgs("sharegroup argument is not one of ours; creating a new share group (", via);
    ngl_ctx *share = sg ? sg->first : NULL;
    ngl_ctx *n = slot ? ngl_create(share) : NULL;
    if (!slot || !n) { lg("context table full or out of memory: returning nil"); super_dealloc(self); return NULL; }
    slot->obj = self; slot->ngl = n; slot->api = api;
    {   /* creator stack, printed by ctx_census() under ctxrr (F-017: who keeps the other contexts) */
        static int seq; slot->seq = ++seq;
        void **fp = (void **)__builtin_frame_address(0);
        for (int i = 0; i < 14 && fp; i++) { slot->who[i] = fp[1]; void **nfp = (void **)fp[0]; if (nfp <= fp) break; fp = nfp; }
    }
    if (sg) { slot->sharegroup = p_retain(sg->obj); }
    else { id o = sg_create(n); slot->sharegroup = o; }
    esg *own = find_sg(slot->sharegroup);
    if (own) own->refs++;
    static int ninit;
    if (ninit == 0) image_probe();
    if (++ninit <= 64) { g_ln = 0; lb_s("[NGLR] EAGLContext "); lb_x((unsigned long)self); lb_s(" api 2 via "); lb_s(via); lb_s(sg ? " shared" : " new-group");
        lb_s(" live "); lb_d(g_live_ctx + 1); lb_s(" heapKB "); lb_d((long)(ngl_heap_bytes(NULL) >> 10));
        lb_s(" rssKB "); lb_d(rss_kb(NULL)); lb_flush(); }
    g_live_ctx++;
    if (ninit <= 64 && g_live_ctx > 1) {   /* F-017: who keeps the earlier contexts alive? */
        g_ln = 0; lb_s("[NGLR]   live ctx retainCounts:");
        for (int i = 0; i < MAXCTX; i++) if (g_ctx[i].obj && g_ctx[i].obj != self) {
            lb_s(" "); lb_x((unsigned long)g_ctx[i].obj); lb_s("="); lb_d((long)MSG(unsigned, id, SEL)(g_ctx[i].obj, SELR("retainCount")));
            if (tls_obj() == g_ctx[i].obj) lb_s("(cur)");
        }
        lb_flush();
    }
    return self;
}
static id imp_init(id self, SEL _cmd) { (void)_cmd; return ctx_init(self, 1, NULL, "-init"); }
static id imp_initWithAPI(id self, SEL _cmd, unsigned api) { (void)_cmd; return ctx_init(self, (int)api, NULL, "-initWithAPI:"); }
static id imp_initWithAPI_sg(id self, SEL _cmd, unsigned api, id sg) { (void)_cmd; return ctx_init(self, (int)api, sg, "-initWithAPI:sharegroup:"); }
static id imp_initWithAPI_props(id self, SEL _cmd, unsigned api, id props) { (void)_cmd; (void)props; return ctx_init(self, (int)api, NULL, "-initWithAPI:properties:"); }
static id imp_initWithAPI_compute(id self, SEL _cmd, unsigned api, id sg) { (void)_cmd; return ctx_init(self, (int)api, sg, "-initWithAPI:sharedWithCompute:"); }

static void imp_dealloc(id self, SEL _cmd) {
    (void)_cmd;
    ectx *c = find_ctx(self);
    if (c) {
        if (tls_ngl() == c->ngl) { tls_ngl_set(NULL); }
        for (int i = 0; i < MAXDRAW; i++) if (g_draw[i].layer && g_draw[i].share_key == c->ngl) { p_release(g_draw[i].layer); memset(&g_draw[i], 0, sizeof g_draw[i]); }
        if (c->mc && p_free) p_free(c->mc);
        ngl_destroy(c->ngl);
        esg *sg = find_sg(c->sharegroup);
        if (sg) { sg->refs--; if (sg->first == c->ngl) sg->first = NULL; }
        /* other contexts in the group keep the shared objects alive (ngl refcounts the share) */
        if (sg && !sg->first) for (int i = 0; i < MAXCTX; i++) if (g_ctx[i].obj && g_ctx[i].obj != self && g_ctx[i].sharegroup == c->sharegroup) { sg->first = g_ctx[i].ngl; break; }
        if (c->sharegroup) p_release(c->sharegroup);
        if (c->label) p_release(c->label);
        memset(c, 0, sizeof *c);
        g_live_ctx--;
        static int nd;
        if (++nd <= 64) { g_ln = 0; lb_s("[NGLR] EAGLContext dealloc "); lb_x((unsigned long)self); lb_s(" live "); lb_d(g_live_ctx);
            lb_s(" heapKB "); lb_d((long)(ngl_heap_bytes(NULL) >> 10)); lb_flush(); }
    }
    super_dealloc(self);
}
static unsigned imp_API(id self, SEL _cmd) { (void)_cmd; ectx *c = find_ctx(self); return c ? (unsigned)c->api : 0; }
static id imp_sharegroup(id self, SEL _cmd) { (void)_cmd; ectx *c = find_ctx(self); return c ? c->sharegroup : NULL; }
static id imp_debugLabel(id self, SEL _cmd) { (void)_cmd; ectx *c = find_ctx(self); return c ? c->label : NULL; }
static void imp_setDebugLabel(id self, SEL _cmd, id l) {
    (void)_cmd; ectx *c = find_ctx(self); if (!c) return;
    if (l) p_retain(l);
    if (c->label) p_release(c->label);
    c->label = l;
}
static signed char imp_isMultiThreaded(id self, SEL _cmd) { (void)_cmd; ectx *c = find_ctx(self); return c ? (signed char)c->multithreaded : 0; }
static void imp_setMultiThreaded(id self, SEL _cmd, signed char v) {
    (void)_cmd; ectx *c = find_ctx(self); if (c) c->multithreaded = v != 0;
    if (v) lg("setMultiThreaded:YES requested; ngl runs GL commands synchronously on the calling thread");
}

static id cls_currentContext(id cls, SEL _cmd) { (void)cls; (void)_cmd; return (id)tls_obj(); }
static signed char cls_setCurrentContext(id cls, SEL _cmd, id ctx) {
    (void)cls; (void)_cmd;
    ectx *c = ctx ? find_ctx(ctx) : NULL;
    if (ctx && !c) { lgx("setCurrentContext: with an object that is not a routed context: ", (unsigned long)ctx); return 0; }
    id old = (id)tls_obj();
    if (old == ctx) return 1;
    if (ctx) p_retain(ctx);   /* EAGL retains the current context */
    p_setspecific(g_key_obj, ctx);
    tls_ngl_set(c ? c->ngl : NULL);
    if (old) p_release(old);
    if (c && p_pthread_self) {
        void *t = p_pthread_self();
        if (c->thread && c->thread != t) {
            static int warned;
            if (!warned++) lgx("context made current on a second thread (ngl is not internally locked); ctx ", (unsigned long)ctx);
        }
        c->thread = t;
    }
    return 1;
}

static drawable *drawable_for(ngl_ctx *share_key, unsigned rb) {
    for (int i = 0; i < MAXDRAW; i++) if (g_draw[i].layer && g_draw[i].share_key == share_key && g_draw[i].rb == rb) return &g_draw[i];
    return NULL;
}
static ngl_ctx *share_key_of(ectx *c) {
    /* contexts of one share group share renderbuffer names; key by the group's first context */
    esg *sg = find_sg(c->sharegroup);
    return sg && sg->first ? sg->first : c->ngl;
}

static signed char imp_rbStorage(id self, SEL _cmd, unsigned target, id layer) {
    (void)_cmd;
    ectx *c = find_ctx(self);
    if (!c || target != 0x8D41u) { lgd("renderbufferStorage:fromDrawable: bad context or target ", (long)target); return 0; }
    if (!layer) { lg("renderbufferStorage:fromDrawable: nil drawable"); return 0; }
    cg_rect b = MSG(cg_rect, id, SEL)(layer, SELR("bounds"));
    float sc = MSG(float, id, SEL)(layer, SELR("contentsScale"));
    if (!(sc > 0)) sc = 1;
    int w = (int)(b.w * sc + 0.5f), h = (int)(b.h * sc + 0.5f);
    unsigned rb = ngl_bound_renderbuffer(c->ngl);
    if (w <= 0 || h <= 0 || !rb) { lgd("renderbufferStorage:fromDrawable: empty layer or no bound renderbuffer, w*10000+h=", (long)w * 10000 + h); return 0; }
    if (!ngl_rb_storage_drawable(c->ngl, w, h)) { lg("renderbufferStorage:fromDrawable: allocation failed"); return 0; }
    ngl_ctx *key = share_key_of(c);
    drawable *d = drawable_for(key, rb);
    if (!d) for (int i = 0; i < MAXDRAW; i++) if (!g_draw[i].layer) { d = &g_draw[i]; break; }
    if (!d) { lg("drawable table full"); return 0; }
    if (d->layer != layer) { p_retain(layer); if (d->layer) p_release(d->layer); }
    d->share_key = key; d->rb = rb; d->layer = layer; d->w = w; d->h = h;
    g_ln = 0; lb_s("[NGLR] drawable rb "); lb_d(rb); lb_s(" "); lb_d(w); lb_s("x"); lb_d(h); lb_s(" layer "); lb_x((unsigned long)layer); lb_flush();
    return 1;
}

static signed char imp_present(id self, SEL _cmd, unsigned target) {
    (void)_cmd;
    ectx *c = find_ctx(self);
    if (!c || target != 0x8D41u) return 0;
    unsigned rb = ngl_bound_renderbuffer(c->ngl);
    drawable *d = drawable_for(share_key_of(c), rb);
    if (!d) { static int w; if (!w++) lgd("presentRenderbuffer: bound renderbuffer has no drawable: ", (long)rb); return 0; }
    int w = 0, h = 0;
    const uint8_t *px = ngl_rb_pixels(c->ngl, rb, &w, &h);
    if (!px || !p_CGImageCreate || !g_rgb) return 0;
    uint8_t *copy = (uint8_t *)p_malloc((unsigned long)w * (unsigned long)h * 4u);
    if (!copy) return 0;
    for (int y = 0; y < h; y++) memcpy(copy + (unsigned long)y * (unsigned long)w * 4u, px + (unsigned long)(h - 1 - y) * (unsigned long)w * 4u, (unsigned long)w * 4u);
    void *prov = p_CGDataProviderCreateWithData(NULL, copy, (unsigned long)w * (unsigned long)h * 4u, free_pixels);
    /* kCGImageAlphaPremultipliedLast (1) | kCGBitmapByteOrderDefault: RGBA bytes, premultiplied as CA expects */
    void *img = prov ? p_CGImageCreate((unsigned long)w, (unsigned long)h, 8, 32, (unsigned long)w * 4u, g_rgb, 1u, prov, NULL, 0, 0) : NULL;
    if (prov) p_CGDataProviderRelease(prov);
    if (!img) { lg("CGImageCreate failed"); return 0; }
    d->presents++;
    if (d->presents <= 3 || (d->presents % 60) == 0) {
        ngl_stats st = ngl_get_stats(c->ngl);
        uint32_t centre; memcpy(&centre, px + ((unsigned long)(h / 2) * (unsigned long)w + (unsigned long)(w / 2)) * 4u, 4);
        unsigned long nz = 0;
        for (int i = 0; i < w * h; i += 7) if (px[i * 4] | px[i * 4 + 1] | px[i * 4 + 2]) nz++;
        g_ln = 0; lb_s("[NGLR] present #"); lb_d((long)d->presents); lb_s(" rb "); lb_d(rb); lb_s(" "); lb_d(w); lb_s("x"); lb_d(h);
        lb_s(" centreRGBA "); lb_x(centre); lb_s(" nonblack/7 "); lb_d((long)nz);
        lb_s(" draws "); lb_d(st.draws); lb_s(" tris "); lb_d(st.triangles); lb_s(" frags "); lb_d(st.fragments);
        lb_s(" clearpx "); lb_d((long)st.clear_px); lb_s(" rectfr "); lb_d((long)st.rect_frags); lb_s(" simplefr "); lb_d((long)st.simple_frags); lb_s(" hwclr "); lb_d((long)st.hw_clear_px);
        if (g_blitgl) { lb_s(" ngb a"); lb_d(ngb_st.aok); lb_s("/"); lb_d(ngb_st.afail); lb_s(" f"); lb_d(ngb_st.fok); lb_s(" no"); lb_d(ngb_st.fnotours); lb_s(" geo"); lb_d(ngb_st.fgeom); lb_s(" sub"); lb_d(ngb_st.fsubmit); lb_s(" kr"); lb_x((unsigned long)(unsigned)ngb_st.last_kr); lb_s("@"); lb_d(ngb_st.last_step); if (ngb_verify) { lb_s(" chk "); lb_d((long)ngb_st.vpx); lb_s(" bad "); lb_d((long)ngb_st.vbad); } }
        unsigned long pk; unsigned long hb = ngl_heap_bytes(&pk);
        lb_s(" heapKB "); lb_d((long)(hb >> 10)); lb_s(" peakKB "); lb_d((long)(pk >> 10));
        long vk = 0, rk = rss_kb(&vk); lb_s(" rssKB "); lb_d(rk); lb_s(" vszKB "); lb_d(vk);
        lb_s(" main "); lb_d(p_pthread_main_np ? p_pthread_main_np() : -1); lb_flush();
        if (ngl_mbx_rej_enabled) {
            char rl[320];
            if (ngl_mbx_rej_report(rl, sizeof rl)) { g_ln = 0; lb_s("[NGLR] mbxrej "); lb_s(rl); lb_flush(); }
        }
    }
    if (d->presents == 120 || (d->presents % 600) == 0) {
        char rl[320];
        for (int i = 0; i < 33 && ngl_rect_report(i, rl, sizeof rl); i++) { g_ln = 0; lb_s("[NGLR] rects "); lb_d(i); lb_s(" "); lb_s(rl); lb_flush(); }
        for (int i = 0; i < 49 && ngl_prog_report(i, rl, sizeof rl); i++) { g_ln = 0; lb_s("[NGLR] progs "); lb_d(i); lb_s(" "); lb_s(rl); lb_flush(); }
    }
#ifdef NB05_PROF
    if ((d->presents % 240) == 0) nb05_dump("present");
#endif
    memwarn_check();
    int main = p_pthread_main_np ? p_pthread_main_np() : 1;
    if (main || !p_dispatch_async_f || !p_main_q) {
        MSG(void, id, SEL, void *)(d->layer, SELR("setContents:"), img);
        p_CGImageRelease(img);
    } else {
        present_job *j = (present_job *)p_malloc(sizeof *j);
        if (!j) { p_CGImageRelease(img); return 0; }
        j->layer = p_retain(d->layer); j->image = img;
        p_dispatch_async_f(p_main_q, j, set_contents_main);
    }
    return 1;
}

static signed char imp_texImageIOSurface(id self, SEL _cmd, void *surf, unsigned target, unsigned ifmt, unsigned width, unsigned height,
                                         unsigned format, unsigned type, unsigned plane, signed char invert) {
    (void)_cmd;
    ectx *c = find_ctx(self);
    if (!c || !surf || !p_IOSurfaceLock) { lg("texImageIOSurface: no context or IOSurface API"); return 0; }
    p_IOSurfaceLock(surf, 1 /* read-only */, NULL);
    const uint8_t *base = (const uint8_t *)p_IOSurfaceGetBaseAddressOfPlane(surf, plane);
    unsigned long bpr = p_IOSurfaceGetBytesPerRowOfPlane(surf, plane);
    unsigned long sw = p_IOSurfaceGetWidthOfPlane(surf, plane), sh = p_IOSurfaceGetHeightOfPlane(surf, plane);
    unsigned pf = p_IOSurfaceGetPixelFormat ? p_IOSurfaceGetPixelFormat(surf) : 0;
    static int nlog;
    if (nlog++ < 8) {
        g_ln = 0; lb_s("[NGLR] texImageIOSurface pf "); lb_x(pf); lb_s(" plane "); lb_d(plane); lb_s(" "); lb_d((long)width); lb_s("x"); lb_d((long)height);
        lb_s(" surf "); lb_d((long)sw); lb_s("x"); lb_d((long)sh); lb_s(" bpr "); lb_d((long)bpr); lb_s(" ifmt "); lb_x(ifmt); lb_s(" fmt "); lb_x(format); lb_s(" type "); lb_x(type); lb_flush();
    }
    int bpp = (type == 0x1401 /* UNSIGNED_BYTE */) ? (format == 0x1908 || format == 0x80E1 ? 4 : format == 0x1907 ? 3 : format == 0x190A ? 2 : 1) : 2;
    signed char ok = 0;
    if (base && width <= sw && height <= sh && (unsigned long)width * (unsigned long)bpp <= bpr) {
        uint8_t *tight = (uint8_t *)p_malloc((unsigned long)width * height * (unsigned long)bpp + 4u);
        if (tight) {
            for (unsigned y = 0; y < height; y++) {
                unsigned sy = invert ? height - 1 - y : y;
                memcpy(tight + (unsigned long)y * width * (unsigned long)bpp, base + (unsigned long)sy * bpr, (unsigned long)width * (unsigned long)bpp);
            }
            ngl_ctx *prev = ngl_current();
            ngl_make_current(c->ngl);
            int al = 0; ngl_glGetIntegerv(0x0CF5, &al);
            ngl_glPixelStorei(0x0CF5, 1);
            ngl_glTexImage2D(target, 0, (int)ifmt, (int)width, (int)height, 0, format, type, tight);
            unsigned e = ngl_glGetError();
            ngl_glPixelStorei(0x0CF5, al ? al : 4);
            ngl_make_current(prev);
            if (p_free) p_free(tight);
            if (e) lgx("texImageIOSurface: glTexImage2D error ", e); else ok = 1;
        }
    } else lg("texImageIOSurface: surface smaller than the requested texture");
    p_IOSurfaceUnlock(surf, 1, NULL);
    return ok;
}

/* ---- EAGLMacroContext (F-018 next layer, nglr53) ------------------------------
 * QuartzCore's GL renderer calls -getMacroContextPrivate and then dispatches
 * through the returned table: word 0 is the GLI context handed back as the first
 * argument, slot (off) is a function.  Layout measured from the 13V604 OpenGLES
 * exports by tools/gen_macroctx.py.  Each slot goes to the same NanoGLES function
 * the export is routed to (or its trap), run on this table's context. */
static void *ng_mc_enter(void *gli) {
    ngl_ctx *prev = ngl_current();
    ectx *c = find_ctx((id)gli);
    if (c && c->ngl != prev) ngl_make_current(c->ngl);
    return prev;
}
static void ng_mc_leave(void *prev) { if (ngl_current() != (ngl_ctx *)prev) ngl_make_current((ngl_ctx *)prev); }
#include "ng_macroctx.h"
static long ng_mc_unknown(void) {
    static int n; if (n++ < 8) lg("EAGLMacroContext: call through a slot with no known GL function");
    ngl_set_error(0x0502u);
    return 0;
}
static const route_ent *g_traps_fwd(void);
static unsigned g_traps_count(void);
static void *imp_getMacroContext(id self, SEL _cmd) {
    (void)_cmd;
    ectx *c = find_ctx(self);
    if (!c) return NULL;
    if (c->mc) return c->mc;
    if (!p_malloc) return NULL;
    void **mc = (void **)p_malloc(NG_MC_BYTES);
    if (!mc) return NULL;
    for (unsigned i = 0; i < NG_MC_BYTES / 4; i++) mc[i] = (void *)ng_mc_unknown;
    mc[0] = (void *)self;
    static int resolved; int routed = 0, trapped = 0;
    for (unsigned k = 0; k < NG_MC_COUNT; k++) {
        if (!resolved) {
            void *f = impl_for(ng_mc_slots[k].name);
            if (f) routed++;
            else {
                const route_ent *t = g_traps_fwd();
                for (unsigned j = 0; j < g_traps_count(); j++) if (streq(t[j].name, ng_mc_slots[k].name)) { f = t[j].target; break; }
                trapped++;
            }
            ng_mc_fn[k] = f ? f : (void *)ng_mc_unknown;
        }
        mc[ng_mc_slots[k].off / 4] = ng_mc_slots[k].wrap;
    }
    if (!resolved) { resolved = 1; lgd("EAGLMacroContext slots routed to ngl: ", routed); lgd("EAGLMacroContext slots trapped: ", trapped); }
    c->mc = mc;
    return mc;
}

/* any EAGLContext / EAGLSharegroup method without an implementation here */
static long imp_trap(id self, SEL _cmd) {
    static SEL seen[64]; static int n;
    for (int i = 0; i < n; i++) if (seen[i] == _cmd) return 0;
    if (n < 64) seen[n++] = _cmd;
    g_ln = 0; lb_s("[NGLR] unimplemented EAGL method called: "); lb_s(p_selName(_cmd)); lb_s(" on "); lb_x((unsigned long)self); lb_flush();
    return 0;
}

/* EAGLSharegroup: plain objects, never stock-initialised */
static id sg_imp_init(id self, SEL _cmd) { (void)_cmd; return super_init(self); }
static id sg_imp_initWithAPI(id self, SEL _cmd, unsigned api) { (void)_cmd; (void)api; return super_init(self); }
static id sg_imp_initWithAPI_compute(id self, SEL _cmd, unsigned api, id x) { (void)_cmd; (void)api; (void)x; return super_init(self); }
static void sg_imp_dealloc(id self, SEL _cmd) {
    (void)_cmd;
    esg *s = find_sg(self);
    if (s) { if (s->label) p_release(s->label); memset(s, 0, sizeof *s); }
    super_dealloc(self);
}
static id sg_imp_debugLabel(id self, SEL _cmd) { (void)_cmd; esg *s = find_sg(self); return s ? s->label : NULL; }
static void sg_imp_setDebugLabel(id self, SEL _cmd, id l) {
    (void)_cmd; esg *s = find_sg(self); if (!s) return;
    if (l) p_retain(l);
    if (s->label) p_release(s->label);
    s->label = l;
}
static unsigned sg_imp_APIs(id self, SEL _cmd) { (void)self; (void)_cmd; return 1u << 2; }

typedef struct mroute { const char *sel; void *imp; } mroute;
static const mroute g_ctx_routes[] = {
    { "init", (void *)imp_init },
    { "initWithAPI:", (void *)imp_initWithAPI },
    { "initWithAPI:sharegroup:", (void *)imp_initWithAPI_sg },
    { "initWithAPI:properties:", (void *)imp_initWithAPI_props },
    { "initWithAPI:sharedWithCompute:", (void *)imp_initWithAPI_compute },
    { "dealloc", (void *)imp_dealloc },
    { "API", (void *)imp_API },
    { "sharegroup", (void *)imp_sharegroup },
    { "debugLabel", (void *)imp_debugLabel },
    { "setDebugLabel:", (void *)imp_setDebugLabel },
    { "isMultiThreaded", (void *)imp_isMultiThreaded },
    { "setMultiThreaded:", (void *)imp_setMultiThreaded },
    { "renderbufferStorage:fromDrawable:", (void *)imp_rbStorage },
    { "presentRenderbuffer:", (void *)imp_present },
    { "texImageIOSurface:target:internalFormat:width:height:format:type:plane:invert:", (void *)imp_texImageIOSurface },
    { "getMacroContextPrivate", (void *)imp_getMacroContext },
    { "GetMacroContextPrivate", (void *)imp_getMacroContext },
};
static const mroute g_sg_routes[] = {
    { "init", (void *)sg_imp_init },
    { "initWithAPI:", (void *)sg_imp_initWithAPI },
    { "initWithAPI:sharedWithCompute:", (void *)sg_imp_initWithAPI_compute },
    { "dealloc", (void *)sg_imp_dealloc },
    { "debugLabel", (void *)sg_imp_debugLabel },
    { "setDebugLabel:", (void *)sg_imp_setDebugLabel },
    { "APIs", (void *)sg_imp_APIs },
};

static int replace_all(Class cls, const mroute *routes, unsigned nroutes, const char *what) {
    unsigned n = 0;
    Method *ml = p_copyMethods(cls, &n);
    int routed = 0, trapped = 0;
    for (unsigned i = 0; i < n; i++) {
        SEL s = p_methName(ml[i]);
        const char *name = p_selName(s);
        const char *types = p_methTypes(ml[i]);
        void *imp = NULL;
        for (unsigned k = 0; k < nroutes; k++) if (streq(routes[k].sel, name)) imp = routes[k].imp;
        if (!imp) { imp = (void *)imp_trap; trapped++; lgs("  trap  ", name); }
        else routed++;
        p_replace(cls, s, (IMP)imp, types);
    }
    if (ml && p_free) p_free(ml);
    g_ln = 0; lb_s("[NGLR] "); lb_s(what); lb_s(": "); lb_d(n); lb_s(" methods, routed "); lb_d(routed); lb_s(", trapped "); lb_d(trapped); lb_flush();
    return (int)n;
}

static void install_eagl_routes(void) {
    g_EAGLContext = p_getClass("EAGLContext");
    g_EAGLSharegroup = p_getClass("EAGLSharegroup");
    g_NSObject = p_getClass("NSObject");
    if (!g_EAGLContext || !g_EAGLSharegroup || !g_NSObject) { lg("EAGL classes not found; EAGL routes NOT installed"); return; }
    if (p_superclass(g_EAGLContext) != g_NSObject || p_superclass(g_EAGLSharegroup) != g_NSObject) {
        lg("EAGLContext/EAGLSharegroup superclass is not NSObject; EAGL routes NOT installed");
        return;
    }
    replace_all(g_EAGLSharegroup, g_sg_routes, sizeof g_sg_routes / sizeof g_sg_routes[0], "EAGLSharegroup");
    replace_all(g_EAGLContext, g_ctx_routes, sizeof g_ctx_routes / sizeof g_ctx_routes[0], "EAGLContext");
    Class meta = p_objGetClass(g_EAGLContext);
    unsigned n = 0;
    Method *ml = p_copyMethods(meta, &n);
    for (unsigned i = 0; i < n; i++) {
        SEL s = p_methName(ml[i]);
        const char *name = p_selName(s);
        void *imp = streq(name, "currentContext") ? (void *)cls_currentContext : streq(name, "setCurrentContext:") ? (void *)cls_setCurrentContext : (void *)imp_trap;
        if (imp == (void *)imp_trap) lgs("  trap  +", name);
        p_replace(meta, s, (IMP)imp, p_methTypes(ml[i]));
    }
    if (ml && p_free) p_free(ml);
    lgd("EAGLContext class methods replaced: ", (long)n);
}

/* ---------------------------------------------------------------- gate */
static void ctex_report(int same);
static void neon_report(int what, int same);
static int has_sub(const char *h, const char *n) {
    for (; *h; h++) { const char *a = h, *b = n; while (*a && *b && *a == *b) { a++; b++; } if (!*b) return 1; }
    return 0;
}
/* n as a whole word (bounded by start, end or a non-alphanumeric byte) */
static int has_word(const char *h, const char *n) {
    for (const char *s = h; *s; s++) {
        const char *a = s, *b = n; while (*a && *b && *a == *b) { a++; b++; }
        if (*b) continue;
        int lb = s == h || !((s[-1] >= 'a' && s[-1] <= 'z') || (s[-1] >= '0' && s[-1] <= '9'));
        int rb = !((*a >= 'a' && *a <= 'z') || (*a >= '0' && *a <= '9'));
        if (lb && rb) return 1;
    }
    return 0;
}
/* ---- img2x: 1x screen, 2x-only assets (F-016, ADR-008) -------------------------
 * The port's device tree says display-scale = 1 (n31/xboot/pack_bundle.py), so
 * MobileGestalt has no main-screen-scale and GSMainScreenScaleFactor() is 1.0.
 * Every watchOS 2.2.2 asset is @2x-only, and watchOS UIKit at 1x returns nil
 * for them (measured: hrhand3, minhand3, Second_Hand_vertup, BigCircle), which
 * makes +[NTKClockHand createTexturesAtlas] insert nil and abort Carousel.
 * When a lookup returns nil, load the SAME name's @2x file from the SAME bundle
 * (NSBundle pathForResource:ofType: + UIImage imageWithContentsOfFile:): the
 * real asset comes back with scale 2 and draws at its true point size. Nothing
 * is synthesised; a name with no @2x file stays nil. */
static id (*orig_imageNamed_b_tc)(id, SEL, id, id, id);
static id (*orig_imageNamed)(id, SEL, id);
static unsigned g_img2x_hits, g_img2x_miss;
/* nglr5: retrying with [UITraitCollection traitCollectionWithDisplayScale:2] also
 * returned nil for every name, so the 2x file is located by NSBundle and loaded
 * with imageWithContentsOfFile:, which reads the @2x suffix and sets scale 2. */
static id g_img2x_cache;   /* NSMutableDictionary "bundlepath/name" -> UIImage */
static id load2x(id name, id bundle) {
    if (!bundle) bundle = MSG(id, id, SEL)(p_getClass("NSBundle"), SELR("mainBundle"));
    if (!bundle) return NULL;
    id ext = MSG(id, id, SEL)(name, SELR("pathExtension"));
    long extlen = ext ? (long)MSG(unsigned, id, SEL)(ext, SELR("length")) : 0;
    id base = extlen ? MSG(id, id, SEL)(name, SELR("stringByDeletingPathExtension")) : name;
    id type = extlen ? ext : nsstr("png");
    id key = MSG(id, id, SEL, id)(MSG(id, id, SEL)(bundle, SELR("bundlePath")), SELR("stringByAppendingPathComponent:"), name);
    /* imageNamed: is called from the snapshot queue as well as the main thread */
    static int (*sync_enter)(id), (*sync_exit)(id);
    if (!sync_enter) { sync_enter = (int (*)(id))dlsym(RTLD_DEFAULT, "objc_sync_enter"); sync_exit = (int (*)(id))dlsym(RTLD_DEFAULT, "objc_sync_exit"); }
    id lock = (id)p_getClass("UIImage");
    sync_enter(lock);
    if (!g_img2x_cache) g_img2x_cache = MSG(id, id, SEL)(p_getClass("NSMutableDictionary"), SELR("new"));
    id hit = MSG(id, id, SEL, id)(g_img2x_cache, SELR("objectForKey:"), key);
    if (hit) hit = p_retain(hit);
    sync_exit(lock);
    if (hit) { p_release(hit); return hit; }   /* the dictionary still holds it */
    id n2 = MSG(id, id, SEL, id)(base, SELR("stringByAppendingString:"), nsstr("@2x"));
    id path = MSG(id, id, SEL, id, id)(bundle, SELR("pathForResource:ofType:"), n2, type);
    id img = path ? MSG(id, id, SEL, id)(p_getClass("UIImage"), SELR("imageWithContentsOfFile:"), path) : NULL;
    if (img) { sync_enter(lock); MSG(void, id, SEL, id, id)(g_img2x_cache, SELR("setObject:forKey:"), img, key); sync_exit(lock); }
    return img;
}
static void img2x_log(const char *what, id name, id r) {
    id d = name ? MSG(id, id, SEL)(name, SELR("description")) : NULL;
    const char *c = d ? MSG(const char *, id, SEL)(d, SELR("UTF8String")) : "(nil)";
    g_ln = 0; lb_s("[NGLR] img2x "); lb_s(what); lb_s(" "); lb_s(c); lb_s(r ? " -> @2x asset" : " -> still nil"); lb_flush();
}
static id hook_imageNamed_b_tc(id cls, SEL cmd, id name, id bundle, id tc) {
    id r = orig_imageNamed_b_tc(cls, cmd, name, bundle, tc);
    if (r || !name) return r;
    /* No exception for a scale-2 trait collection: NTKImageNamed passes the device's own (scale 2)
     * and UIKit still answers nil on this 1x screen, which left NTKLabelCache's dial-numeral atlases
     * empty (Utility/Simple/Chronograph showed SpriteKit's MissingResource red X, sk1-sk6). */
    r = load2x(name, bundle);
    if (r) { if (++g_img2x_hits <= 12) img2x_log("inBundle", name, r); }
    else if (++g_img2x_miss <= 12) img2x_log("inBundle", name, r);
    return r;
}
static id hook_imageNamed(id cls, SEL cmd, id name) {
    id r = orig_imageNamed(cls, cmd, name);
    if (r || !name) return r;
    r = load2x(name, NULL);
    if (r) { if (++g_img2x_hits <= 12) img2x_log("main", name, r); }
    else if (++g_img2x_miss <= 12) img2x_log("main", name, r);
    return r;
}
/* nglr6: +[PUICResources imageNamed:inBundle:shouldCache:] does not use
 * +imageNamed:; it builds "<bundle resourcePath>/<name>" and calls the private
 * -[UIImage initWithContentsOfFile:cache:], whose suffix search also follows the
 * 1x screen scale. Same rule: on nil, load "<path>@2x.<ext or png>" if that file
 * exists. A failed init has already released self, so a fresh object is made. */
static id (*orig_initCF)(id, SEL, id);
static id (*orig_initCFc)(id, SEL, id, int);
static id path2x(id path) {
    if (!path) return NULL;
    id at = nsstr("@2x");
    if (MSG(int, id, SEL, id)(path, SELR("containsString:"), at)) return NULL;
    id ext = MSG(id, id, SEL)(path, SELR("pathExtension"));
    int has_ext = ext && MSG(unsigned, id, SEL)(ext, SELR("length"));
    id base = has_ext ? MSG(id, id, SEL)(path, SELR("stringByDeletingPathExtension")) : path;
    id p2 = MSG(id, id, SEL, id)(base, SELR("stringByAppendingString:"), at);
    p2 = MSG(id, id, SEL, id)(p2, SELR("stringByAppendingPathExtension:"), has_ext ? ext : nsstr("png"));
    id fm = MSG(id, id, SEL)(p_getClass("NSFileManager"), SELR("defaultManager"));
    return MSG(int, id, SEL, id)(fm, SELR("fileExistsAtPath:"), p2) ? p2 : NULL;
}
static void img2x_plog(const char *what, id p2, id r) {
    if (++g_img2x_hits > 24) return;
    const char *c = MSG(const char *, id, SEL)(p2, SELR("UTF8String"));
    g_ln = 0; lb_s("[NGLR] img2x "); lb_s(what); lb_s(" "); lb_s(c); lb_s(r ? " -> loaded" : " -> FAILED"); lb_flush();
}
static id hook_initCF(id self, SEL cmd, id path) {
    id r = orig_initCF(self, cmd, path);
    if (r) return r;
    id p2 = path2x(path);
    if (!p2) return NULL;
    id fresh = MSG(id, id, SEL)(p_getClass("UIImage"), SELR("alloc"));
    r = orig_initCF(fresh, cmd, p2);
    img2x_plog("initWithContentsOfFile:", p2, r);
    return r;
}
static id hook_initCFc(id self, SEL cmd, id path, int cache) {
    id r = orig_initCFc(self, cmd, path, cache);
    if (r) return r;
    id p2 = path2x(path);
    if (!p2) return NULL;
    id fresh = MSG(id, id, SEL)(p_getClass("UIImage"), SELR("alloc"));
    r = orig_initCFc(fresh, cmd, p2, cache);
    img2x_plog("initWithContentsOfFile:cache:", p2, r);
    return r;
}

static void install_img2x(void) {
    Class img = p_getClass("UIImage");
    Class meta = img ? p_objGetClass((id)img) : NULL;
    if (!meta) { lg("img2x: UIImage not loaded; NOT installed"); return; }
    orig_imageNamed_b_tc = (__typeof__(orig_imageNamed_b_tc))p_replace(meta, SELR("imageNamed:inBundle:compatibleWithTraitCollection:"),
                                                                      (IMP)hook_imageNamed_b_tc, "@20@0:4@8@12@16");
    if (!orig_imageNamed_b_tc) { lg("img2x: +imageNamed:inBundle:compatibleWithTraitCollection: not found; NOT installed"); return; }
    orig_imageNamed = (__typeof__(orig_imageNamed))p_replace(meta, SELR("imageNamed:"), (IMP)hook_imageNamed, "@12@0:4@8");
    orig_initCF = (__typeof__(orig_initCF))p_replace(img, SELR("initWithContentsOfFile:"), (IMP)hook_initCF, "@12@0:4@8");
    orig_initCFc = (__typeof__(orig_initCFc))p_replace(img, SELR("initWithContentsOfFile:cache:"), (IMP)hook_initCFc, "@16@0:4@8B12");
    if (!orig_initCF || !orig_initCFc) lg("img2x: an initWithContentsOfFile: variant was not found (logged, continuing)");
    lg(orig_imageNamed ? "img2x installed (+imageNamed:inBundle:compatibleWithTraitCollection:, +imageNamed:)"
                       : "img2x installed (+imageNamed:inBundle:compatibleWithTraitCollection: only)");
}

/* ---- nosnap: no boot-time thumbnail batch (F-017, experiment) ----------------
 * -[NTKFaceSnapshotController _cleanCache] renders a live SpriteKit/Jet scene
 * for every library AND potential face to refresh switcher thumbnails. On the
 * 62 MiB target those scenes stay cached by SpriteKit/Jet (contexts with
 * retainCount ~30) and exhaust RAM (nglr7-nglr14). With "nosnap" the batch is
 * skipped and logged; thumbnails stay dirty. Nothing else in NTK is changed. */
static unsigned g_nosnap_calls;
static void hook_cleanCache(id self, SEL cmd) {
    (void)self; (void)cmd;
    if (++g_nosnap_calls <= 8) lgd("nosnap: skipped -[NTKFaceSnapshotController _cleanCache] #", (long)g_nosnap_calls);
}
static void install_nosnap(void) {
    Class c = p_getClass("NTKFaceSnapshotController");
    if (!c) { lg("nosnap: NTKFaceSnapshotController not loaded yet; NOT installed"); return; }
    IMP old = p_replace(c, SELR("_cleanCache"), (IMP)hook_cleanCache, "v8@0:4");
    lg(old ? "nosnap installed (-[NTKFaceSnapshotController _cleanCache] skipped)" : "nosnap: _cleanCache not found; added a no-op (check the OS version)");
}

/* ---- snapflush: does a CA flush between thumbnail snapshots free the contexts? (F-017) ----
 * Advisor hypothesis (verified part: synchronouslyUpdateAllSnapshots runs the whole batch
 * synchronously on the caller's thread): with no run-loop turn between snapshots, the
 * CATransaction commit and any deferred teardown never run, so the SpriteKit views and
 * their contexts stay alive. With "snapflush", after each -_cleanFace: returns we call
 * +[CATransaction flush] and log live contexts and heap before/after. Diagnostic only. */
static IMP g_cleanFace_orig;
static int g_snap_flush;
static int g_snap_pool;
static void *(*p_arpush)(void);
static void (*p_arpop)(void *);
/* viewlife: do SpriteKit views and NTK face view controllers die after their snapshot? */
static int g_skv_dealloc, g_fvc_dealloc;
static IMP g_skv_dealloc_orig, g_fvc_dealloc_orig;
static void lifelog(const char *what) {
    static int n; if (++n > 80) return;
    g_ln = 0; lb_s("[NGLR] viewlife "); lb_s(what); lb_s(" SKView dealloc "); lb_d(g_skv_dealloc);
    lb_s(" NTKFaceViewController dealloc "); lb_d(g_fvc_dealloc); lb_s(" live ctx "); lb_d(g_live_ctx);
    lb_s(" heapKB "); lb_d((long)(ngl_heap_bytes(NULL) >> 10)); lb_flush();
}
static void hook_skv_dealloc(id self, SEL cmd) { g_skv_dealloc++; lifelog("SKView dealloc"); ((void (*)(id, SEL))g_skv_dealloc_orig)(self, cmd); }
static void hook_fvc_dealloc(id self, SEL cmd) { g_fvc_dealloc++; lifelog("NTKFaceViewController dealloc"); ((void (*)(id, SEL))g_fvc_dealloc_orig)(self, cmd); }
static void install_viewlife(void) {
    Class sk = p_getClass("SKView"), fvc = p_getClass("NTKFaceViewController");
    if (!sk || !fvc) { lg("viewlife: SKView or NTKFaceViewController not loaded; NOT installed"); return; }
    /* No init hooks: nglr18 aborted Carousel early with by-value CGRect init hooks (ABI not
     * verified), so only the argument-free deallocs are counted. SKView creations = contexts. */
    g_skv_dealloc_orig = p_replace(sk, SELR("dealloc"), (IMP)hook_skv_dealloc, "v8@0:4");
    g_fvc_dealloc_orig = p_replace(fvc, SELR("dealloc"), (IMP)hook_fvc_dealloc, "v8@0:4");
    lg((g_skv_dealloc_orig && g_fvc_dealloc_orig) ? "viewlife installed (SKView dealloc, NTKFaceViewController dealloc)" : "viewlife: a method was missing; counts are incomplete");
}
/* snapgen=K+M (factory tool, MEMORY-PLAN P4a): NTK keeps face thumbnails on disk
 * (Caches/ClockFaceSnapshots + SnapshotContexts.archive) and skips a face whose stored
 * context is still valid.  To build that cache within 62 MiB, one boot lets only the
 * faces with first-seen index K..K+M-1 through -_cleanFace:; the others stay dirty
 * and are left for other boots.  Apple's own code renders and stores every thumbnail. */
static const char *(*p_className)(Class);
static int g_sg_k = -1, g_sg_m = 0;
static void *g_sg_seen[64]; static int g_sg_n;
static int snapgen_allow(id face) {
    if (g_sg_k < 0) return 1;
    int i = 0;
    while (i < g_sg_n && g_sg_seen[i] != (void *)face) i++;
    int fresh = (i == g_sg_n);
    if (fresh && g_sg_n < 64) g_sg_seen[g_sg_n++] = (void *)face;
    int ok = i >= g_sg_k && i < g_sg_k + g_sg_m;
    if (fresh) {
        Class c = p_objGetClass ? p_objGetClass(face) : NULL;
        g_ln = 0; lb_s("[NGLR] snapgen face #"); lb_d(i); lb_s(" "); lb_s(c && p_className ? p_className(c) : "?");
        lb_s(ok ? " render" : " skip"); lb_flush();
    }
    return ok;
}
/* ---- ctxrr (F-017 holder hunt): who retains the SpriteKit contexts? -----------
 * -retain / -release are added to EAGLContext (the runtime then routes objc_retain
 * through them). Each call walks 6 caller frames (frame pointers, as in touchroute)
 * and is counted per call site. At snapshots #13 and #26 the sites are printed with
 * net counts and symbolised in the guest: dladdr for exported C symbols, and the
 * nearest ObjC method IMP of the same image (objc_copyClassNamesForImage), so the
 * log names -[Class selector] directly. Diagnostic only. */
#define RR_FR 10
typedef struct rrsite { void *f[RR_FR]; int kind; int cnt; } rrsite;
static rrsite g_rr[1500]; static int g_rr_n, g_rr_drop, g_rr_on;
static IMP g_ns_retain, g_ns_release;
typedef struct { const char *fname; void *fbase; const char *sname; void *saddr; } rr_dl;
static int (*p_rr_dladdr)(const void *, rr_dl *);
static void rr_note(int kind) {
    void *f[RR_FR] = { 0 };
    void **fp = (void **)__builtin_frame_address(1);   /* frame of the hook's caller chain */
    for (int i = 0; i < RR_FR && fp; i++) {
        f[i] = fp[1];
        void **nfp = (void **)fp[0];
        if (nfp <= fp) break;
        fp = nfp;
    }
    if (p_mutex_lock) p_mutex_lock(&g_rr_mu);
    int i = 0;
    for (; i < g_rr_n; i++) if (g_rr[i].kind == kind && !__builtin_memcmp(g_rr[i].f, f, sizeof f)) break;
    if (i < g_rr_n) g_rr[i].cnt++;
    else if (g_rr_n < (int)(sizeof g_rr / sizeof g_rr[0])) { __builtin_memcpy(g_rr[g_rr_n].f, f, sizeof f); g_rr[g_rr_n].kind = kind; g_rr[g_rr_n].cnt = 1; g_rr_n++; }
    else g_rr_drop++;
    if (p_mutex_unlock) p_mutex_unlock(&g_rr_mu);
}
static void rr_sym(void *a);
static IMP g_skv_retain_o, g_skv_release_o;
static IMP g_skv_autorel_o; static int g_in_clean;
static void rr_stack(const char *what, id self) {
    static int n; if (++n > 60) return;
    g_ln = 0; lb_s("[NGLR] ctxrr AUTORELEASE "); lb_s(what); lb_s(" "); lb_x((unsigned long)self); lb_s(g_in_clean ? " inside _cleanFace:" : " OUTSIDE _cleanFace:"); lb_s(" live ctx "); lb_d(g_live_ctx); lb_flush();
    void **fp = (void **)__builtin_frame_address(0);
    for (int i = 0; i < 18 && fp; i++) {
        g_ln = 0; lb_s("[NGLR] ctxrr    "); lb_x((unsigned long)fp[1]); lb_flush();
        void **nfp = (void **)fp[0]; if (nfp <= fp) break; fp = nfp;
    }
}
static IMP g_fv_autorel_o, g_fvc_autorel_o;
static id hook_fv_autorel(id self, SEL cmd) { if (g_rr_on && !g_in_clean) rr_stack("NTKFaceView", self); return ((id (*)(id, SEL))g_fv_autorel_o)(self, cmd); }
static id hook_fvc_autorel(id self, SEL cmd) { if (g_rr_on && !g_in_clean) rr_stack("NTKFaceViewController", self); return ((id (*)(id, SEL))g_fvc_autorel_o)(self, cmd); }
static void rr_last(const char *what, id self);
static IMP g_fv_rel_o, g_fvc_rel_o;
static void wl_note(id o, char k); static void wl_forget(id o);
static IMP g_fv_ret_o;
static id hook_fv_ret(id self, SEL cmd) { if (g_rr_on) wl_note(self, '+'); return ((id (*)(id, SEL))g_fv_ret_o)(self, cmd); }
static void hook_fv_rel(id self, SEL cmd) { if (g_rr_on) { wl_note(self, '-'); if (MSG(unsigned, id, SEL)(self, SELR("retainCount")) == 1) { rr_last("NTKFaceView", self); wl_forget(self); } } ((void (*)(id, SEL))g_fv_rel_o)(self, cmd); }
static void *(*p_cls_ivar)(Class, const char *);
static id (*p_obj_ivar)(id, void *);
static void hook_fvc_rel(id self, SEL cmd) { if (g_rr_on && MSG(unsigned, id, SEL)(self, SELR("retainCount")) == 1) rr_last("NTKFaceViewController", self); ((void (*)(id, SEL))g_fvc_rel_o)(self, cmd); }
static id hook_skv_autorel(id self, SEL cmd) { if (g_rr_on && !g_in_clean) rr_stack("SKView", self); return ((id (*)(id, SEL))g_skv_autorel_o)(self, cmd); }
/* ctxrr watch list: SKViews first touched inside -_cleanFace:, with their last 32
 * retain/release stacks, so a census after the batch names what still holds one. */
struct blk { void *isa; int flags, reserved; void (*invoke)(void *); };
#define WL_N 16
#define WL_EV 400
typedef struct { id o; int n; char cls[24]; struct { char k; void *f[8]; } ev[WL_EV]; } wlent;
static wlent g_wl[WL_N];
static wlent *wl_find(id o, int add) {
    for (int i = 0; i < WL_N; i++) if (g_wl[i].o == o) return &g_wl[i];
    if (!add) return NULL;
    for (int i = 0; i < WL_N; i++) if (!g_wl[i].o) { memset(&g_wl[i], 0, sizeof g_wl[i]); g_wl[i].o = o; const char *cn = p_className ? p_className(MSG(Class, id, SEL)(o, SELR("class"))) : "?"; for (int c = 0; c < 23 && cn[c]; c++) g_wl[i].cls[c] = cn[c]; return &g_wl[i]; }
    return NULL;
}
static void wl_note(id o, char k) {
    wlent *w = wl_find(o, g_in_clean > 0); if (!w) return;
    int j = w->n++ % WL_EV; w->ev[j].k = k;
    void **fp = (void **)__builtin_frame_address(1);
    for (int i = 0; i < 8; i++) { w->ev[j].f[i] = fp ? fp[1] : NULL; if (!fp) continue; void **nfp = (void **)fp[0]; fp = (nfp > fp) ? nfp : NULL; }
}
static void wl_forget(id o) { wlent *w = wl_find(o, 0); if (w) w->o = NULL; }
/* Conservative referrer scan (like leaks/heap): walk every in-use malloc block of every
 * zone in-process, report the blocks whose words contain the target address, and name
 * the block's class when its first word is a registered class. Two levels deep. */
typedef struct { unsigned long address, size; } vmr;
typedef struct { void *reserved[2]; void *size; void *malloc, *calloc, *valloc, *free, *realloc, *destroy; const char *zone_name;
                 void *batch_malloc, *batch_free; struct mzi { int (*enumerator)(unsigned, void *, unsigned, unsigned long, void *, void (*)(unsigned, void *, unsigned, vmr *, unsigned)); } *introspect; } mzone;
static unsigned long g_sc_tgt; static int g_sc_hits; static unsigned long g_sc_found[24], g_sc_fsz[24];
static Class *g_cls; static int g_ncls;
static const char *cls_of(unsigned long blk) {
    if (!g_cls) { int (*gl)(Class *, int) = (int (*)(Class *, int))dlsym(RTLD_DEFAULT, "objc_getClassList");
        void *(*ma)(unsigned long) = (void *(*)(unsigned long))dlsym(RTLD_DEFAULT, "malloc");
        int n = gl(NULL, 0); g_cls = ma(sizeof(Class) * (n + 16)); g_ncls = gl(g_cls, n + 16); for (int gap = g_ncls / 2; gap > 0; gap /= 2) for (int i = gap; i < g_ncls; i++) { Class t = g_cls[i]; int j = i; for (; j >= gap && (unsigned long)g_cls[j - gap] > (unsigned long)t; j -= gap) g_cls[j] = g_cls[j - gap]; g_cls[j] = t; } }
    unsigned long isa = *(unsigned long *)blk;
    int lo = 0, hi = g_ncls - 1;
    while (lo <= hi) { int m = (lo + hi) / 2; unsigned long v = (unsigned long)g_cls[m]; if (v == isa) return p_className((Class)isa); if (v < isa) lo = m + 1; else hi = m - 1; }
    return NULL;
}
static void sc_rec(unsigned task, void *ctx, unsigned type, vmr *r, unsigned n) {
    (void)task; (void)ctx; (void)type;
    for (unsigned i = 0; i < n; i++) {
        unsigned long *w = (unsigned long *)r[i].address; unsigned nw = r[i].size / 4;
        if (r[i].address == g_sc_tgt) continue;
        for (unsigned k = 0; k < nw; k++) if (w[k] == g_sc_tgt) { if (g_sc_hits < 24) { g_sc_found[g_sc_hits] = r[i].address; g_sc_fsz[g_sc_hits] = r[i].size; } g_sc_hits++; break; }
    }
}
static void heap_refs(unsigned long tgt, int depth) {
    static unsigned (*gz)(unsigned, void *, unsigned long **, unsigned *); static unsigned *selfp;
    if (!gz) { gz = (unsigned (*)(unsigned, void *, unsigned long **, unsigned *))dlsym(RTLD_DEFAULT, "malloc_get_all_zones"); selfp = (unsigned *)dlsym(RTLD_DEFAULT, "mach_task_self_"); }
    unsigned long *zones = NULL; unsigned nz = 0;
    if (!gz || gz(*selfp, NULL, &zones, &nz) != 0) { lg("census heap scan: malloc_get_all_zones failed"); return; }
    g_sc_tgt = tgt; g_sc_hits = 0;
    static int once; if (!once++) { g_ln = 0; lb_s("[NGLR] census zones "); lb_d(nz); for (unsigned z = 0; z < nz; z++) { mzone *mz = (mzone *)zones[z]; lb_s(" "); lb_s(mz && mz->zone_name ? mz->zone_name : "?"); } lb_flush(); }
    for (unsigned z = 0; z < nz; z++) { mzone *mz = (mzone *)zones[z]; if (mz && mz->introspect && mz->introspect->enumerator) mz->introspect->enumerator(*selfp, NULL, 1, zones[z], NULL, sc_rec); }
    int hits = g_sc_hits; unsigned long f[24], fs[24]; for (int i = 0; i < hits && i < 24; i++) { f[i] = g_sc_found[i]; fs[i] = g_sc_fsz[i]; }
    for (int i = 0; i < hits && i < 24; i++) {
        const char *cn = cls_of(f[i]);
        g_ln = 0; lb_s("[NGLR] census "); for (int d = 0; d <= depth; d++) lb_s("  "); lb_s("<- "); lb_x(f[i]); lb_s(" size "); lb_d((long)fs[i]); lb_s(" "); lb_s(cn ? cn : "(not an object)");
        if (cn) { lb_s(" rc "); lb_d((long)MSG(unsigned, id, SEL)((id)f[i], SELR("retainCount"))); } lb_flush();
        if (cn && cn[0] == '_' && cn[1] == '_' && cn[2] == 'N' && cn[3] == 'S' && cn[4] == 'M') {   /* __NSMallocBlock__: name its code */
            struct blk *b = (struct blk *)f[i]; g_ln = 0; lb_s("[NGLR] census        block invoke "); lb_x((unsigned long)b->invoke); rr_sym((void *)b->invoke); lb_flush(); }
        int follow = depth == 0 || (cn && depth < 5 && (!__builtin_strcmp(cn, "UIViewAnimationBlockDelegate") || !__builtin_strcmp(cn, "UIViewAnimationState") || !__builtin_strncmp(cn, "CA", 2) || !__builtin_strncmp(cn, "__NSMallocBlock", 15) || !__builtin_strncmp(cn, "__NSDictionary", 14) || !__builtin_strncmp(cn, "__NSArray", 9) || !__builtin_strncmp(cn, "__NSCF", 6)));
        if (follow && depth < 5) heap_refs(f[i], depth + 1);
    }
    if (hits > 24) { g_ln = 0; lb_s("[NGLR] census   ... "); lb_d(hits); lb_s(" referrers"); lb_flush(); }
}
static IMP g_vas_start_o, g_vas_stop_o; static int g_vas_start, g_vas_stop, g_vas_stop_fin;
static void hook_vas_start(id self, SEL cmd, id anim) { g_vas_start++; ((void (*)(id, SEL, id))g_vas_start_o)(self, cmd, anim); }
static void pa_done(id anim);
static void hook_vas_stop(id self, SEL cmd, id anim, signed char fin) { g_vas_stop++; if (fin) g_vas_stop_fin++; pa_done(anim); ((void (*)(id, SEL, id, signed char))g_vas_stop_o)(self, cmd, anim, fin); }
static IMP g_addanim_o; static int g_addanim, g_addanim_nowin; static char g_adeleg[4][32]; static int g_nadeleg;
#define PA_N 96
static struct { id anim, layer; char key[20], vcls[28]; int t, gone; } g_pa[PA_N]; static int g_pa_n;
static IMP g_ldealloc_o;
static void hook_ldealloc(id self, SEL cmd) { for (int i = 0; i < g_pa_n; i++) if (g_pa[i].layer == self) { g_pa[i].layer = 0; g_pa[i].gone = 1; } ((void (*)(id, SEL))g_ldealloc_o)(self, cmd); }
static void hook_addanim(id self, SEL cmd, id anim, id key) {
    g_addanim++;
    if (g_pa_n < PA_N) { int i = g_pa_n++; g_pa[i].anim = anim; g_pa[i].layer = self; g_pa[i].t = g_addanim;
        const char *k = key ? MSG(const char *, id, SEL)(key, SELR("UTF8String")) : "(nil)"; int j = 0; for (; k && k[j] && j < 19; j++) g_pa[i].key[j] = k[j]; g_pa[i].key[j] = 0;
        id ld = MSG(id, id, SEL)(self, SELR("delegate")); const char *vc = ld ? p_className(MSG(Class, id, SEL)(ld, SELR("class"))) : "(nil)";
        for (j = 0; vc[j] && j < 27; j++) g_pa[i].vcls[j] = vc[j]; g_pa[i].vcls[j] = 0; }
    id d = MSG(id, id, SEL)(anim, SELR("delegate"));
    const char *cn = d ? p_className(MSG(Class, id, SEL)(d, SELR("class"))) : "(nil)";
    int k; for (k = 0; k < g_nadeleg; k++) if (!__builtin_strcmp(g_adeleg[k], cn)) break;
    if (k == g_nadeleg && g_nadeleg < 4) { int j = 0; for (; cn[j] && j < 31; j++) g_adeleg[g_nadeleg][j] = cn[j]; g_adeleg[g_nadeleg][j] = 0; g_nadeleg++; }
    ((void (*)(id, SEL, id, id))g_addanim_o)(self, cmd, anim, key);
}
/* QuartzCore 13V604 statics (text identical to 13V144, whose local symbols name them):
 * CA::Layer::set_next_animation_time reads three callback lists and dont_dispatch_animation_callbacks. */
static unsigned long g_qc_slide; static int g_mainq_ran, g_mainq_sent;
static void mainq_probe(void *c) { (void)c; g_mainq_ran++; }
static int xl_len(unsigned long head) { int n = 0; unsigned long *p = (unsigned long *)head; while (p && n < 999) { n++; p = (unsigned long *)p[1]; } return n; }
static void ca_cb_line(void) {
    if (!g_qc_slide) { rr_dl di; void *f = dlsym(RTLD_DEFAULT, "CACurrentMediaTime"); if (f && p_rr_dladdr && p_rr_dladdr(f, &di)) g_qc_slide = (unsigned long)di.fbase - 0x22d94000; }
    if (!g_qc_slide) { lg("census ca: no slide"); return; }
    unsigned long l64 = *(unsigned long *)(0x30231764 + g_qc_slide), l68 = *(unsigned long *)(0x30231768 + g_qc_slide), l6c = *(unsigned long *)(0x3023176c + g_qc_slide);
    unsigned char dd = *(unsigned char *)(0x30231770 + g_qc_slide);
    g_ln = 0; lb_s("[NGLR] census ca lists start "); lb_d(xl_len(l68)); lb_s(" 764 "); lb_d(xl_len(l64)); lb_s(" 76c "); lb_d(xl_len(l6c));
    lb_s(" dont_dispatch "); lb_d(dd); lb_s(" mainq sent "); lb_d(g_mainq_sent); lb_s(" ran "); lb_d(g_mainq_ran); lb_flush();
    void (*da)(void *, void *, void (*)(void *)) = (void (*)(void *, void *, void (*)(void *)))dlsym(RTLD_DEFAULT, "dispatch_async_f");
    void *mq = dlsym(RTLD_DEFAULT, "_dispatch_main_q");
    if (da && mq) { g_mainq_sent++; da(mq, NULL, mainq_probe); }
}
static void wl_census(void); static void pa_dump(void);
static void *ca_watch_thr(void *arg) {
    (void)arg; unsigned (*sl)(unsigned) = (unsigned (*)(unsigned))dlsym(RTLD_DEFAULT, "sleep");
    for (int i = 0; i < 12; i++) { sl(15); g_ln = 0; lb_s("[NGLR] census later t+"); lb_d((i + 1) * 15); lb_flush(); ca_cb_line();
        g_ln = 0; lb_s("[NGLR] census later didStart "); lb_d(g_vas_start); lb_s(" didStop "); lb_d(g_vas_stop); lb_flush();
        if (i == 3 || i == 8) { lg("census later rescan"); pa_dump(); } }
    return 0;
}
static void pa_done(id anim) { for (int i = 0; i < g_pa_n; i++) if (g_pa[i].anim == anim) g_pa[i].anim = 0; }
static void pa_dump(void) {
    for (int i = 0; i < g_pa_n; i++) if (g_pa[i].anim) {
        g_ln = 0; lb_s("[NGLR] census pending anim #"); lb_d(g_pa[i].t); lb_s(" key "); lb_s(g_pa[i].key); lb_s(" view "); lb_s(g_pa[i].vcls);
        lb_s(g_pa[i].gone ? " layer FREED" : " layer alive"); lb_flush(); }
}
static void vas_line(const char *when) {
    ca_cb_line(); g_ln = 0; lb_s("[NGLR] census animations "); lb_s(when); lb_s(" didStart "); lb_d(g_vas_start); lb_s(" didStop "); lb_d(g_vas_stop); lb_s(" (finished "); lb_d(g_vas_stop_fin); lb_s(") addAnimation "); lb_d(g_addanim); lb_s(" delegates"); for (int k = 0; k < g_nadeleg; k++) { lb_s(" "); lb_s(g_adeleg[k]); } lb_flush(); }
static void wl_census(void) {
    vas_line("at census");
    {   static int started; if (!started++) { int (*pc)(void *, void *, void *(*)(void *), void *) = (int (*)(void *, void *, void *(*)(void *), void *))dlsym(RTLD_DEFAULT, "pthread_create");
            unsigned long th[2]; if (pc) pc(th, NULL, ca_watch_thr, NULL); } }
    {   void *(*rlm)(void) = (void *(*)(void))dlsym(RTLD_DEFAULT, "CFRunLoopGetMain");
        id (*cd)(void *) = (id (*)(void *))dlsym(RTLD_DEFAULT, "CFCopyDescription");
        id desc = cd(rlm()); const char *u = MSG(const char *, id, SEL)(desc, SELR("UTF8String"));
        /* print each observer line once (the description repeats per mode) */
        const char *q = u; int nl = 0;
        while (q && *q && nl < 60) {
            const char *e = q; while (*e && *e != '\n') e++;
            int obs = 0; for (const char *t = q; t + 8 < e; t++) if (t[0]=='C'&&t[1]=='F'&&t[2]=='R'&&t[3]=='u'&&t[4]=='n'&&t[5]=='L'&&t[6]=='o'&&t[7]=='o'&&t[8]=='p') { if (e - t > 20 && t[9]=='O') { obs = 1; break; } }
            if (obs) { g_ln = 0; lb_s("[NGLR] census rl "); int w = 0; for (const char *t = q; t < e && w < 200; t++, w++) { char c[2] = { *t, 0 }; lb_s(c); } lb_flush(); nl++; }
            q = *e ? e + 1 : e;
        }
    }
    {   id app = MSG(id, id, SEL)((id)p_getClass("UIApplication"), SELR("sharedApplication"));
        lg("census heap-scan control: referrers of the UIApplication instance");
        heap_refs((unsigned long)app, 5);
        g_ln = 0; lb_s("[NGLR] census control hits "); lb_d(g_sc_hits); lb_flush(); }
    {   /* pending Pepper commit handlers (PUICTransactionCommitCoordinator _commitHandlers) */
        Class pc = p_getClass("PUICTransactionCommitCoordinator");
        id sh = pc ? MSG(id, id, SEL)((id)pc, SELR("_sharedInstance")) : NULL;
        void *iv = (sh && p_cls_ivar) ? p_cls_ivar(pc, "_commitHandlers") : NULL;
        id arr = iv ? p_obj_ivar(sh, iv) : NULL;
        unsigned n = arr ? MSG(unsigned, id, SEL)(arr, SELR("count")) : 0;
        g_ln = 0; lb_s("[NGLR] census PUIC commitHandlers "); lb_d(n); lb_s(sh ? "" : " (no shared instance)"); lb_flush();
        for (unsigned i = 0; i < n && i < 16; i++) { struct blk *b = (struct blk *)MSG(id, id, SEL, unsigned)(arr, SELR("objectAtIndex:"), i);
            g_ln = 0; lb_s("[NGLR] census  handler "); lb_x((unsigned long)b->invoke); rr_sym((void *)b->invoke); lb_flush(); }
    }
    for (int i = 0; i < WL_N; i++) if (g_wl[i].o) {
        id o = g_wl[i].o; id sv = MSG(id, id, SEL)(o, SELR("superview")), win = MSG(id, id, SEL)(o, SELR("window"));
        g_ln = 0; lb_s("[NGLR] census watched "); lb_s(g_wl[i].cls); lb_s(" "); lb_x((unsigned long)o); lb_s(" rc "); lb_d((long)MSG(unsigned, id, SEL)(o, SELR("retainCount")));
        lb_s(" superview "); lb_s(sv && p_className ? p_className(MSG(Class, id, SEL)(sv, SELR("class"))) : "nil");
        lb_s(" window "); lb_s(win ? "yes" : "nil"); lb_s(" events "); lb_d(g_wl[i].n); lb_flush();
        heap_refs((unsigned long)o, 0);
        int n = g_wl[i].n, from = n > WL_EV ? n - WL_EV : 0;
        for (int e = from; e < n; e++) {
            int j = e % WL_EV; g_ln = 0; lb_s("[NGLR] census  "); lb_s(g_wl[i].ev[j].k == '+' ? "retain" : "release"); lb_flush();
            for (int f = 0; f < 8 && g_wl[i].ev[j].f[f]; f++) { g_ln = 0; lb_s("[NGLR] ctxrr    "); lb_x((unsigned long)g_wl[i].ev[j].f[f]); lb_flush(); }
        }
    }
}
static id hook_skv_retain(id self, SEL cmd) { if (g_rr_on) { rr_note(2); } return ((id (*)(id, SEL))g_skv_retain_o)(self, cmd); }
/* the release that drops the count to zero names the last holder: log its stack */
static void rr_last(const char *what, id self) {
    static int n; if (++n > 60) return;
    g_ln = 0; lb_s("[NGLR] ctxrr LAST release "); lb_s(what); lb_s(" "); lb_x((unsigned long)self); lb_s(" live ctx "); lb_d(g_live_ctx); lb_flush();
    void **fp = (void **)__builtin_frame_address(0);
    for (int i = 0; i < 16 && fp; i++) {
        g_ln = 0; lb_s("[NGLR] ctxrr    "); lb_x((unsigned long)fp[1]); rr_sym(fp[1]); lb_flush();
        void **nfp = (void **)fp[0]; if (nfp <= fp) break; fp = nfp;
    }
}
static void hook_skv_release(id self, SEL cmd) {
    if (g_rr_on) { rr_note(3); if (MSG(unsigned, id, SEL)(self, SELR("retainCount")) == 1) { rr_last("SKView", self); wl_forget(self); } }
    ((void (*)(id, SEL))g_skv_release_o)(self, cmd);
}
static id hook_ctx_retain(id self, SEL cmd) { if (g_rr_on) rr_note(0); return ((id (*)(id, SEL))g_ns_retain)(self, cmd); }
static void hook_ctx_release(id self, SEL cmd) {
    if (g_rr_on) { rr_note(1); if (MSG(unsigned, id, SEL)(self, SELR("retainCount")) == 1) rr_last("EAGLContext", self); }
    ((void (*)(id, SEL))g_ns_release)(self, cmd);
}
/* nearest symbol at or below a, preferring an ObjC method of the same image */
static const char **(*p_cnames)(const char *, unsigned *);
static IMP (*p_methImp)(Method);
static void rr_sym(void *a) {
    rr_dl di = { 0 };
    if (!a || !p_rr_dladdr || !p_rr_dladdr(a, &di)) { lb_s(" ?"); return; }
    const char *img = di.fname ? di.fname : "?"; for (const char *q = img; *q; q++) if (*q == '/') img = q + 1;
    unsigned long best = di.saddr ? (unsigned long)di.saddr : 0; const char *bcls = NULL, *bsel = NULL; int bmeta = 0;
    if (p_cnames && di.fname && p_methImp) {
        unsigned nc = 0; const char **names = p_cnames(di.fname, &nc);
        for (unsigned c = 0; names && c < nc; c++) {
            Class k = p_getClass(names[c]); if (!k) continue;
            for (int meta = 0; meta < 2; meta++) {
                Class kk = meta ? p_objGetClass(k) : k; unsigned nm = 0;
                Method *ml = p_copyMethods(kk, &nm);
                for (unsigned m = 0; m < nm; m++) {
                    unsigned long imp = (unsigned long)p_methImp(ml[m]) & ~1ul;
                    if (imp <= (unsigned long)a && imp >= best) { best = imp; bcls = names[c]; bsel = p_selName(p_methName(ml[m])); bmeta = meta; }
                }
                if (ml) p_free(ml);
            }
        }
        if (names) p_free((void *)names);
    }
    lb_s(" "); lb_s(img); lb_s(":");
    if (bcls) { lb_s(bmeta ? "+[" : "-["); lb_s(bcls); lb_s(" "); lb_s(bsel); lb_s("]"); }
    else if (di.sname) lb_s(di.sname);
    else lb_s("?");
    lb_s("+0x"); lb_x((unsigned long)a - best);
}
static void rr_dump(const char *when) {
    g_ln = 0; lb_s("[NGLR] ctxrr dump "); lb_s(when); lb_s(" sites "); lb_d(g_rr_n); lb_s(" dropped "); lb_d(g_rr_drop); lb_s(" live ctx "); lb_d(g_live_ctx); lb_flush();
    static const char *const kn[4] = { "ctx retain x", "ctx release x", "skview retain x", "skview release x" };
    for (int pass = 0; pass < 4; pass++)
        for (int i = 0; i < g_rr_n; i++) {
            if (g_rr[i].kind != pass) continue;
            g_ln = 0; lb_s("[NGLR] ctxrr "); lb_s(kn[pass]); lb_d(g_rr[i].cnt); lb_flush();
            for (int k = 0; k < RR_FR && g_rr[i].f[k]; k++) { g_ln = 0; lb_s("[NGLR] ctxrr    "); lb_x((unsigned long)g_rr[i].f[k]); rr_sym(g_rr[i].f[k]); lb_flush(); }
        }
}
static void install_ctxrr(void) {
#define RSX(var, name) var = (__typeof__(var))dlsym(RTLD_DEFAULT, name)
    RSX(p_rr_dladdr, "dladdr"); RSX(p_cnames, "objc_copyClassNamesForImage"); RSX(p_methImp, "method_getImplementation");
    IMP (*getImp)(Class, SEL); RSX(getImp, "class_getMethodImplementation");
#undef RSX
    if (!g_EAGLContext || !g_NSObject || !getImp) { lg("ctxrr: EAGLContext/NSObject missing; NOT installed"); return; }
    g_ns_retain = getImp(g_NSObject, SELR("retain")); g_ns_release = getImp(g_NSObject, SELR("release"));
    p_replace(g_EAGLContext, SELR("retain"), (IMP)hook_ctx_retain, "@8@0:4");
    p_replace(g_EAGLContext, SELR("release"), (IMP)hook_ctx_release, "v8@0:4");
    Class skv = p_getClass("SKView");
    if (skv) {   /* SKView inherits -retain/-release from NSObject (UIView does not override them) */
        g_skv_retain_o = getImp(skv, SELR("retain")); g_skv_release_o = getImp(skv, SELR("release"));
        p_replace(skv, SELR("retain"), (IMP)hook_skv_retain, "@8@0:4");
        p_replace(skv, SELR("release"), (IMP)hook_skv_release, "v8@0:4");
        g_skv_autorel_o = getImp(skv, SELR("autorelease"));
        p_replace(skv, SELR("autorelease"), (IMP)hook_skv_autorel, "@8@0:4");
        Class vas = p_getClass("UIViewAnimationState");
        g_addanim_o = p_replace(p_getClass("CALayer"), SELR("addAnimation:forKey:"), (IMP)hook_addanim, "v16@0:4@8@12");
        g_ldealloc_o = p_replace(p_getClass("CALayer"), SELR("dealloc"), (IMP)hook_ldealloc, "v8@0:4");
        if (vas) { g_vas_start_o = p_replace(vas, SELR("animationDidStart:"), (IMP)hook_vas_start, "v12@0:4@8");
                   g_vas_stop_o = p_replace(vas, SELR("animationDidStop:finished:"), (IMP)hook_vas_stop, "v16@0:4@8c12"); }
        Class fv = p_getClass("NTKFaceView"), fvc = p_getClass("NTKFaceViewController");
        if (fv) { g_fv_autorel_o = getImp(fv, SELR("autorelease")); p_replace(fv, SELR("autorelease"), (IMP)hook_fv_autorel, "@8@0:4"); }
        if (fv) { g_fv_ret_o = getImp(fv, SELR("retain")); p_replace(fv, SELR("retain"), (IMP)hook_fv_ret, "@8@0:4"); }
        if (fv) { g_fv_rel_o = getImp(fv, SELR("release")); p_replace(fv, SELR("release"), (IMP)hook_fv_rel, "v8@0:4"); }
        if (fvc) { g_fvc_rel_o = getImp(fvc, SELR("release")); p_replace(fvc, SELR("release"), (IMP)hook_fvc_rel, "v8@0:4"); }
        if (fvc) { g_fvc_autorel_o = getImp(fvc, SELR("autorelease")); p_replace(fvc, SELR("autorelease"), (IMP)hook_fvc_autorel, "@8@0:4"); }
    }
    g_rr_on = 1;
    lg(skv ? "ctxrr installed (-[EAGLContext retain/release] and -[SKView retain/release] call sites)" : "ctxrr installed (EAGLContext only; SKView not loaded)");
}

/* commitdrain (F-017 exp. 8): the holder of the 8 contexts is UIApplication
 * _observerBlocks. -[UIViewController _doCommonSetup] registers every new view controller
 * there with -_addAfterCACommitBlockForViewController:, and only UIKit's run-loop
 * CA-commit observer drains it (13V604 UIKit 0x24ded368, called from the observer at
 * 0x24df8f70 after -_endFenceTask:). It runs _postCommitActions first (blocks;
 * [CATransaction synchronize] when _postCommitActionsNeedToSynchronize), then copies
 * _observerBlocks, empties it and sends each -_executeAfterAppearanceBlock. The snapshot
 * batch is synchronous on the main thread, so that observer never fires until the batch
 * ends. Here the same drain, in the same order, runs once per snapshotted face, after
 * the CA commit, as the observer would after that face's run-loop turn. */
static int g_commit_drain;
static void commit_drain(void) {
    lg("commitdrain enter");
    id app = MSG(id, id, SEL)((id)p_getClass("UIApplication"), SELR("sharedApplication"));
    if (!app) return;
    Class ac = p_getClass("UIApplication");
    void *iv_pc = p_cls_ivar(ac, "_postCommitActions"), *iv_ob = p_cls_ivar(ac, "_observerBlocks");
    int nb = 0, nv = 0;
    id pc = (iv_pc && g_commit_drain == 1) ? p_obj_ivar(app, iv_pc) : NULL;   /* drainvc (2): leave _postCommitActions to the run loop */
    if (pc && MSG(unsigned, id, SEL)(pc, SELR("count"))) {
        id cp = MSG(id, id, SEL)(pc, SELR("copy"));
        MSG(void, id, SEL)(pc, SELR("removeAllObjects"));
        unsigned n = MSG(unsigned, id, SEL)(cp, SELR("count"));
        for (unsigned i = 0; i < n; i++) { struct blk *b = (struct blk *)MSG(id, id, SEL, unsigned)(cp, SELR("objectAtIndex:"), i); g_ln = 0; lb_s("[NGLR] commitdrain block invoke "); lb_x((unsigned long)b->invoke); rr_sym((void *)b->invoke); lb_flush(); b->invoke(b); nb++; lg("commitdrain   block done"); }
        MSG(void, id, SEL)(cp, SELR("release"));
    }
    id ob = iv_ob ? p_obj_ivar(app, iv_ob) : NULL;
    if (ob && MSG(unsigned, id, SEL)(ob, SELR("count"))) {
        id cp = MSG(id, id, SEL)(ob, SELR("copy"));
        MSG(void, id, SEL)(ob, SELR("removeAllObjects"));
        unsigned n = MSG(unsigned, id, SEL)(cp, SELR("count"));
        for (unsigned i = 0; i < n; i++) { id vc = MSG(id, id, SEL, unsigned)(cp, SELR("objectAtIndex:"), i); lgs("commitdrain vc ", p_className ? p_className(MSG(Class, id, SEL)(vc, SELR("class"))) : "?"); MSG(void, id, SEL)(vc, SELR("_executeAfterAppearanceBlock")); nv++; lg("commitdrain   vc done"); }
        MSG(void, id, SEL)(cp, SELR("release"));
    }
    static int k; if (++k <= 30) { g_ln = 0; lb_s("[NGLR] commitdrain blocks "); lb_d(nb); lb_s(" view controllers "); lb_d(nv); lb_flush(); }
}
static void ctx_census(int n) {
    g_ln = 0; lb_s("[NGLR] census snapshot#"); lb_d(n); lb_s(" live "); lb_d(g_live_ctx); lb_flush();
    for (int i = 0; i < MAXCTX; i++) if (g_ctx[i].obj) {
        g_ln = 0; lb_s("[NGLR] census ctx#"); lb_d(g_ctx[i].seq); lb_s(" "); lb_x((unsigned long)g_ctx[i].obj);
        lb_s(" rc "); lb_d((long)MSG(unsigned, id, SEL)(g_ctx[i].obj, SELR("retainCount"))); lb_flush();
        for (int k = 0; k < 14 && g_ctx[i].who[k]; k++) { g_ln = 0; lb_s("[NGLR] ctxrr    "); lb_x((unsigned long)g_ctx[i].who[k]); lb_flush(); }
    }
}
static id hook_cleanFace(id self, SEL cmd, id face) {
    if (!snapgen_allow(face)) return NULL;
    int live0 = g_live_ctx; unsigned long h0 = ngl_heap_bytes(NULL);
    /* snappool (P4): -_cleanFace: is void ("v12@0:4@8"), so nothing it returns can be
     * owned by the pool. One pool per face lets what the snapshot autoreleased die after
     * that face instead of after the whole synchronous batch. */
    void *pool = (g_snap_pool && p_arpush) ? p_arpush() : NULL;
    g_in_clean++;
    ((void (*)(id, SEL, id))g_cleanFace_orig)(self, cmd, face);
    g_in_clean--;
    if (pool && (g_snap_flush || g_commit_drain)) MSG(void, id, SEL)((id)p_getClass("CATransaction"), SELR("flush"));   /* commit inside the pool */
    if (g_commit_drain) commit_drain();
    if (pool) p_arpop(pool);
    id r = NULL;
    int live1 = g_live_ctx; unsigned long h1 = ngl_heap_bytes(NULL);
    if (g_snap_flush && !pool) MSG(void, id, SEL)((id)p_getClass("CATransaction"), SELR("flush"));
    static int n;
    if (++n <= 40) {
        g_ln = 0; lb_s("[NGLR] snapflush #"); lb_d(n); lb_s(" main "); lb_d(p_pthread_main_np ? p_pthread_main_np() : -1);
        lb_s(" live before/after-clean/after-flush "); lb_d(live0); lb_s("/"); lb_d(live1); lb_s("/"); lb_d(g_live_ctx);
        lb_s(" heapKB "); lb_d((long)(h0 >> 10)); lb_s("/"); lb_d((long)(h1 >> 10)); lb_s("/"); lb_d((long)(ngl_heap_bytes(NULL) >> 10));
        lb_flush();
        char pb[200]; ngl_perf_line(pb, sizeof pb); lgs("perf ", pb);
#ifdef NB05_PROF
        nb05_dump("snapflush");
#endif
        if (g_rr_on) vas_line("snapflush");
        if (g_rr_on && n == 13) rr_dump("snapshot#13");
        if (g_rr_on && (n == 11 || n == 26)) ctx_census(n);
        if (g_rr_on && n == 26) wl_census();
    }
    return r;
}
/* snappool, second site (F-017 exp. 7): the batch also snapshots through
 * -_cleanSelectedFace -> -_takeSnapshotOfFace:snapshotUIOnly:forceLockedUI:, outside
 * -_cleanFace:. -[UIViewController _doCommonSetup] autoreleases the new
 * NTKFaceViewController there, so the VC, its face view, SKView and EAGLContext lived
 * until the outermost pool popped after the whole batch (ctxrr rr6). The method returns
 * the snapshot image: keep it alive across the pop and hand it back autoreleased in the
 * caller's pool, as the original return would have been. */
static IMP g_takeSnap_orig;
static id hook_takeSnap(id self, SEL cmd, id face, signed char uiOnly, signed char locked) {
    void *pool = p_arpush();
    id img = ((id (*)(id, SEL, id, signed char, signed char))g_takeSnap_orig)(self, cmd, face, uiOnly, locked);
    if (img) MSG(id, id, SEL)(img, SELR("retain"));
    p_arpop(pool);
    static int n;
    if (++n <= 40) { g_ln = 0; lb_s("[NGLR] snappool takeSnapshot #"); lb_d(n); lb_s(" live ctx after pop "); lb_d(g_live_ctx);
        lb_s(" heapKB "); lb_d((long)(ngl_heap_bytes(NULL) >> 10)); lb_flush(); }
    return img ? MSG(id, id, SEL)(img, SELR("autorelease")) : NULL;
}
static void install_snapflush(void) {
    Class c = p_getClass("NTKFaceSnapshotController");
    if (!c) { lg("snapflush: NTKFaceSnapshotController not loaded yet; NOT installed"); return; }
    g_cleanFace_orig = p_replace(c, SELR("_cleanFace:"), (IMP)hook_cleanFace, "v12@0:4@8");
    lg(g_cleanFace_orig ? "snapflush installed (-[NTKFaceSnapshotController _cleanFace:] + CATransaction flush)" : "snapflush: _cleanFace: not found; NOT active");
}

/* ---- memwarn: deliver the OS memory warning that this port never sends (F-017) ----
 * On a watch, memorystatus pressure makes UIKit call -[UIApplication
 * _receivedMemoryNotification], and UIKit/SpriteKit/Jet purge their caches.
 * No pressure notification is seen on this port. With "memwarn", each time
 * ngl's live heap grows by another 6 MB past 8 MB, the same UIKit entry point
 * is invoked on the main queue. The purge logic is Apple's own. */
static int g_memwarn_on;
static long g_memwarn_next = 8L << 20;
static void memwarn_main(void *arg) {
    (void)arg;
    id app = MSG(id, id, SEL)(p_getClass("UIApplication"), SELR("sharedApplication"));
    unsigned long before = ngl_heap_bytes(NULL);
    if (app) MSG(void, id, SEL)(app, SELR("_receivedMemoryNotification"));
    g_ln = 0; lb_s("[NGLR] memwarn delivered: ngl heapKB "); lb_d((long)(before >> 10)); lb_s(" -> ");
    lb_d((long)(ngl_heap_bytes(NULL) >> 10)); lb_s(" rssKB "); lb_d(rss_kb(NULL)); lb_flush();
}
static void memwarn_check(void) {
    if (!g_memwarn_on || !p_dispatch_async_f || !p_main_q) return;
    long h = (long)ngl_heap_bytes(NULL);
    if (h < g_memwarn_next) return;
    g_memwarn_next = h + (6L << 20);
    p_dispatch_async_f(p_main_q, NULL, memwarn_main);
}

/* nightlog (flag "nightlog", 512): Nightstand inputs, measurement only.
 * -[CSLDockProvider _updateDockStatusAndNotifyIfNecessary] docks when
 * _acIsOn && [[UIDevice currentDevice] orientation] == 3 (disassembly, 13V604). */
static IMP g_ud_setori_orig, g_ud_setori2_orig, g_dock_set_orig, g_cm_odc_orig;
static void nightlog(const char *what, long v) {
    static int n; if (++n > 120) return;
    g_ln = 0; lb_s("[NGLR] night: "); lb_s(what); lb_s(" "); lb_d(v); lb_flush();
}
static void hook_ud_setori(id self, SEL cmd, long o) { nightlog("UIDevice setOrientation:", o); ((void (*)(id, SEL, long))g_ud_setori_orig)(self, cmd, o); }
static void hook_ud_setori2(id self, SEL cmd, long o, signed char a) { nightlog("UIDevice setOrientation:animated:", o); ((void (*)(id, SEL, long, signed char))g_ud_setori2_orig)(self, cmd, o, a); }
static void hook_dock_set(id self, SEL cmd, signed char d) { nightlog("CSLDockProvider setDocked:", d); ((void (*)(id, SEL, signed char))g_dock_set_orig)(self, cmd, d); }
static void hook_cm_odc(id self, SEL cmd, id note) {
    id dev = MSG(id, id, SEL)((id)p_getClass("UIDevice"), SELR("currentDevice"));
    nightlog("CSLChargingManager orientationDidChange, UIDevice.orientation", dev ? MSG(long, id, SEL)(dev, SELR("orientation")) : -1);
    ((void (*)(id, SEL, id))g_cm_odc_orig)(self, cmd, note);
}
static void install_nightlog(void) {
    Class ud = p_getClass("UIDevice"), dp = p_getClass("CSLDockProvider"), cm = p_getClass("CSLChargingManager");
    if (ud) { g_ud_setori_orig = p_replace(ud, SELR("setOrientation:"), (IMP)hook_ud_setori, "v12@0:4i8");
              g_ud_setori2_orig = p_replace(ud, SELR("setOrientation:animated:"), (IMP)hook_ud_setori2, "v16@0:4i8c12"); }
    if (dp) g_dock_set_orig = p_replace(dp, SELR("setDocked:"), (IMP)hook_dock_set, "v12@0:4c8");
    if (cm) g_cm_odc_orig = p_replace(cm, SELR("_deviceOrientationDidChange:"), (IMP)hook_cm_odc, "v12@0:4@8");
    g_ln = 0; lb_s("[NGLR] nightlog installed: UIDevice "); lb_d(ud != NULL); lb_s(" setOri "); lb_d(g_ud_setori_orig != NULL);
    lb_s("/"); lb_d(g_ud_setori2_orig != NULL); lb_s(" dock "); lb_d(g_dock_set_orig != NULL); lb_s(" odc "); lb_d(g_cm_odc_orig != NULL); lb_flush();
}

/* chglog (flag "chglog", 16384): charging alert path, measurement only. One generic
 * pass-through hook (integer/object return, up to two integer/object args) logs each call with a
 * wall-clock stamp; methods from the 13V604 Carousel disassembly (CSLChargingManager,
 * CSLChargingAlertProvider). */
#define CG_N 24
static struct { SEL sel; IMP orig; const char *cls, *name; } g_cg[CG_N]; static int g_cg_n;
static id g_cg_prov; static void *cg_watch(void *arg);
static void *cg_hook(id self, SEL cmd, void *a, void *b) {
    int i = 0; for (; i < g_cg_n; i++) if (g_cg[i].sel == cmd && (MSG(signed char, id, SEL, Class)(self, SELR("isKindOfClass:"), p_getClass(g_cg[i].cls)))) break;
    if (i == g_cg_n) for (i = 0; i < g_cg_n && g_cg[i].sel != cmd; i++) ;
    if (!__builtin_strcmp(g_cg[i].name, "chargingAlertDidAppear:") && !g_cg_prov) { g_cg_prov = self;
        int (*pc)(void *, void *, void *(*)(void *), void *) = (int (*)(void *, void *, void *(*)(void *), void *))dlsym(RTLD_DEFAULT, "pthread_create");
        unsigned long th[2]; if (pc) pc(th, NULL, cg_watch, NULL); }
    static int n; if (++n <= 400) {
        struct { long s; int us; } tv = { 0, 0 }; static int (*gtod)(void *, void *); if (!gtod) gtod = (int (*)(void *, void *))dlsym(RTLD_DEFAULT, "gettimeofday");
        if (gtod) gtod(&tv, NULL);
        g_ln = 0; lb_s("[NGLR] chg t="); lb_d(tv.s % 100000); lb_s("."); lb_d(tv.us / 1000); lb_s(" "); lb_s(g_cg[i].cls); lb_s(" "); lb_s(g_cg[i].name);
        lb_s(" a="); lb_x((unsigned long)a); lb_s(" main="); lb_d(p_pthread_main_np ? p_pthread_main_np() : -1); lb_flush(); }
    void *r = ((void *(*)(id, SEL, void *, void *))g_cg[i].orig)(self, cmd, a, b);
    if (n <= 400 && !__builtin_strcmp(g_cg[i].name, "_timerFired:")) lg("chg   _timerFired: returned");
    return r;
}
static volatile int g_tp_cf, g_tp_da; static volatile long g_tp_mk = -99;
static void tp_cf_cb(void *t, void *info) { (void)t; (void)info; g_tp_cf++; }
static void tp_da_cb(void *c) { (void)c; g_tp_da++; }
static void timer_probes(void) {
    /* 1: raw Mach timer port on this (background) thread */
    unsigned (*mkc)(void) = (unsigned (*)(void))dlsym(RTLD_DEFAULT, "mk_timer_create");
    int (*mka)(unsigned, unsigned long long) = (int (*)(unsigned, unsigned long long))dlsym(RTLD_DEFAULT, "mk_timer_arm");
    unsigned long long (*mat)(void) = (unsigned long long (*)(void))dlsym(RTLD_DEFAULT, "mach_absolute_time");
    int (*tbi)(unsigned *) = (int (*)(unsigned *))dlsym(RTLD_DEFAULT, "mach_timebase_info");
    int (*mm)(void *, int, unsigned, unsigned, unsigned, unsigned, unsigned) = (int (*)(void *, int, unsigned, unsigned, unsigned, unsigned, unsigned))dlsym(RTLD_DEFAULT, "mach_msg");
    /* 2: CFRunLoopTimer on the main run loop, 3: dispatch_after onto the main queue */
    double (*now)(void) = (double (*)(void))dlsym(RTLD_DEFAULT, "CFAbsoluteTimeGetCurrent");
    void *(*tc)(void *, double, double, unsigned long, long, void (*)(void *, void *), void *) = (void *(*)(void *, double, double, unsigned long, long, void (*)(void *, void *), void *))dlsym(RTLD_DEFAULT, "CFRunLoopTimerCreate");
    void (*ta)(void *, void *, void *) = (void (*)(void *, void *, void *))dlsym(RTLD_DEFAULT, "CFRunLoopAddTimer");
    void *(*rlm)(void) = (void *(*)(void))dlsym(RTLD_DEFAULT, "CFRunLoopGetMain");
    void **common = (void **)dlsym(RTLD_DEFAULT, "kCFRunLoopCommonModes");
    void (*daf)(unsigned long long, void *, void *, void (*)(void *)) = (void (*)(unsigned long long, void *, void *, void (*)(void *)))dlsym(RTLD_DEFAULT, "dispatch_after_f");
    unsigned long long (*dtime)(unsigned long long, long long) = (unsigned long long (*)(unsigned long long, long long))dlsym(RTLD_DEFAULT, "dispatch_time");
    void *mq = dlsym(RTLD_DEFAULT, "_dispatch_main_q");
    if (tc && ta && rlm && now && common) { void *t = tc(NULL, now() + 1.0, 0, 0, 0, tp_cf_cb, NULL); ta(rlm(), t, *common); }
    if (daf && dtime && mq) daf(dtime(0, 1000000000LL), mq, NULL, tp_da_cb);
    if (mkc && mka && mat && tbi && mm) {
        unsigned tb[2] = { 1, 1 }; tbi(tb); unsigned port = mkc();
        unsigned long long dl = mat() + (unsigned long long)1000000000ULL * tb[1] / tb[0];
        int ar = mka(port, dl);
        unsigned buf[32] = { 0 }; buf[1] = sizeof buf; buf[3] = port;
        unsigned long long t0 = mat();
        int r = mm(buf, 0x2 | 0x100, 0, sizeof buf, port, 3000, 0);
        g_tp_mk = r == 0 ? (long)((mat() - t0) * tb[0] / tb[1] / 1000000) : -(long)r;
        g_ln = 0; lb_s("[NGLR] chg probe mk_timer port "); lb_d(port); lb_s(" arm "); lb_d(ar); lb_s(" recv "); lb_x((unsigned)r);
        lb_s(" waited_ms "); lb_d(r == 0 ? g_tp_mk : -1); lb_s(" (timebase "); lb_d(tb[0]); lb_s("/"); lb_d(tb[1]); lb_s(")"); lb_flush();
    } else lg("chg probe mk_timer: symbols missing");
}
static void *cg_watch(void *arg) {
    (void)arg; unsigned (*sl)(unsigned) = (unsigned (*)(unsigned))dlsym(RTLD_DEFAULT, "sleep");
    void *(*rlm)(void) = (void *(*)(void))dlsym(RTLD_DEFAULT, "CFRunLoopGetMain");
    id (*cmode)(void *) = (id (*)(void *))dlsym(RTLD_DEFAULT, "CFRunLoopCopyCurrentMode");
    void *(*gi)(Class, const char *) = (void *(*)(Class, const char *))dlsym(RTLD_DEFAULT, "class_getInstanceVariable");
    id (*gv)(id, void *) = (id (*)(id, void *))dlsym(RTLD_DEFAULT, "object_getIvar");
    unsigned (*ivoff)(void *) = (unsigned (*)(void *))dlsym(RTLD_DEFAULT, "ivar_getOffset");
    for (int k = 0; k < 8; k++) {
        sl(k == 0 ? 5 : 15);
        id prov = g_cg_prov; Class pc = p_getClass("CSLChargingAlertProvider");
        void *tv = NULL; {
            unsigned cnt = 0; void **(*civ)(Class, unsigned *) = (void **(*)(Class, unsigned *))dlsym(RTLD_DEFAULT, "class_copyIvarList");
            const char *(*ive)(void *) = (const char *(*)(void *))dlsym(RTLD_DEFAULT, "ivar_getTypeEncoding");
            void **l = civ ? civ(pc, &cnt) : NULL;
            for (unsigned j = 0; l && j < cnt && !tv; j++) { const char *e = ive(l[j]); for (const char *q = e; q && *q; q++) if (q[0]=='T'&&q[1]=='i'&&q[2]=='m'&&q[3]=='e'&&q[4]=='r') { tv = l[j]; break; } } }
        (void)gi; id tm = (tv && prov) ? gv(prov, tv) : NULL;
        g_ln = 0; lb_s("[NGLR] chg watch +"); lb_d(k == 0 ? 5 : 5 + 15 * k); lb_s("s timer "); lb_x((unsigned long)tm);
        if (tm) { lb_s(" valid "); lb_d(MSG(signed char, id, SEL)(tm, SELR("isValid")));
            id fd = MSG(id, id, SEL)(tm, SELR("fireDate")); double dt = fd ? MSG(double, id, SEL)(fd, SELR("timeIntervalSinceNow")) : 0;
            lb_s(" fireIn_ms "); lb_d((long)(dt * 1000)); }
        id m = (cmode && rlm) ? cmode(rlm()) : NULL; lb_s(" mainMode "); lb_s(m ? MSG(const char *, id, SEL)(m, SELR("UTF8String")) : "(none)");
        lb_s(" probes cf "); lb_d(g_tp_cf); lb_s(" dispatch_after "); lb_d(g_tp_da);
        lb_flush();
        if (k == 0) timer_probes();
        if (k == 0 && prov && ivoff) { /* name the ivars once so the timer ivar name is confirmed */
            unsigned cnt = 0; void **(*civ)(Class, unsigned *) = (void **(*)(Class, unsigned *))dlsym(RTLD_DEFAULT, "class_copyIvarList");
            const char *(*ivn)(void *) = (const char *(*)(void *))dlsym(RTLD_DEFAULT, "ivar_getName");
            void **l = civ ? civ(pc, &cnt) : NULL; g_ln = 0; lb_s("[NGLR] chg ivars");
            for (unsigned j = 0; l && j < cnt; j++) { lb_s(" "); lb_s(ivn(l[j])); lb_s("@"); lb_d(ivoff(l[j])); } lb_flush(); }
    }
    return 0;
}

/* ---- skprobe: which SpriteKit texture loads fail (Utility/Simple/Chronograph red-X dials) ---- */
static void skp_dump(const char *tag, id obj);
static id (*orig_skt_named)(id, SEL, id);
static id (*orig_skt_image)(id, SEL, id);
static unsigned g_skp_n;
static void skp_log(const char *what, id name, id r) {
    if (++g_skp_n > 120) return;
    id d = name ? MSG(id, id, SEL)(name, SELR("description")) : NULL;
    const char *c = d ? MSG(const char *, id, SEL)(d, SELR("UTF8String")) : "(nil)";
    g_ln = 0; lb_s("[NGLR] skprobe "); lb_s(what); lb_s(" "); lb_s(c); lb_s(r ? " -> tex" : " -> nil");
    if (r && MSG(signed char, id, SEL, SEL)(r, SELR("respondsToSelector:"), SELR("textureRect"))) {
        typedef struct { float w, h; } cg_size;
        cg_size z = MSG(cg_size, id, SEL)(r, SELR("size"));
        lb_s(" size x10 "); lb_d((long)(z.w * 10)); lb_s("x"); lb_d((long)(z.h * 10));
    }
    lb_flush();
}
static id hook_skt_named(id cls, SEL cmd, id name) {
    id r = orig_skt_named(cls, cmd, name);
    skp_log("textureWithImageNamed:", name, r);
    return r;
}
static id hook_skt_image(id cls, SEL cmd, id img) {
    id r = orig_skt_image(cls, cmd, img);
    if (!img) skp_log("textureWithImage:", NULL, r);
    else if (g_skp_n < 120) {
        float sc = ((float (*)(id, SEL))p_msg)(img, SELR("scale"));
        void *cg = MSG(void *, id, SEL)(img, SELR("CGImage"));
        g_ln = 0; lb_s("[NGLR] skprobe textureWithImage: scale*100 "); lb_d((long)(sc * 100)); lb_s(cg ? " cg ok" : " cg NULL"); lb_flush(); g_skp_n++;
    }
    return r;
}
/* generic pass-through for id (id, SEL, id) name lookups; one slot per hooked method */
#define SKP_SLOTS 8
static IMP g_skp_orig[SKP_SLOTS]; static SEL g_skp_sel[SKP_SLOTS]; static const char *g_skp_nm[SKP_SLOTS];
static id skp_gen(id self, SEL cmd, id name) {
    for (int i = 0; i < SKP_SLOTS; i++) if (g_skp_sel[i] == cmd && g_skp_orig[i]) {
        id r = ((id (*)(id, SEL, id))g_skp_orig[i])(self, cmd, name);
        if (i == 6 && name) {   /* atlasWithDictionary: log the dictionary's keys and the atlas' own names */
            id ks = MSG(id, id, SEL)(name, SELR("allKeys"));
            skp_log("atlasWithDictionary: keys", ks, r);
            if (r) skp_log("  atlas textureNames", MSG(id, id, SEL)(r, SELR("textureNames")), r);
            return r;
        }
        skp_log(g_skp_nm[i], name, r);
        static int atl_shown;
        if (i == 3 && atl_shown < 3 && name && MSG(int, id, SEL, id)(name, SELR("hasPrefix:"), nsstr("latn_"))) {
            atl_shown++;
            skp_log("  on atlas", MSG(id, id, SEL)(self, SELR("description")), r);
            skp_log("  atlas textureNames", MSG(id, id, SEL)(self, SELR("textureNames")), r);
            if (atl_shown == 1) {   /* F-022 check: NTK lists its bundle by URL; URL and path listings must agree */
                id ntk = MSG(id, id, SEL, id)(p_getClass("NSBundle"), SELR("bundleWithPath:"), nsstr("/System/Library/PrivateFrameworks/NanoTimeKit.framework"));
                id fm = MSG(id, id, SEL)(p_getClass("NSFileManager"), SELR("defaultManager"));
                id err = NULL;
                id arr = MSG(id, id, SEL, id, id, unsigned long, id *)(fm, SELR("contentsOfDirectoryAtURL:includingPropertiesForKeys:options:error:"),
                    MSG(id, id, SEL)(ntk, SELR("resourceURL")), MSG(id, id, SEL)(p_getClass("NSArray"), SELR("array")), 4, &err);
                lgd("skprobe NTK dir count by URL ", arr ? (long)MSG(unsigned long, id, SEL)(arr, SELR("count")) : -1);
                id arr2 = MSG(id, id, SEL, id, id *)(fm, SELR("contentsOfDirectoryAtPath:error:"), MSG(id, id, SEL)(ntk, SELR("resourcePath")), &err);
                lgd("skprobe NTK dir count by path ", arr2 ? (long)MSG(unsigned long, id, SEL)(arr2, SELR("count")) : -1);
            }
            if (atl_shown == 1) {   /* dump NTK's exported atlas plist and the Labels directory */
                id dir = nsstr("/var/mobile/Library/Caches/com.apple.Carousel.NanoTimeKit/Labels");
                id fm = MSG(id, id, SEL)(p_getClass("NSFileManager"), SELR("defaultManager"));
                skp_log("  Labels dir", MSG(id, id, SEL, id, void *)(fm, SELR("contentsOfDirectoryAtPath:error:"), dir, NULL), r);
                id d = MSG(id, id, SEL, id)(p_getClass("NSDictionary"), SELR("dictionaryWithContentsOfFile:"),
                                            nsstr("/var/mobile/Library/Caches/com.apple.Carousel.NanoTimeKit/Labels/latn_utility_atlas.plist"));
                id desc = d ? MSG(id, id, SEL)(d, SELR("description")) : NULL;
                const char *c = desc ? MSG(const char *, id, SEL)(desc, SELR("UTF8String")) : "(no plist)";
                for (int k = 0; c[k] && k < 6000; k += 400) {
                    char buf[401]; int n = 0; while (n < 400 && c[k + n]) { buf[n] = c[k + n] == '\n' ? ' ' : c[k + n]; n++; } buf[n] = 0;
                    g_ln = 0; lb_s("[NGLR] skprobe plist| "); lb_s(buf); lb_flush();
                    if (n < 400) break;
                }
            }
        }
        return r;
    }
    return NULL;
}
static void skp_add(int i, const char *cls, int meta, const char *sel) {
    Class c = p_getClass(cls);
    if (c && meta) c = p_objGetClass((id)c);
    if (!c) return;
    g_skp_sel[i] = SELR(sel); g_skp_nm[i] = sel;
    g_skp_orig[i] = p_replace(c, g_skp_sel[i], (IMP)skp_gen, "@12@0:4@8");
    if (!g_skp_orig[i]) lg("skprobe: a generic slot found no method");
}
static void skp_dump(const char *tag, id obj) {   /* description in 400-char chunks, first 1600 chars */
    id desc = obj ? MSG(id, id, SEL)(obj, SELR("description")) : NULL;
    const char *c = desc ? MSG(const char *, id, SEL)(desc, SELR("UTF8String")) : "(nil)";
    for (int k = 0; c[k] && k < 1600; k += 400) {
        char buf[401]; int n = 0; while (n < 400 && c[k + n]) { buf[n] = (c[k + n] == '\n') ? ' ' : c[k + n]; n++; } buf[n] = 0;
        g_ln = 0; lb_s("[NGLR] skprobe "); lb_s(tag); lb_s("| "); lb_s(buf); lb_flush();
        if (n < 400) break;
    }
}
/* -[NTKLabelCache exportTextureAtlas:] hands SpriteKit one dictionary per numeral atlas (F-022) */
static void (*orig_skx_export)(id, SEL, id, id, signed char);
static unsigned g_skx_n;
static void hook_skx_export(id cls, SEL cmd, id dict, id path, signed char pot) {
    if (++g_skx_n <= 6) {
        lgd("skprobe atlas export images ", dict ? (long)MSG(unsigned long, id, SEL)(dict, SELR("count")) : -1);
        skp_dump("atlas export path", path);
    }
    orig_skx_export(cls, cmd, dict, path, pot);
}
static id (*orig_puic_named)(id, SEL, id, id, signed char);
static unsigned g_puic_n;
static id hook_puic_named(id cls, SEL cmd, id name, id bundle, signed char cache) {
    id r = orig_puic_named(cls, cmd, name, bundle, cache);
    if (name && g_puic_n < 40 && MSG(int, id, SEL, id)(name, SELR("hasPrefix:"), nsstr("latn_"))) { g_puic_n++; skp_log("PUICResources imageNamed:", name, r); }
    return r;
}
/* scrlog (flag 65536): which screen-off timeouts Carousel sets on its user-idle monitor, and
 * whether it sees AutoScreenOffSeconds (domain com.apple.system.prefs) ("Wake for 15 / 70 Seconds"). */
static void (*orig_idle_set)(id, SEL, double, id, id);
static void hook_idle_set(id self, SEL cmd, double secs, id reason, id action) {
    static int n;
    if (++n <= 40) {
        g_ln = 0; lb_s("[NGLR] scrlog setIdleSeconds "); lb_d((long)(secs * 1000)); lb_s(" ms reason ");
        lb_s(reason ? MSG(const char *, id, SEL)(MSG(id, id, SEL)(reason, SELR("description")), SELR("UTF8String")) : "nil");
        lb_s(" action ");
        lb_s(action ? MSG(const char *, id, SEL)(MSG(id, id, SEL)(action, SELR("description")), SELR("UTF8String")) : "nil");
        { long (*slide)(unsigned) = (long (*)(unsigned))dlsym(RTLD_DEFAULT, "_dyld_get_image_vmaddr_slide");
          lb_s(" caller 0x"); lb_x((unsigned)((unsigned long)__builtin_return_address(0) - (slide ? slide(0) : 0))); }
        lb_flush();
        if (n == 1) {
            id (*cpv)(id, id) = (id (*)(id, id))dlsym(RTLD_DEFAULT, "CFPreferencesCopyAppValue");
            id v = cpv ? cpv(nsstr("AutoScreenOffSeconds"), nsstr("com.apple.system.prefs")) : NULL;
            lgs("scrlog AutoScreenOffSeconds pref = ", v ? MSG(const char *, id, SEL)(MSG(id, id, SEL)(v, SELR("description")), SELR("UTF8String")) : "(none)");
        }
    }
    orig_idle_set(self, cmd, secs, reason, action);
}
static void (*orig_loadprefs)(id, SEL);
static void hook_loadprefs(id self, SEL cmd) {
    orig_loadprefs(self, cmd);
    double d = *(double *)((char *)self + 80);   /* -[IOSSHLBacklight _loadPreferences] stores AutoScreenOffSeconds here */
    g_ln = 0; lb_s("[NGLR] scrlog _loadPreferences -> interactionScreenOffDelay ivar "); lb_d((long)(d * 1000)); lb_s(" ms"); lb_flush();
}
static void install_scrlog(void) {
    { Class b = p_getClass("IOSSHLBacklight");
      if (b) orig_loadprefs = (__typeof__(orig_loadprefs))p_replace(b, SELR("_loadPreferences"), (IMP)hook_loadprefs, "v8@0:4"); }
    Class c = p_getClass("IOSSHLUserIdleMonitor");
    if (c) orig_idle_set = (__typeof__(orig_idle_set))p_replace(c, SELR("setIdleSeconds:forReason:ofAction:"), (IMP)hook_idle_set, "v24@0:4d8@16@20");
    lg(orig_idle_set ? "scrlog installed (-[IOSSHLUserIdleMonitor setIdleSeconds:forReason:ofAction:])" : "scrlog: IOSSHLUserIdleMonitor method missing");
}
/* geolog (flag 131072): the geometry a watch face is laid out in -- face view bounds/frame, its
 * superview, the window and UIScreen -- with NanoTimeKit's own device answers. */
static void (*orig_fv_layout)(id, SEL);
static void lb_rect(const char *tag, cg_rect r) {
    lb_s(tag); lb_d((long)(r.x * 10)); lb_s(","); lb_d((long)(r.y * 10)); lb_s(" ");
    lb_d((long)(r.w * 10)); lb_s("x"); lb_d((long)(r.h * 10)); lb_s("(x10) ");
}
/* sk2x (flag 1048576): Apple Watch art is 2x only.  NanoTimeKit sizes each clock-hand sprite as
 * texture.size / UIScreen.mainScreen.scale (+[NTKClockHand createHandFromTextureName:textureAtlas:
 * withBlock:] and -createShadowSprite:, 13V604 disassembly), i.e. it converts the asset's pixels
 * with the screen scale.  This screen is scale 1, so every hand came out twice its design size and
 * ran off the dial.  While those two methods run on a thread, -[UIScreen scale] answers 2 for that
 * thread only -- the asset scale the code assumes; everything else still sees 1. */
/* ---- zss (flag 4194304): who frees the FBSSceneSettings that FrontBoard's watchdog later uses (F-025).
 * Logs every FBSSceneSettings dealloc with the caller's r7 frame chain, and the settings pointer the
 * watchdog policy receives.  Read-only diagnostics: both hooks call the original unchanged. */
static void (*orig_ss_dealloc)(id, SEL);
static const char *(*zss_cn)(const void *);
static double (*orig_wd_interval)(id, SEL, id, int, id, id);
static void zss_bt(void) {
    unsigned long *fp = (unsigned long *)__builtin_frame_address(0);
    for (int d = 0; d < 16 && fp; d++) {
        unsigned long nx = fp[0], ra = fp[1];
        lb_s(" "); lb_x(ra);
        if (nx <= (unsigned long)fp || nx - (unsigned long)fp > 0x100000 || (nx & 3)) break;
        fp = (unsigned long *)nx;
    }
}
static void hook_ss_dealloc(id self, SEL _cmd) {
    g_ln = 0; lb_s("[ZSS] dealloc "); lb_x((unsigned long)self);
    lb_s(" "); lb_s(zss_cn ? zss_cn(MSG(const void *, id, SEL)(self, SELR("class"))) : "?"); lb_s(" bt"); zss_bt(); lb_flush();
    orig_ss_dealloc(self, _cmd);
}
static double hook_wd_interval(id self, SEL _cmd, id proc, int ev, id settings, id tctx) {
    g_ln = 0; lb_s("[ZSS] watchdog ev="); lb_d(ev); lb_s(" settings="); lb_x((unsigned long)settings); lb_s(" tctx="); lb_x((unsigned long)tctx); lb_flush();
    return orig_wd_interval(self, _cmd, proc, ev, settings, tctx);
}
static void (*orig_ws_set)(id, SEL, id);
static void (*orig_ws_dealloc)(id, SEL);
static id (*orig_ws_cwd)(id, SEL, int, id);
static void hook_ws_set(id self, SEL _cmd, id v) {
    orig_ws_set(self, _cmd, v);
    id now = MSG(id, id, SEL)(self, SELR("_workspaceQueue_sceneSettings"));
    g_ln = 0; lb_s("[ZSS] set scene="); lb_x((unsigned long)self); lb_s(" arg="); lb_x((unsigned long)v); lb_s(" ivar="); lb_x((unsigned long)now);
    lb_s(" "); lb_s(now && zss_cn ? zss_cn(MSG(const void *, id, SEL)(now, SELR("class"))) : "-"); lb_s(" bt"); zss_bt(); lb_flush();
}
static void hook_ws_dealloc(id self, SEL _cmd) {
    g_ln = 0; lb_s("[ZSS] scene dealloc "); lb_x((unsigned long)self); lb_s(" bt"); zss_bt(); lb_flush();
    orig_ws_dealloc(self, _cmd);
}
static id hook_ws_cwd(id self, SEL _cmd, int action, id tctx) {
    id now = MSG(id, id, SEL)(self, SELR("_workspaceQueue_sceneSettings"));
    g_ln = 0; lb_s("[ZSS] createWatchdog scene="); lb_x((unsigned long)self); lb_s(" action="); lb_d(action); lb_s(" ivar="); lb_x((unsigned long)now); lb_s(" bt"); zss_bt(); lb_flush();
    return orig_ws_cwd(self, _cmd, action, tctx);
}
static void install_zss(void) {
    zss_cn = (const char *(*)(const void *))dlsym(RTLD_DEFAULT, "class_getName");
    Class ss = p_getClass("FBSSceneSettings"), wp = p_getClass("FBApplicationProcessWatchdogPolicy");
    if (ss) orig_ss_dealloc = (__typeof__(orig_ss_dealloc))p_replace(ss, SELR("dealloc"), (IMP)hook_ss_dealloc, "v8@0:4");
    if (wp) orig_wd_interval = (__typeof__(orig_wd_interval))p_replace(wp, SELR("watchdogIntervalForProcess:eventContext:"), (IMP)hook_wd_interval, "d24@0:4@8{?=i@@}12");
    { Class ws = p_getClass("FBWorkspaceScene"), us = p_getClass("FBUIApplicationWorkspaceScene");
      if (ws) orig_ws_set = (__typeof__(orig_ws_set))p_replace(ws, SELR("_workspaceQueue_setSceneSettings:"), (IMP)hook_ws_set, "v12@0:4@8");
      if (ws) orig_ws_dealloc = (__typeof__(orig_ws_dealloc))p_replace(ws, SELR("dealloc"), (IMP)hook_ws_dealloc, "v8@0:4");
      if (us) orig_ws_cwd = (__typeof__(orig_ws_cwd))p_replace(us, SELR("_workspaceQueue_createWatchdogForSceneAction:transitionContext:"), (IMP)hook_ws_cwd, "@16@0:4i8@12");
      lg(orig_ws_set && orig_ws_dealloc && orig_ws_cwd ? "zss: scene hooks installed" : "zss: a scene method missing"); }
    lg(orig_ss_dealloc && orig_wd_interval ? "zss installed (FBSSceneSettings dealloc + watchdog settings log)" : "zss: a class or method missing; NOT complete");
}
static int g_face45; /* defined with face45 below */
static void *g_sk2x_thread; static int g_sk2x_depth;
static float (*orig_scr_scale)(id, SEL);
static int g_sk2x_suspend; /* atlas loading inside the hand methods must keep seeing the real scale */
static int g_sk2x_label; /* inside -[NTKLabelCache labelForText:...]: 1 = no atlas texture yet, 2 = atlas texture */
static float hook_scr_scale(id self, SEL cmd) {
    void *(*ps)(void) = (void *(*)(void))dlsym(RTLD_DEFAULT, "pthread_self");
    if (g_sk2x_depth > 0 && ps && ps() == g_sk2x_thread && g_sk2x_label != 1 && !g_sk2x_suspend) return 2.0f;
    return orig_scr_scale(self, cmd);
}
static void sk2x_enter(void) { void *(*ps)(void) = (void *(*)(void))dlsym(RTLD_DEFAULT, "pthread_self"); if (g_sk2x_depth++ == 0) g_sk2x_thread = ps ? ps() : 0; }
static void sk2x_leave(void) { if (--g_sk2x_depth == 0) g_sk2x_thread = 0; }
static id (*orig_hand_create)(id, SEL, id, id, id);
static id hook_hand_create(id cls, SEL cmd, id name, id atlas, id blk) {
    sk2x_enter(); id r = orig_hand_create(cls, cmd, name, atlas, blk); sk2x_leave(); return r;
}
static id (*orig_hand_shadow)(id, SEL, id);
static id hook_hand_shadow(id self, SEL cmd, id name) {
    sk2x_enter(); id r = orig_hand_shadow(self, cmd, name); sk2x_leave(); return r;
}
/* Dial numerals: -[NTKLabelCache labelForText:font:fontSize:padWithZeroes:filter:] takes the 2x
 * atlas texture from -textureFor:font:fontSize:padWithZeroes: and sizes the sprite texture.size /
 * screen scale.  When the atlas has no entry it renders the label with -[SKView textureFromNode:]
 * at the real scale 1 instead, and then 1 is right; so scale 2 is answered only once the atlas
 * returned a texture. */
static id (*orig_lbl_text)(id, SEL, id, id, float, signed char, id);
static id hook_lbl_text(id self, SEL cmd, id text, id font, float sz, signed char pad, id filter) {
    int saved = g_sk2x_label; g_sk2x_label = 1;
    sk2x_enter(); id r = orig_lbl_text(self, cmd, text, font, sz, pad, filter); sk2x_leave();
    static int n;
    if (n++ < 12 && (g_face45 & 2)) {
        typedef struct { float w, h; } cg_size4;
        cg_size4 z = r && MSG(signed char, id, SEL, SEL)(r, SELR("respondsToSelector:"), SELR("size")) ? MSG(cg_size4, id, SEL)(r, SELR("size")) : (cg_size4){ -1, -1 };
        g_ln = 0; lb_s("[NGLR] sk2x label "); lb_s(text ? MSG(const char *, id, SEL)(text, SELR("UTF8String")) : "?");
        lb_s(g_sk2x_label == 2 ? " atlas" : " rendered"); lb_s(" size x10 "); lb_d((long)(z.w * 10)); lb_s("x"); lb_d((long)(z.h * 10)); lb_flush();
    }
    g_sk2x_label = saved; return r;
}
static id (*orig_lbl_tex)(id, SEL, id, id, float, signed char);
static id hook_lbl_tex(id self, SEL cmd, id text, id font, float sz, signed char pad) {
    id r = orig_lbl_tex(self, cmd, text, font, sz, pad);
    if (r && g_sk2x_label == 1) g_sk2x_label = 2;
    return r;
}
/* +[NTKClockHand textureWithName:] and +createTexturesAtlas load the SKTextureAtlas; answering 2
 * there made SpriteKit look up the wrong scale variant and the Chronograph dial came up with red X
 * placeholders (tour3).  The size division happens after these return, so they run at scale 1. */
static id (*orig_hand_twn)(id, SEL, id);
static id hook_hand_twn(id cls, SEL cmd, id name) { g_sk2x_suspend++; id r = orig_hand_twn(cls, cmd, name); g_sk2x_suspend--; return r; }
static id (*orig_hand_cta)(id, SEL);
static id hook_hand_cta(id cls, SEL cmd) { g_sk2x_suspend++; id r = orig_hand_cta(cls, cmd); g_sk2x_suspend--; return r; }
/* Dial label layout.  -[NTKHourLabelCollectionNode createSubNodes] and +[NTKLabelCollectionNode
 * overrideLabelPositions:with:center:] keep their positions as 2x pixel constants and divide by
 * the screen scale; the override also centres the 156 pt scene in UIScreen.bounds (195 pt tall on
 * a 42 mm watch).  Both run with the watch's numbers: scale 2 and, for the override, bounds
 * 156 x 195 -- so "45" on Utility no longer starts left of the screen. */
static int g_sk2x_bounds;
typedef struct { float x, y, w, h; } cg_rect4;
static cg_rect4 (*orig_scr_bounds)(id, SEL);
static cg_rect4 hook_scr_bounds(id self, SEL cmd) {
    void *(*ps)(void) = (void *(*)(void))dlsym(RTLD_DEFAULT, "pthread_self");
    if (g_sk2x_bounds && ps && ps() == g_sk2x_thread) { cg_rect4 r = { 0, 0, 156, 195 }; return r; }
    return orig_scr_bounds(self, cmd);
}
static void (*orig_hlc_sub)(id, SEL);
static void hook_hlc_sub(id self, SEL cmd) {
    sk2x_enter(); orig_hlc_sub(self, cmd); sk2x_leave();
    static int n; if (n++ < 6 && (g_face45 & 2)) lg("sk2x hour label createSubNodes");
}
typedef struct { float x, y; } cg_point4;
static void (*orig_lc_override)(id, SEL, id, void *, cg_point4);
static void hook_lc_override(id cls, SEL cmd, id nodes, void *table, cg_point4 c) {
    sk2x_enter(); g_sk2x_bounds++; orig_lc_override(cls, cmd, nodes, table, c); g_sk2x_bounds--; sk2x_leave();
    static int n;
    if (n++ < 6 && (g_face45 & 2)) {
        unsigned long cnt = nodes ? MSG(unsigned long, id, SEL)(nodes, SELR("count")) : 0;
        g_ln = 0; lb_s("[NGLR] sk2x override n="); lb_d((long)cnt); lb_s(" center "); lb_d((long)c.x); lb_s(","); lb_d((long)c.y);
        for (unsigned long i = 0; i < cnt && i < 14; i++) {
            id nd = MSG(id, id, SEL, unsigned long)(nodes, SELR("objectAtIndex:"), i);
            cg_point4 q = MSG(cg_point4, id, SEL)(nd, SELR("position"));
            lb_s(" "); lb_d((long)q.x); lb_s(","); lb_d((long)q.y);
        }
        lb_flush();
    }
}
static void install_sk2x(void) {
    Class h = p_getClass("NTKClockHand"), sc = p_getClass("UIScreen");
    if (!h || !sc) { lg("sk2x: NTKClockHand or UIScreen missing; NOT installed"); return; }
    orig_scr_scale = (__typeof__(orig_scr_scale))p_replace(sc, SELR("scale"), (IMP)hook_scr_scale, "f8@0:4");
    orig_hand_create = (__typeof__(orig_hand_create))p_replace(p_objGetClass((id)h), SELR("createHandFromTextureName:textureAtlas:withBlock:"), (IMP)hook_hand_create, "@20@0:4@8@12@16");
    orig_hand_shadow = (__typeof__(orig_hand_shadow))p_replace(h, SELR("createShadowSprite:"), (IMP)hook_hand_shadow, "@12@0:4@8");
    orig_hand_twn = (__typeof__(orig_hand_twn))p_replace(p_objGetClass((id)h), SELR("textureWithName:"), (IMP)hook_hand_twn, "@12@0:4@8");
    orig_hand_cta = (__typeof__(orig_hand_cta))p_replace(p_objGetClass((id)h), SELR("createTexturesAtlas"), (IMP)hook_hand_cta, "@8@0:4");
    if (!orig_hand_twn || !orig_hand_cta) lg("sk2x: NTKClockHand atlas method missing (check)");
    { Class hl = p_getClass("NTKHourLabelCollectionNode"), cn = p_getClass("NTKLabelCollectionNode");
      if (hl) orig_hlc_sub = (__typeof__(orig_hlc_sub))p_replace(hl, SELR("createSubNodes"), (IMP)hook_hlc_sub, "v8@0:4");
      if (cn) orig_lc_override = (__typeof__(orig_lc_override))p_replace(p_objGetClass((id)cn), SELR("overrideLabelPositions:with:center:"), (IMP)hook_lc_override, "v24@0:4@8^v12{CGPoint=ff}16");
      orig_scr_bounds = (__typeof__(orig_scr_bounds))p_replace(sc, SELR("bounds"), (IMP)hook_scr_bounds, "{CGRect={CGPoint=ff}{CGSize=ff}}8@0:4");
      lg(orig_hlc_sub && orig_lc_override && orig_scr_bounds ? "sk2x installed (dial label layout at watch scale)" : "sk2x: label layout method missing (check)"); }
    Class lc = p_getClass("NTKLabelCache");
    if (lc) {
        orig_lbl_text = (__typeof__(orig_lbl_text))p_replace(lc, SELR("labelForText:font:fontSize:padWithZeroes:filter:"), (IMP)hook_lbl_text, "@28@0:4@8@12f16c20@24");
        orig_lbl_tex = (__typeof__(orig_lbl_tex))p_replace(lc, SELR("textureFor:font:fontSize:padWithZeroes:"), (IMP)hook_lbl_tex, "@24@0:4@8@12f16c20");
    }
    lg(orig_scr_scale && orig_hand_create && orig_hand_shadow ? "sk2x installed (clock hands sized with asset scale 2)" : "sk2x: a hand method was missing (check)");
    lg(orig_lbl_text && orig_lbl_tex ? "sk2x installed (dial numerals from the 2x atlas)" : "sk2x: NTKLabelCache method missing (numerals unchanged)");
}
/* ---- zeuslist (flag 8388608): Hermes face in the list, not the default (D-012).
 * With com.apple.NanoTimeKit.face Zeus=YES, -[NTKFaceLibrary _loadLibraryFaces] builds a brand-new
 * library (no saved one) from the add-face order, which puts the Hermes face (style 14) first and so
 * selects it.  Once per device (marker /var/mobile/Library/Preferences/n31.zeuslist.done), after that
 * load, if the selected face is style 14 at index 0 and there is another face, select index 1 with
 * Apple's own -setSelectedFaceIndex:.  Later boots never touch the selection: a user who picks
 * the Hermes face keeps it. */
static void (*orig_lib_load)(id, SEL);
static id g_sel_face;   /* selface: the library face picked in hook_lib_load (owned by the library) */
/* Selecting in the library alone does not change the face on screen (accT/accM showed Utility):
 * NTKClockViewController keeps its own visible face.  Apple's path is
 * -[NTKClockViewController _selectFaceFromLibrary:] (= setSelectedFace: + _makeSelectedLibraryFaceVisible),
 * so call that once the clock view controller is on screen. */
static void (*orig_cvc_vda)(id, SEL, signed char);
static id g_cvc;          /* the NTKClockViewController once it has appeared */
static int g_sel_applied;
/* accT2/accM2: the clock view appeared before the library finished loading, so the face was not
 * picked yet at viewDidAppear:.  Whichever comes second applies the selection, on the main thread. */
/* the probe text is lowercased when read (flag_on), so match class names without case */
static int has_sub_ci(const char *h, const char *n) {
    for (; *h; h++) {
        const char *a = h, *b = n;
        while (*a && *b && ((*a | 32) == (*b | 32))) { a++; b++; }
        if (!*b) return 1;
    }
    return 0;
}
static void selface_apply(const char *who) {
    if (g_sel_applied || !g_cvc || !g_sel_face) return;
    g_sel_applied = 1;
    int ok = MSG(signed char, id, SEL, SEL)(g_cvc, SELR("respondsToSelector:"), SELR("_selectFaceFromLibrary:"));
    if (ok) MSG(void, id, SEL, SEL, id, signed char)(g_cvc, SELR("performSelectorOnMainThread:withObject:waitUntilDone:"),
                                                       SELR("_selectFaceFromLibrary:"), g_sel_face, 0);
    g_ln = 0; lb_s(ok ? "[NGLR] selface: NTKClockViewController _selectFaceFromLibrary: called from "
                      : "[NGLR] selface: _selectFaceFromLibrary: missing, from "); lb_s(who); lb_flush();
}
static void hook_cvc_vda(id self, SEL _cmd, signed char anim) {
    orig_cvc_vda(self, _cmd, anim);
    if (!g_cvc) { g_cvc = self; lg("selface: NTKClockViewController appeared"); }
    selface_apply("viewDidAppear");
}
static void hook_lib_load(id self, SEL _cmd) {
    orig_lib_load(self, _cmd);
    /* Test harness: "selface=<substring>" selects the first library face whose class name contains
     * it (e.g. selface=Timelapse), with Apple's own -setSelectedFaceIndex:, once per boot.  Swiping
     * through the switcher was not reliable enough to reach a given face (vav12-vav17). */
    static int sel_done;
    if (g_selface[0] && !sel_done) {
        long nf = MSG(long, id, SEL)(self, SELR("numberOfLibraryFaces"));
        g_ln = 0; lb_s("[NGLR] selface: faces="); lb_d(nf);
        for (long i = 0; i < nf; i++) {
            id f = MSG(id, id, SEL, long)(self, SELR("libraryFaceAtIndex:"), i);
            static const char *(*cnf)(const void *); static const void *(*ocf)(const void *);
            if (!cnf) { cnf = (const char *(*)(const void *))dlsym(RTLD_DEFAULT, "class_getName");
                        ocf = (const void *(*)(const void *))dlsym(RTLD_DEFAULT, "object_getClass"); }
            const char *cn = (f && cnf && ocf) ? cnf(ocf(f)) : "";
            lb_s(" "); lb_d(i); lb_s(":"); lb_s(cn);
            if (!sel_done && cn && has_sub_ci(cn, g_selface)) {
                MSG(void, id, SEL, long)(self, SELR("setSelectedFaceIndex:"), i);
                g_sel_face = f; sel_done = 1; lb_s("<-selected");
            }
        }
        lb_flush();
        selface_apply("library load");
    }
    static const char *mk = "/var/mobile/Library/Preferences/n31.zeuslist.done";
    int fd = p_open(mk, 0 /* O_RDONLY */, 0);
    if (fd >= 0) { p_close(fd); return; }
    long n = MSG(long, id, SEL)(self, SELR("numberOfLibraryFaces"));
    id f0 = n > 0 ? MSG(id, id, SEL, long)(self, SELR("libraryFaceAtIndex:"), 0) : 0;
    long st = f0 ? MSG(long, id, SEL)(f0, SELR("faceStyle")) : -1;
    long sel = MSG(long, id, SEL)(self, SELR("selectedFaceIndex"));
    if (n <= 0) return;                         /* library not loaded yet: try again next call */
    if (st == 14 && n > 1 && sel == 0) MSG(void, id, SEL, long)(self, SELR("setSelectedFaceIndex:"), 1);
    fd = p_open(mk, 0x0001 | 0x0200 /* WRONLY|CREAT */, 0644); if (fd >= 0) p_close(fd);
    g_ln = 0; lb_s("[NGLR] zeuslist: first library faces="); lb_d(n); lb_s(" first style="); lb_d(st);
    lb_s(" selected "); lb_d(sel); lb_s(" -> "); lb_d(MSG(long, id, SEL)(self, SELR("selectedFaceIndex"))); lb_flush();
}
/* Modular (NTKDigitalModularFaceView) lays out its time row, large module and bottom row of small
 * modules from per-device constants for a 4:5 watch screen: on 240x432 they fill only the top ~200 pt
 * and leave the rest black.  -_loadLayoutRules calls -_loadLayoutRulesForState:withTopGap:
 * largeModuleHeight: once per state (0 normal, 1 edit) with the gap above the large module and its
 * height (r2 = state, s0 = topGap, s1 = largeModuleHeight; NanoTimeKit 13V604 0x2dd4b0e8).  The small
 * row sits right under the large module, so giving the large module the spare height moves that row
 * to the bottom edge without touching any other measurement. */
static void (*orig_mod_llr)(id, SEL, long, float, float);
static float g_mod_extra;   /* spare height measured on the first call (0 until then) */
static void hook_mod_llr(id self, SEL _cmd, long state, float gap, float large) {
    cg_rect b = MSG(cg_rect, id, SEL)(self, SELR("bounds"));
    float add = 0;
    if (g_modfit == 2 && b.h > b.w * 1.4f) {
        /* Only the widths follow the screen: the heights are the 42 mm watch's own points, so the
         * layout ends near y = 200 (mA: bottom row at 185-199).  Everything below that is spare and
         * lengthens the large module, whose text is top-aligned, so the small-module row lands on the
         * bottom edge.  topGap is the gap above the time row (mB: adding to it pushed the time down),
         * so it stays as Apple set it. */
        float spare = b.h - 200.0f;
        if (spare > 0) { add = spare; g_mod_extra = spare; }
    }
    orig_mod_llr(self, _cmd, state, gap, large + add);
    g_ln = 0; lb_s("[NGLR] modfit state="); lb_d(state); lb_s(" bounds="); lb_d((long)b.w); lb_s("x"); lb_d((long)b.h);
    lb_s(" topGap*10="); lb_d((long)(gap * 10)); lb_s(" large*10="); lb_d((long)((large + add) * 10));
    lb_s(" added*10="); lb_d((long)(add * 10)); lb_flush();
}
static void install_modfit(void) {
    Class c = p_getClass("NTKDigitalModularFaceView");
    if (c) orig_mod_llr = (__typeof__(orig_mod_llr))p_replace(c, SELR("_loadLayoutRulesForState:withTopGap:largeModuleHeight:"),
                                                          (IMP)hook_mod_llr, "v20@0:4l8f12f16");
    lg(orig_mod_llr ? "modfit: NTKDigitalModularFaceView layout hooked" : "modfit: NTKDigitalModularFaceView missing");
}
/* cxscale: complications one size up.  Their fonts and keylines are the 42 mm watch's points, but
 * every dial is drawn to the 240 pt screen width (1.54x the watch), so next to the dial they look a
 * size too small.  After NanoTimeKit has placed a complication (-[NTKFaceView
 * _layoutComplicationViewWithWrapper:forSlot:]), scale its wrapper by CX_K:
 *  - a narrow one grows from its edge nearest the screen edge (corner and edge complications grow
 *    inward, a centred one grows evenly), so it never leaves the screen;
 *  - a wide one (more than 60% of the face) keeps its frame: its bounds shrink by CX_K and the scale
 *    brings it back, so the text is larger but the box does not move or grow.
 * The transform is reset before Apple's layout runs, so frame arithmetic always starts clean. */
#define CX_K 1.18f
typedef struct { float a, b, c, d, tx, ty; } cg_affine;
typedef struct { float x, y; } cx_pt;
static void (*orig_cx_layout)(id, SEL, id, id);
static void hook_cx_layout(id self, SEL _cmd, id wrap, id slot) {
    /* the wrapper is an NSObject (uC: -setTransform: unrecognized); the view it places is
     * -viewForLayout, a subview of the face's complication container */
    id v = 0;
    if (wrap && MSG(signed char, id, SEL, SEL)(wrap, SELR("respondsToSelector:"), SELR("viewForLayout")))
        v = MSG(id, id, SEL)(wrap, SELR("viewForLayout"));
    if (v && !MSG(signed char, id, SEL, SEL)(v, SELR("respondsToSelector:"), SELR("setTransform:"))) v = 0;
    cg_affine ident = { 1, 0, 0, 1, 0, 0 };
    if (v) MSG(void, id, SEL, cg_affine)(v, SELR("setTransform:"), ident);
    orig_cx_layout(self, _cmd, wrap, slot);
    if (!v) { static int m; if (m++ < 5) lg("cxscale: wrapper without a view"); return; }
    wrap = v;
    id sv = MSG(id, id, SEL)(v, SELR("superview"));
    cg_rect fb = MSG(cg_rect, id, SEL)(sv ? sv : self, SELR("bounds"));
    cg_rect f = MSG(cg_rect, id, SEL)(wrap, SELR("frame"));
    { static int n; if (n++ < 8) { g_ln = 0; lb_s("[NGLR] cxscale #"); lb_d(n); lb_s(" frame "); lb_d((long)f.x); lb_s(","); lb_d((long)f.y);
        lb_s(" "); lb_d((long)f.w); lb_s("x"); lb_d((long)f.h); lb_s(" in "); lb_d((long)fb.w); lb_s("x"); lb_d((long)fb.h); lb_flush(); } }
    if (f.w <= 1 || f.h <= 1 || fb.w <= 1) return;
    cg_affine k = { CX_K, 0, 0, CX_K, 0, 0 };
    cx_pt c = { f.x + f.w / 2, f.y + f.h / 2 };
    if (f.w > fb.w * 0.6f) {
        cg_rect nb = { 0, 0, f.w / CX_K, f.h };      /* same width on screen, taller text */
        nb.h = f.h;                                    /* height grows: keep the top edge */
        MSG(void, id, SEL, cg_rect)(wrap, SELR("setBounds:"), nb);
        MSG(void, id, SEL, cg_affine)(wrap, SELR("setTransform:"), k);
        c.y = f.y + f.h * CX_K / 2;
        if (f.y + f.h * CX_K > fb.h) c.y = f.y + f.h - f.h * CX_K / 2;   /* bottom-anchored if it would spill */
        MSG(void, id, SEL, cx_pt)(wrap, SELR("setCenter:"), c);
        return;
    }
    float gw = f.w * (CX_K - 1), gh = f.h * (CX_K - 1);
    if (f.x + f.w / 2 < fb.w * 0.33f) c.x += gw / 2;                  /* left: keep left edge */
    else if (f.x + f.w / 2 > fb.w * 0.67f) c.x -= gw / 2;             /* right: keep right edge */
    if (f.y + f.h / 2 < fb.h * 0.33f) c.y += gh / 2;                  /* top: keep top edge */
    else if (f.y + f.h / 2 > fb.h * 0.67f) c.y -= gh / 2;             /* bottom: keep bottom edge */
    MSG(void, id, SEL, cg_affine)(wrap, SELR("setTransform:"), k);
    MSG(void, id, SEL, cx_pt)(wrap, SELR("setCenter:"), c);
}
static void install_cxscale(void) {
    Class c = p_getClass("NTKFaceView");
    if (c) orig_cx_layout = (__typeof__(orig_cx_layout))p_replace(c, SELR("_layoutComplicationViewWithWrapper:forSlot:"),
                                                              (IMP)hook_cx_layout, "v16@0:4@8@12");
    lg(orig_cx_layout ? "cxscale: NTKFaceView complication layout hooked" : "cxscale: NTKFaceView method missing");
}
static void install_zeuslist(void) {
    Class fl = p_getClass("NTKFaceLibrary");
    if (fl) orig_lib_load = (__typeof__(orig_lib_load))p_replace(fl, SELR("_loadLibraryFaces"), (IMP)hook_lib_load, "v8@0:4");
    Class cvc = p_getClass("NTKClockViewController");
    if (g_selface[0] && cvc) orig_cvc_vda = (__typeof__(orig_cvc_vda))p_replace(cvc, SELR("viewDidAppear:"), (IMP)hook_cvc_vda, "v12@0:4c8");
    if (g_selface[0]) lg(orig_cvc_vda ? "selface: NTKClockViewController viewDidAppear: hooked" : "selface: NTKClockViewController missing");
    lg(orig_lib_load ? "zeuslist installed (Hermes face listed, not selected by default)" : "zeuslist: NTKFaceLibrary _loadLibraryFaces missing");
}
static int g_face45;
/* geolog: dump the SpriteKit scene under a face view (sizes in points, as SpriteKit sees them). */
typedef struct { float x, y; } cg_pt;
typedef struct { float w, h; } cg_sz;
static void geo_dump_node(id n, int depth) {
    static int lines;
    if (!n || depth > 5 || lines > 120) return;
    lines++;
    const char *(*cn)(const void *) = (const char *(*)(const void *))dlsym(RTLD_DEFAULT, "class_getName");
    id nm = MSG(id, id, SEL)(n, SELR("name"));
    g_ln = 0; lb_s("[NGLR] geosk ");
    for (int i = 0; i < depth; i++) lb_s(". ");
    lb_s(cn ? cn(MSG(const void *, id, SEL)(n, SELR("class"))) : "?"); lb_s(" ");
    lb_s(nm ? MSG(const char *, id, SEL)(nm, SELR("UTF8String")) : "-");
    cg_pt p = MSG(cg_pt, id, SEL)(n, SELR("position"));
    lb_s(" pos "); lb_d((long)p.x); lb_s(","); lb_d((long)p.y);
    lb_s(" scl x100 "); lb_d((long)(MSG(float, id, SEL)(n, SELR("xScale")) * 100)); lb_s(","); lb_d((long)(MSG(float, id, SEL)(n, SELR("yScale")) * 100));
    if (MSG(signed char, id, SEL, SEL)(n, SELR("respondsToSelector:"), SELR("texture"))) {
        cg_sz z = MSG(cg_sz, id, SEL)(n, SELR("size"));
        lb_s(" size "); lb_d((long)z.w); lb_s("x"); lb_d((long)z.h);
        if (MSG(signed char, id, SEL, SEL)(n, SELR("respondsToSelector:"), SELR("anchorPoint"))) {
            cg_pt ap = MSG(cg_pt, id, SEL)(n, SELR("anchorPoint")); lb_s(" anchor x100 "); lb_d((long)(ap.x * 100)); lb_s(","); lb_d((long)(ap.y * 100)); }
    }
    lb_flush();
    id ch = MSG(id, id, SEL)(n, SELR("children"));
    unsigned long cnt = ch ? MSG(unsigned long, id, SEL)(ch, SELR("count")) : 0;
    for (unsigned long i = 0; i < cnt && i < 40; i++) geo_dump_node(MSG(id, id, SEL, unsigned long)(ch, SELR("objectAtIndex:"), i), depth + 1);
}
static void geo_find_sk(id v, int depth) {
    if (!v || depth > 6) return;
    Class skv = p_getClass("SKView");
    if (skv && MSG(signed char, id, SEL, Class)(v, SELR("isKindOfClass:"), skv)) {
        id sc = MSG(id, id, SEL)(v, SELR("scene"));
        cg_rect vb = MSG(cg_rect, id, SEL)(v, SELR("bounds"));
        g_ln = 0; lb_s("[NGLR] geosk SKView "); lb_d((long)vb.w); lb_s("x"); lb_d((long)vb.h);
        lb_s(" contentScale x100 "); lb_d((long)(MSG(float, id, SEL)(v, SELR("contentScaleFactor")) * 100));
        if (sc) { cg_sz z = MSG(cg_sz, id, SEL)(sc, SELR("size")); lb_s(" scene "); lb_d((long)z.w); lb_s("x"); lb_d((long)z.h);
                  lb_s(" scaleMode "); lb_d(MSG(long, id, SEL)(sc, SELR("scaleMode"))); }
        lb_flush();
        if (sc) geo_dump_node(sc, 0);
        return;
    }
    id subs = MSG(id, id, SEL)(v, SELR("subviews"));
    unsigned long cnt = subs ? MSG(unsigned long, id, SEL)(subs, SELR("count")) : 0;
    for (unsigned long i = 0; i < cnt; i++) geo_find_sk(MSG(id, id, SEL, unsigned long)(subs, SELR("objectAtIndex:"), i), depth + 1);
}
static id g_geo_face;
static void geo_dump_cb(void *ctx) { (void)ctx; if (g_geo_face) geo_find_sk(g_geo_face, 0); }
typedef struct { float a, b, c, d, tx, ty; } cg_xform;
/* face45: lay the face out at the watch's own design size (42 mm 156x195 pt, 38 mm 136x170 pt,
 * as -[UIDevice puic_deviceVariant] says) and scale it up to the full screen width, centred.
 * Bounds and transform only; the frame others set (screen size) and the centre stay theirs. */
static void face45_apply(id self) {
    id sv = MSG(id, id, SEL)(self, SELR("superview"));
    if (!sv) return;
    if (!(g_face45 & 4)) {   /* skip the switcher's cards unless asked */
        const char *(*cn0)(const void *) = (const char *(*)(const void *))dlsym(RTLD_DEFAULT, "class_getName");
        id v = sv;
        for (int d = 0; v && d < 4 && cn0; d++) {
            const char *n = cn0(MSG(const void *, id, SEL)(v, SELR("class")));
            if (n && !strncmp(n, "PUICPage", 8)) return;
            v = MSG(id, id, SEL)(v, SELR("superview"));
        }
    }
    cg_rect pb = MSG(cg_rect, id, SEL)(sv, SELR("bounds"));
    cg_rect b = MSG(cg_rect, id, SEL)(self, SELR("bounds"));
    if (!(pb.w > 0 && pb.h * 4 > pb.w * 5 + 4)) return;          /* container not taller than 4:5 */
    if (b.w != pb.w || b.h != pb.h) return;                          /* already done, or not full-screen */
    id dev = MSG(id, id, SEL)(p_getClass("UIDevice"), SELR("currentDevice"));
    long variant = MSG(long, id, SEL)(dev, SELR("puic_deviceVariant"));
    float dw = variant ? 156.f : 136.f, dh = variant ? 195.f : 170.f;
    float k = pb.w / dw;
    cg_rect nb = { 0, 0, dw, dh };
    MSG(void, id, SEL, cg_rect)(self, SELR("setBounds:"), nb);
    cg_xform t = { k, 0, 0, k, 0, 0 };
    MSG(void, id, SEL, cg_xform)(self, SELR("setTransform:"), t);
    static int nlog;
    if (nlog++ < 20) { g_ln = 0; lb_s("[NGLR] face45 "); lb_x((unsigned long)self); lb_s(" design "); lb_d((long)dw); lb_s("x"); lb_d((long)dh); lb_s(" scale x1000 "); lb_d((long)(k * 1000)); lb_flush(); }
}
static void (*orig_fv_dms)(id, SEL);
static void hook_fv_dms(id self, SEL cmd) { if (orig_fv_dms) orig_fv_dms(self, cmd); if (g_face45 & 1) face45_apply(self); }
static void hook_fv_layout(id self, SEL cmd) {
    /* face45 (flag 262144): watch faces are designed for a 4:5 screen (42 mm 156x195 pt, 38 mm
     * 136x170 pt).  On the 240x432 nano 7 screen the face view fills the whole window and the
     * faces scale some parts by width and some by height, so dials and digits are cut at the
     * sides.  Keep the face view 4:5: full width, centred vertically. */
    if (g_face45 & 1) face45_apply(self);
    orig_fv_layout(self, cmd);
    if (!(g_face45 & 2)) return;
    {   static int armed;
        if (!armed) {
            id sv0 = MSG(id, id, SEL)(self, SELR("superview")); id sv1 = sv0 ? MSG(id, id, SEL)(sv0, SELR("superview")) : 0;
            const char *(*cn1)(const void *) = (const char *(*)(const void *))dlsym(RTLD_DEFAULT, "class_getName");
            const char *n1 = sv1 && cn1 ? cn1(MSG(const void *, id, SEL)(sv1, SELR("class"))) : "";
            if (!strcmp(n1, "NTKClockView")) {   /* the live face on the clock, not a snapshot */
                armed = 1; g_geo_face = MSG(id, id, SEL)(self, SELR("retain"));
                void (*daf)(unsigned long long, void *, void *, void (*)(void *)) = (void (*)(unsigned long long, void *, void *, void (*)(void *)))dlsym(RTLD_DEFAULT, "dispatch_after_f");
                unsigned long long (*dtime)(unsigned long long, long long) = (unsigned long long (*)(unsigned long long, long long))dlsym(RTLD_DEFAULT, "dispatch_time");
                void *mq = dlsym(RTLD_DEFAULT, "_dispatch_main_q");
                if (daf && dtime && mq) daf(dtime(0, 15000000000LL), mq, NULL, geo_dump_cb);
            }
        }
    }
    {   static int nchain;
        if (nchain < 80) {
            const char *(*cn0)(const void *) = (const char *(*)(const void *))dlsym(RTLD_DEFAULT, "class_getName");
            g_ln = 0; lb_s("[NGLR] geochain "); lb_x((unsigned long)self); lb_s(" ");
            id v = self; int depth = 0;
            while (v && depth < 7) {
                lb_s(cn0 ? cn0(MSG(const void *, id, SEL)(v, SELR("class"))) : "?");
                lb_rect(" ", MSG(cg_rect, id, SEL)(v, SELR("frame")));
                lb_s("| ");
                v = MSG(id, id, SEL)(v, SELR("superview")); depth++;
            }
            lb_flush(); nchain++;
        }
    }
    static const void *seen[48]; static int ns;
    const void *cls = MSG(const void *, id, SEL)(self, SELR("class"));
    for (int i = 0; i < ns; i++) if (seen[i] == cls) return;
    if (ns < 48) seen[ns++] = cls;
    const char *(*cn)(const void *) = (const char *(*)(const void *))dlsym(RTLD_DEFAULT, "class_getName");
    g_ln = 0; lb_s("[NGLR] geolog "); lb_s(cn ? cn(cls) : "?"); lb_s(" ");
    lb_rect("bounds ", MSG(cg_rect, id, SEL)(self, SELR("bounds")));
    lb_rect("frame ", MSG(cg_rect, id, SEL)(self, SELR("frame")));
    id sv = MSG(id, id, SEL)(self, SELR("superview"));
    if (sv) { lb_s("super "); lb_s(cn ? cn(MSG(const void *, id, SEL)(sv, SELR("class"))) : "?"); lb_rect(" ", MSG(cg_rect, id, SEL)(sv, SELR("bounds"))); }
    id w = MSG(id, id, SEL)(self, SELR("window"));
    if (w) lb_rect("window ", MSG(cg_rect, id, SEL)(w, SELR("bounds")));
    lb_flush();
    static int once;
    if (!once++) {
        id scr = MSG(id, id, SEL)(p_getClass("UIScreen"), SELR("mainScreen"));
        g_ln = 0; lb_s("[NGLR] geolog screen ");
        lb_rect("bounds ", MSG(cg_rect, id, SEL)(scr, SELR("bounds")));
        lb_s("scale x100 "); lb_d((long)(MSG(float, id, SEL)(scr, SELR("scale")) * 100));
        signed char (*ic)(void) = (signed char (*)(void))dlsym(RTLD_DEFAULT, "NTKDeviceIsCompact");
        float (*ms)(void) = (float (*)(void))dlsym(RTLD_DEFAULT, "NTKMainScreenScale");
        signed char (*pc)(void) = (signed char (*)(void))dlsym(RTLD_DEFAULT, "PUICDeviceIsCompact");
        lb_s(" NTKDeviceIsCompact "); lb_d(ic ? ic() : -1);
        lb_s(" PUICDeviceIsCompact "); lb_d(pc ? pc() : -1);
        lb_s(" NTKMainScreenScale x100 "); lb_d(ms ? (long)(ms() * 100) : -1);
        id dev = MSG(id, id, SEL)(p_getClass("UIDevice"), SELR("currentDevice"));
        lb_s(" puic_deviceVariant "); lb_d(MSG(long, id, SEL)(dev, SELR("puic_deviceVariant")));
        lb_flush();
        typedef struct { const char *fname; void *fbase; const char *sname; void *saddr; } dlinfo;
        int (*dla)(const void *, dlinfo *) = (int (*)(const void *, dlinfo *))dlsym(RTLD_DEFAULT, "dladdr");
        void *(*gim)(Class, SEL) = (void *(*)(Class, SEL))dlsym(RTLD_DEFAULT, "class_getMethodImplementation");
        void *imp = gim ? gim(p_getClass("UIDevice"), SELR("puic_deviceVariant")) : 0;
        dlinfo di = {0};
        if (imp && dla && dla(imp, &di)) {
            g_ln = 0; lb_s("[NGLR] geolog puic_deviceVariant IMP "); lb_s(di.fname ? di.fname : "?");
            lb_s(" +0x"); lb_x((unsigned long)imp - (unsigned long)di.fbase); lb_s(" sym "); lb_s(di.sname ? di.sname : "?"); lb_flush();
        }
    }
}
static void install_geolog(void) {
    if (orig_fv_layout) return;
    Class c = p_getClass("NTKFaceView");
    if (c) orig_fv_layout = (__typeof__(orig_fv_layout))p_replace(c, SELR("layoutSubviews"), (IMP)hook_fv_layout, "v8@0:4");
    if (c && (g_face45 & 1)) {
        /* NTKFaceView inherits -didMoveToSuperview; keep UIView's IMP to call when nothing was replaced. */
        void *(*gmi)(Class, SEL) = (void *(*)(Class, SEL))dlsym(RTLD_DEFAULT, "class_getMethodImplementation");
        void *inherited = gmi ? gmi(c, SELR("didMoveToSuperview")) : 0;
        orig_fv_dms = (__typeof__(orig_fv_dms))p_replace(c, SELR("didMoveToSuperview"), (IMP)hook_fv_dms, "v8@0:4");
        if (!orig_fv_dms) orig_fv_dms = (__typeof__(orig_fv_dms))inherited;
    }
    lg(orig_fv_layout ? "geolog installed (-[NTKFaceView layoutSubviews])" : "geolog: NTKFaceView missing");
}
static void install_skprobe(void) {
    { Class pr = p_getClass("PUICResources");
      if (pr) orig_puic_named = (__typeof__(orig_puic_named))p_replace(p_objGetClass((id)pr), SELR("imageNamed:inBundle:shouldCache:"), (IMP)hook_puic_named, "@17@0:4@8@12c16");
      if (!orig_puic_named) lg("skprobe: PUICResources hook missing"); }
    { Class a = p_getClass("SKTextureAtlas");
      if (a) orig_skx_export = (__typeof__(orig_skx_export))p_replace(p_objGetClass((id)a), SELR("_exportAtlasWithDictionary:toFile:forcePOT:"), (IMP)hook_skx_export, "v17@0:4@8@12c16");
      if (!orig_skx_export) lg("skprobe: atlas export hook missing"); }
    skp_add(0, "SKTexture", 0, "initWithImageNamed:");
    skp_add(1, "SKTexture", 1, "_textureWithImageNamed:");
    skp_add(2, "SKTextureAtlas", 1, "atlasNamed:");
    skp_add(3, "SKTextureAtlas", 0, "textureNamed:");
    skp_add(4, "SKSpriteNode", 0, "initWithImageNamed:");
    skp_add(5, "SKSpriteNode", 1, "spriteNodeWithImageNamed:");
    skp_add(6, "SKTextureAtlas", 1, "atlasWithDictionary:");
    Class t = p_getClass("SKTexture");
    Class m = t ? p_objGetClass((id)t) : NULL;
    if (!m) { lg("skprobe: SKTexture not loaded; NOT installed"); return; }
    orig_skt_named = (__typeof__(orig_skt_named))p_replace(m, SELR("textureWithImageNamed:"), (IMP)hook_skt_named, "@12@0:4@8");
    orig_skt_image = (__typeof__(orig_skt_image))p_replace(m, SELR("textureWithImage:"), (IMP)hook_skt_image, "@12@0:4@8");
    lg(orig_skt_named && orig_skt_image ? "skprobe installed" : "skprobe: a method was missing (check)");
}
static void install_chglog(void) {
    static const char *tbl[][2] = {
        { "CSLChargingManager", "_acStatusChanged:" }, { "CSLChargingManager", "_chargingChanged:" }, { "CSLChargingManager", "onAcOrientationTimer" },
        { "CSLChargingAlertProvider", "onChargerWillAlert" }, { "CSLChargingAlertProvider", "offCharger" }, { "CSLChargingAlertProvider", "_presentChargingAlert" },
        { "CSLChargingAlertProvider", "_resetChargingAlertTimer:" }, { "CSLChargingAlertProvider", "_timerFired:" },
        { "CSLChargingAlertProvider", "chargingAlertDidAppear:" }, { "CSLChargingAlertProvider", "chargingAlertDidDisappear:" },
        { "CSLChargingAlertProvider", "_chargingChanged:" }, { "CSLChargingAlertProvider", "_dismissChargingAlert" },
    };
    void *(*gim)(Class, SEL) = (void *(*)(Class, SEL))dlsym(RTLD_DEFAULT, "class_getInstanceMethod");
    IMP (*mimp)(void *) = (IMP (*)(void *))dlsym(RTLD_DEFAULT, "method_getImplementation");
    const char *(*menc)(void *) = (const char *(*)(void *))dlsym(RTLD_DEFAULT, "method_getTypeEncoding");
    g_ln = 0; lb_s("[NGLR] chglog installed:");
    for (unsigned k = 0; k < sizeof tbl / sizeof tbl[0] && g_cg_n < CG_N; k++) {
        Class c = p_getClass(tbl[k][0]); SEL sl = SELR(tbl[k][1]); void *m = (c && gim) ? gim(c, sl) : NULL;
        if (!m) { lb_s(" -"); lb_s(tbl[k][1]); continue; }
        g_cg[g_cg_n].sel = sl; g_cg[g_cg_n].cls = tbl[k][0]; g_cg[g_cg_n].name = tbl[k][1]; g_cg[g_cg_n].orig = mimp(m);
        p_replace(c, sl, (IMP)cg_hook, menc(m)); g_cg_n++; lb_s(" +"); lb_s(tbl[k][1]);
    }
    lb_flush();
}

static int flag_on(void) {
    const char *paths[2] = { "/var/mobile/n31_probe", "/private/var/mobile/n31_probe" };
    for (int i = 0; i < 2; i++) {
        int fd = p_open(paths[i], 0, 0);
        if (fd < 0) continue;
        char b[128]; long n = p_read(fd, b, sizeof b - 1); p_close(fd);
        if (n <= 0) continue;
        b[n] = 0;
        for (int k = 0; b[k]; k++) if (b[k] >= 'A' && b[k] <= 'Z') b[k] = (char)(b[k] + 32);
        {   /* anim=NN: animation duration percentage (5..400), parsed here so it works
             * with or without the existing nglr flag. No token = feature off. */
            const char *q = b;
            for (; *q; q++) {
                if (q[0] == 'a' && q[1] == 'n' && q[2] == 'i' && q[3] == 'm' && q[4] == '=') {
                    int v = 0; const char *r = q + 5;
                    while (*r >= '0' && *r <= '9') v = v * 10 + (*r++ - '0');
                    if (v >= 5 && v <= 400) g_anim_pct = v;
                    break;
                }
            }
        }
        {   /* fps=NN: target display-link rate (5..60). frameInterval = round(60/NN). */
            const char *q = b;
            for (; *q; q++) {
                if (q[0] == 'f' && q[1] == 'p' && q[2] == 's' && q[3] == '=') {
                    int v = 0; const char *r = q + 4;
                    while (*r >= '0' && *r <= '9') v = v * 10 + (*r++ - '0');
                    if (v >= 5 && v <= 60) g_fps_cap = v;
                    break;
                }
            }
        }
        for (int k = 0; b[k]; k++) {
            const char *t = "snapgen="; int j = 0;
            while (t[j] && b[k + j] == t[j]) j++;
            if (t[j]) continue;
            const char *q = b + k + 8; int K = 0, M = 1;
            while (*q >= '0' && *q <= '9') K = K * 10 + (*q++ - '0');
            if (*q == '+') { q++; M = 0; while (*q >= '0' && *q <= '9') M = M * 10 + (*q++ - '0'); }
            g_sg_k = K; g_sg_m = M; break;
        }
        g_audiotest = has_sub(b, "audiotest");
        g_blitu = has_sub(b, "blitu");
        /* D-026: on by default since bi2 (every hardware fill read back equal); "noblit" turns it off */
        g_blitgl = !has_sub(b, "noblit");
        ngb_verify = has_sub(b, "blitchk");
        {   /* colour x texture fragment fast path: on by default; "noctex" off, "ctexchk" compares every fragment with the VM */
            extern int ngl_ctex_disable, ngl_ctex_check; extern void (*ngl_ctex_report)(int);
            ngl_ctex_disable = has_sub(b, "noctex");
            if (has_sub(b, "ctexchk")) { ngl_ctex_check = 2000000000; ngl_ctex_report = ctex_report; }
        }
        {   /* NEON bilinear sampling (D-032): on by default; "noneon" off, "neonchk" recomputes every call in scalar */
            extern int ngl_neon_disable, ngl_neon_check; extern void (*ngl_neon_report)(int, int);
            ngl_neon_disable = has_sub(b, "noneon");
            if (has_sub(b, "neonchk")) { ngl_neon_check = 2000000000; ngl_neon_report = neon_report; }
        }
        g_acceltest = has_sub(b, "acceltest");
        g_mbxq = has_sub(b, "mbxq");
        g_mbxrt = has_sub(b, "mbxrt");
        /* MBX offload is on by default (D-036): "nombx" keeps every draw on the CPU, "mbxchk" runs
         * both and keeps the CPU result (comparison only) */
        g_mbx = has_sub(b, "nombx") ? 0 : has_sub(b, "mbxchk") ? 2 : 1;
        /* "mbxrej" counts why a draw is not offered to MBX; report-only, no draw change */
        ngl_mbx_rej_enabled = has_sub(b, "mbxrej");
        /* A/B switches for the two low-risk NGL fast paths */
        ngl_clearfast_disable = has_sub(b, "noclearfast");
        ngl_blendfast_disable = has_sub(b, "noblendfast");
        g_wdlog = has_sub(b, "wdlog");
        g_vidlog = has_sub(b, "vidlog");
        g_novidfix = has_sub(b, "novidfix");
        g_noavc = has_sub(b, "noavc");
        g_novidfill = has_sub(b, "novidfill");
        /* on by default (2026-12-13, mD/uE): "nomodfit" / "nocxscale" turn them off, "modlog" logs only */
        g_modfit = has_sub(b, "nomodfit") ? 0 : has_sub(b, "modlog") ? 1 : 2;
        g_cxscale = !has_sub(b, "nocxscale");
        { const char *q = 0; for (const char *t = b; *t; t++) if (!strncmp(t, "selface=", 8)) { q = t + 8; break; }
          unsigned k = 0; if (q) while (q[k] && q[k] != ' ' && q[k] != '\n' && k + 1 < sizeof g_selface) { g_selface[k] = q[k]; k++; }
          g_selface[k] = 0; }
        return (has_sub(b, "nglr") ? 1 : 0) | (has_sub(b, "img2x") ? 2 : 0) | (has_sub(b, "nosnap") ? 4 : 0) | (has_sub(b, "memwarn") ? 8 : 0) | (has_sub(b, "snapflush") ? 16 : 0) | (has_sub(b, "viewlife") ? 32 : 0) | (has_sub(b, "bbsw") ? 64 : 0) | (has_sub(b, "linklife") ? 128 : 0) | (has_sub(b, "noorblp") ? 256 : 0) | (has_sub(b, "nightlog") ? 512 : 0) | (has_sub(b, "snappool") ? 1024 : 0) | (has_sub(b, "ctxrr") ? 2048 : 0) | (has_sub(b, "commitdrain") ? 4096 : 0) | (has_sub(b, "drainvc") ? 8192 : 0) | (has_sub(b, "chglog") ? 16384 : 0) | (has_sub(b, "skprobe") ? 32768 : 0) | (has_sub(b, "scrlog") ? 65536 : 0) | (has_sub(b, "geolog") ? 131072 : 0) | (has_sub(b, "face45") ? 262144 : 0) | (has_sub(b, "f45card") ? 524288 : 0) | (has_sub(b, "sk2x") ? 1048576 : 0) | (has_sub(b, "uidump") ? 2097152 : 0) | (has_sub(b, "zss") ? 4194304 : 0) | (has_sub(b, "zeuslist") ? 8388608 : 0) | (has_sub(b, "hexpack") ? 16777216 : 0) | (has_sub(b, "zoomprobe") ? 33554432 : 0) | (has_sub(b, "svclog") ? 67108864 : 0) | (has_sub(b, "crownlog") ? 134217728 : 0) | (has_sub(b, "shdump") ? 268435456 : 0) | (has_sub(b, "aotcheck") ? 536870912 : 0) | (has_sub(b, "noaot") ? 1073741824 : 0);
    }
    return 0;
}



/* linklife (flag "linklife", 128): do display links keep the snapshotted face views alive?
 * A CADisplayLink retains its target until -invalidate. Counts creations by target class and
 * invalidations; also turns on viewlife's dealloc counters. Measurement only. */
static int g_dl_new, g_dl_inval;
static IMP g_dl_new_orig, g_dl_inval_orig;
static id hook_dl_new(id cls, SEL cmd, id target, SEL action) {
    g_dl_new++;
    if (g_dl_new <= 60) {
        g_ln = 0; lb_s("[NGLR] linklife new #"); lb_d(g_dl_new); lb_s(" target ");
        lb_s(target && p_className ? p_className(p_objGetClass(target)) : "nil");
        lb_s(" sel "); lb_s(action && p_selName ? p_selName(action) : "nil");
        lb_s(" main "); lb_d(p_pthread_main_np ? p_pthread_main_np() : -1);
        lb_s(" invalidated so far "); lb_d(g_dl_inval); lb_flush();
    }
    return ((id (*)(id, SEL, id, SEL))g_dl_new_orig)(cls, cmd, target, action);
}
static void hook_dl_inval(id self, SEL cmd) {
    g_dl_inval++;
    if (g_dl_inval <= 60) { g_ln = 0; lb_s("[NGLR] linklife invalidate #"); lb_d(g_dl_inval); lb_s(" created "); lb_d(g_dl_new); lb_flush(); }
    ((void (*)(id, SEL))g_dl_inval_orig)(self, cmd);
}
static void install_linklife(void) {
    Class dl = p_getClass("CADisplayLink");
    if (!dl || !p_objGetClass) { lg("linklife: CADisplayLink missing; NOT installed"); return; }
    g_dl_new_orig = p_replace(p_objGetClass((id)dl), SELR("displayLinkWithTarget:selector:"), (IMP)hook_dl_new, "@16@0:4@8:12");
    g_dl_inval_orig = p_replace(dl, SELR("invalidate"), (IMP)hook_dl_inval, "v8@0:4");
    lg((g_dl_new_orig && g_dl_inval_orig) ? "linklife installed (CADisplayLink create/invalidate)" : "linklife: a method was missing; counts incomplete");
}
/* bbsw (backboardd only, flag "bbsw"): which renderer does the window server use?
 * QuartzCore 13V604 statics (docs/PROGRESS.md 2026-12-10): EAGLServer vtable 0x2ecf9c80,
 * slot +0x24 = EAGLServer::render_update (0x22e8a22c). It calls EAGLServer::renderer()
 * (0x22e8a0d8); NULL means the base Server::render_update with the SWContext CPU renderer.
 * The wrapper calls renderer() itself (lazy, idempotent, same thread) and logs the answer,
 * then runs the original. Slide from CAGetDebugFlags (0x22d9921c). Measurement only. */
static unsigned long g_qc_slide;
static void *(*g_bb_renderer)(void *);
static void *(*g_bb_eagl_ctx)(void *);
static unsigned (*g_bb_ctx_api)(void *);
static void (*g_bb_ru_orig)(void *, void *, unsigned *);
static void hook_bb_render_update(void *self, void *upd, unsigned *flags) {
    static int n;
    n++;
    if (n <= 6 || n % 500 == 0) {
        void *r = g_bb_renderer(self);
        void *disp = *(void **)((char *)self + 0x38);
        void *ec = disp ? g_bb_eagl_ctx(disp) : NULL;
        g_ln = 0; lb_s("[NGLR] bbsw render_update #"); lb_d(n); lb_s(" renderer "); lb_x((unsigned long)r);
        lb_s(r ? " (GL/Metal path)" : " (NULL -> SWContext CPU path)");
        lb_s(" eagl_context "); lb_x((unsigned long)ec);
        if (ec) { lb_s(" api "); lb_d((long)g_bb_ctx_api(ec)); }
        lb_flush();
    }
    g_bb_ru_orig(self, upd, flags);
}
static void install_bbsw(void) {
    void *df = dlsym(RTLD_DEFAULT, "CAGetDebugFlags");
    if (!df) { lg("bbsw: CAGetDebugFlags not found; NOT installed"); return; }
    g_qc_slide = ((unsigned long)df & ~1UL) - 0x22d9921cUL;
    unsigned long *slot = (unsigned long *)(0x2ecf9ca4UL + g_qc_slide);
    if (*slot != 0x22e8a22dUL + g_qc_slide) { g_ln = 0; lb_s("[NGLR] bbsw: vtable slot mismatch, found "); lb_x(*slot); lb_s(" slide "); lb_x(g_qc_slide); lb_s("; NOT installed"); lb_flush(); return; }
    g_bb_renderer = (void *(*)(void *))((0x22e8a0d8UL + g_qc_slide) | 1);
    g_bb_eagl_ctx = (void *(*)(void *))((0x22e75290UL + g_qc_slide) | 1);
    g_bb_ctx_api = (unsigned (*)(void *))((0x22df3370UL + g_qc_slide) | 1);
    g_bb_ru_orig = (void (*)(void *, void *, unsigned *))*slot;
    *slot = (unsigned long)hook_bb_render_update;
    g_ln = 0; lb_s("[NGLR] bbsw installed in backboardd, slide "); lb_x(g_qc_slide); lb_flush();
}
#define RS(var, name) var = (__typeof__(var))dlsym(RTLD_DEFAULT, name)


/* orblp: long press in place of Force Touch, through Apple's own fallback.
 * PepperUICore 13V604 already has it: -[ORBTapGestureRecognizer touchesBegan:withEvent:] reads a
 * once-computed flag = !+[PUICApplication supportsOrb]; when set it runs
 * -_updateLongPressForTouchesBegan:event:, which drives the Orb progress from a 0.65 s timer
 * instead of UITouch force. +supportsOrb is YES only when MobileGestalt ProductType starts with
 * "Watch1,1"/"Watch1,2" (disassembly 0x26fb5f60). This board reports Watch1,1 but has no force
 * sensor, so the stock answer is wrong for the hardware. Answering NO is the whole change: the
 * clock face's switcher, Carousel's orb zoom and every PUICActionController menu then get the
 * stock long-press path. Default on in every injected process; "noorblp" in n31_probe turns it off. */
static int g_orb_log;
/* K12 targeted: keep the stock +supportOrb=YES answer in Carousel so the ORB
 * long-press fallback cannot steal a honeycomb icon tap.  App processes keep
 * the long-press fallback for Force Touch menus (the orb-long-press path),
 * since +supportsOrb returns NO there. */
static int g_orb_carousel;
static int hook_supportsOrb(id cls, SEL cmd) {
    (void)cls; (void)cmd; static int n;
    if (g_orb_log && ++n <= 3)
        lg(g_orb_carousel ? "orblp: +supportsOrb asked -> YES (Carousel K12: stock path)"
                          : "orblp: +supportsOrb asked -> NO");
    return g_orb_carousel ? 1 : 0;
}
static IMP g_orb_tb_orig, g_orb_te_orig, g_orb_tc_orig;
static void orb_tlog(const char *what, id self) {
    static int n; if (++n > 40) return;
    g_ln = 0; lb_s("[NGLR] orblp: ORB "); lb_s(what); lb_s(" gr 0x"); lb_x((unsigned long)self);
    id v = ((id (*)(id, SEL))p_msg)(self, SELR("view"));
    lb_s(" view "); lb_s(v && p_className ? p_className(p_objGetClass(v)) : "nil");
    lb_s(" state "); lb_d((long)((long (*)(id, SEL))p_msg)(self, SELR("state")));
    lb_s(" enabled "); lb_d((long)(((signed char (*)(id, SEL))p_msg)(self, SELR("isEnabled"))));
    lb_flush();
}
static void hook_orb_tb(id self, SEL cmd, id t, id e) { orb_tlog("touchesBegan", self); ((void (*)(id, SEL, id, id))g_orb_tb_orig)(self, cmd, t, e); }
static void hook_orb_te(id self, SEL cmd, id t, id e) { orb_tlog("touchesEnded", self); ((void (*)(id, SEL, id, id))g_orb_te_orig)(self, cmd, t, e); }
static void hook_orb_tc(id self, SEL cmd, id t, id e) { orb_tlog("touchesCancelled", self); ((void (*)(id, SEL, id, id))g_orb_tc_orig)(self, cmd, t, e); }
static IMP g_orb_lpbegan_orig, g_orb_latch_orig, g_orb_cleanup_orig;
static void hook_orb_latch(id self, SEL cmd, id gr) {
    lg("orblp: Orb latched (delegate -ORBTapGestureRecognizerDidLatch:)");
    ((void (*)(id, SEL, id))g_orb_latch_orig)(self, cmd, gr);
}
static void hook_orb_lpbegan(id self, SEL cmd, id touches, id event) {
    lg("orblp: long-press timer started (-[ORBTapGestureRecognizer _updateLongPressForTouchesBegan:event:])");
    if (!g_orb_latch_orig && p_objGetClass) {
        id d = ((id (*)(id, SEL))p_msg)(self, SELR("orbDelegate"));
        if (d) {
            Class dc = p_objGetClass(d);
            SEL ls = SELR("ORBTapGestureRecognizerDidLatch:");
            void *(*gim)(Class, SEL) = (void *(*)(Class, SEL))dlsym(RTLD_DEFAULT, "class_getInstanceMethod");
            IMP (*gmi)(Class, SEL) = (IMP (*)(Class, SEL))dlsym(RTLD_DEFAULT, "class_getMethodImplementation");
            /* Only wrap a method the delegate really has (own or inherited). class_replaceMethod would
             * otherwise ADD it (changing respondsToSelector:) and return NULL for an inherited one,
             * and the wrapper then jumped to 0 (mkt8: Carousel EXC_BAD_ACCESS pc=0 right after latch). */
            if (gim && gmi && gim(dc, ls)) {
                IMP cur = gmi(dc, ls);
                IMP prev = p_replace(dc, ls, (IMP)hook_orb_latch, "v12@0:4@8");
                g_orb_latch_orig = prev ? prev : cur;
            } else {
                g_orb_latch_orig = (IMP)1;   /* looked once; nothing to wrap */
                lg("orblp: delegate has no -ORBTapGestureRecognizerDidLatch:; latch not logged");
            }
        }
    }
    ((void (*)(id, SEL, id, id))g_orb_lpbegan_orig)(self, cmd, touches, event);
}
static void hook_orb_cleanup(id self, SEL cmd) {
    lg("orblp: long-press gesture cleaned up");
    ((void (*)(id, SEL))g_orb_cleanup_orig)(self, cmd);
}
typedef struct { float x, y; } ngpt;
static IMP g_win_send_orig;
static void hook_win_send(id self, SEL cmd, id ev) {
    static int n;
    long ty = (long)((long (*)(id, SEL))p_msg)(ev, SELR("type"));
    if (ty != 3 && ++n <= 400) {
        id all = ((id (*)(id, SEL))p_msg)(ev, SELR("allTouches"));
        long cnt = all ? (long)((unsigned long (*)(id, SEL))p_msg)(all, SELR("count")) : -1;
        id t = all ? ((id (*)(id, SEL))p_msg)(all, SELR("anyObject")) : NULL;
        long ph = t ? (long)((long (*)(id, SEL))p_msg)(t, SELR("phase")) : -1;
        id grs = t ? ((id (*)(id, SEL))p_msg)(t, SELR("gestureRecognizers")) : NULL;
        long ng = grs ? (long)((unsigned long (*)(id, SEL))p_msg)(grs, SELR("count")) : -1;
        id tv = t ? ((id (*)(id, SEL))p_msg)(t, SELR("view")) : NULL;
        g_ln = 0; lb_s("[NGLR] orblp: UIWindow sendEvent win "); lb_s(p_className ? p_className(p_objGetClass(self)) : "?");
        lb_s(" type "); lb_d(ty); lb_s(" touches "); lb_d(cnt); lb_s(" phase "); lb_d(ph);
        lb_s(" view "); lb_s(tv && p_className ? p_className(p_objGetClass(tv)) : "nil"); lb_s(" grs "); lb_d(ng);
        if (t) {   /* where, and which recognizers are on the touch (state after the previous event) */
            ngpt lp = ((ngpt (*)(id, SEL, id))p_msg)(t, SELR("locationInView:"), NULL);
            lb_s(" at "); lb_d((long)lp.x); lb_s(","); lb_d((long)lp.y);
            for (long i = 0; i < ng && i < 8; i++) {
                id g = ((id (*)(id, SEL, unsigned long))p_msg)(grs, SELR("objectAtIndex:"), (unsigned long)i);
                lb_s(i ? " " : " |"); lb_s(p_className(p_objGetClass(g))); lb_s(":");
                lb_d((long)((long (*)(id, SEL))p_msg)(g, SELR("state")));
            }
        }
        lb_flush();
    }
    ((void (*)(id, SEL, id))g_win_send_orig)(self, cmd, ev);
}
/* touchroute (F-018): which window does UIKit pick for an injected touch? */
static IMP g_wwc_orig, g_hitctx_orig, g_addtouch_orig;
static void log_windows(void) {
    static int done; if (done++) return;
    id app = ((id (*)(id, SEL))p_msg)((id)p_getClass("UIApplication"), SELR("sharedApplication"));
    id ws = app ? ((id (*)(id, SEL))p_msg)(app, SELR("windows")) : NULL;
    long n = ws ? (long)((unsigned long (*)(id, SEL))p_msg)(ws, SELR("count")) : 0;
    for (long i = 0; i < n && i < 16; i++) {
        id w = ((id (*)(id, SEL, unsigned long))p_msg)(ws, SELR("objectAtIndex:"), (unsigned long)i);
        unsigned c = ((unsigned (*)(id, SEL))p_msg)(w, SELR("_contextId"));
        g_ln = 0; lb_s("[NGLR] touchroute: window "); lb_s(p_className(p_objGetClass(w))); lb_s(" contextId 0x"); lb_x(c);
        lb_s(" hidden "); lb_d((long)((signed char (*)(id, SEL))p_msg)(w, SELR("isHidden"))); lb_flush();
    }
    if (!n) lg("touchroute: UIApplication.windows is empty");
}
static id hook_wwc(id cls, SEL cmd, unsigned ctx) {
    id w = ((id (*)(id, SEL, unsigned))g_wwc_orig)(cls, cmd, ctx);
    static int n; if (++n <= 30) {
        g_ln = 0; lb_s("[NGLR] touchroute: +_windowWithContextId: 0x"); lb_x(ctx); lb_s(" -> ");
        lb_s(w ? p_className(p_objGetClass(w)) : "nil"); lb_flush();
        log_windows();
    }
    return w;
}
static unsigned hook_hitctx(id self, SEL cmd) {
    unsigned c = ((unsigned (*)(id, SEL))g_hitctx_orig)(self, cmd);
    static int n; if (++n <= 30) lgx("touchroute: _windowServerHitTestContextId = 0x", c);
    return c;
}
static void hook_addtouch(id self, SEL cmd, id t, signed char delayed) {
    static int n; if (++n <= 30) {
        id w = ((id (*)(id, SEL))p_msg)(t, SELR("window"));
        g_ln = 0; lb_s("[NGLR] touchroute: _addTouch window "); lb_s(w ? p_className(p_objGetClass(w)) : "nil");
        lb_s(" phase "); lb_d((long)((long (*)(id, SEL))p_msg)(t, SELR("phase"))); lb_flush();
    }
    ((void (*)(id, SEL, id, signed char))g_addtouch_orig)(self, cmd, t, delayed);
}
static IMP g_hittp_orig;
static void dump_all_windows(void) {
    id arr = ((id (*)(id, SEL, signed char, signed char))p_msg)((id)p_getClass("UIWindow"),
              SELR("allWindowsIncludingInternalWindows:onlyVisibleWindows:"), 1, 0);
    long n = arr ? (long)((unsigned long (*)(id, SEL))p_msg)(arr, SELR("count")) : 0;
    lgd("touchroute: all windows ", n);
    for (long i = 0; i < n && i < 16; i++) {
        id w = ((id (*)(id, SEL, unsigned long))p_msg)(arr, SELR("objectAtIndex:"), (unsigned long)i);
        g_ln = 0; lb_s("[NGLR] touchroute:   "); lb_s(p_className(p_objGetClass(w)));
        lb_s(" ctx 0x"); lb_x(((unsigned (*)(id, SEL))p_msg)(w, SELR("_contextId")));
        lb_s(" hidden "); lb_d((long)((signed char (*)(id, SEL))p_msg)(w, SELR("isHidden")));
        lb_s(" ignoresHit "); lb_d((long)((signed char (*)(id, SEL))p_msg)(w, SELR("_ignoresHitTest")));
        lb_s(" usesWSHit "); lb_d((long)((signed char (*)(id, SEL))p_msg)(w, SELR("_usesWindowServerHitTesting")));
        id sc = ((id (*)(id, SEL))p_msg)(w, SELR("screen"));
        lb_s(" screen "); lb_s(sc ? "yes" : "nil");
        id sn = ((id (*)(id, SEL))p_msg)(w, SELR("_scene"));
        lb_s(" scene "); lb_s(sn ? p_className(p_objGetClass(sn)) : "nil");
        lb_s(" alpha*100 "); lb_d((long)(((float (*)(id, SEL))p_msg)(w, SELR("alpha")) * 100)); lb_flush();
    }
}
static id hook_hittp(id cls, SEL cmd, ngpt pt, id ev, id wsw, id screen) {
    id w = ((id (*)(id, SEL, ngpt, id, id, id))g_hittp_orig)(cls, cmd, pt, ev, wsw, screen);
    static int n; if (++n <= 20) {
        g_ln = 0; lb_s("[NGLR] touchroute: +_hitTestToPoint x "); lb_d((long)pt.x); lb_s(" y "); lb_d((long)pt.y);
        lb_s(" wsWindow "); lb_s(wsw ? p_className(p_objGetClass(wsw)) : "nil");
        lb_s(" screen "); lb_s(screen ? "yes" : "nil");
        lb_s(" -> "); lb_s(w ? p_className(p_objGetClass(w)) : "nil"); lb_flush();
        if (n <= 2) dump_all_windows();
    }
    return w;
}
static IMP g_sethid_orig;
static unsigned (*p_bks_ctx)(void *);
static void hook_sethid(id self, SEL cmd, void *hev) {
    static int n;
    if (hev && p_bks_ctx && ++n <= 20) {
        unsigned c = p_bks_ctx(hev);
        g_ln = 0; lb_s("[NGLR] touchroute: touch HID event contextID 0x"); lb_x(c); lb_flush();
        if (n <= 2) {
            id all = ((id (*)(id, SEL))p_msg)((id)p_getClass("CAContext"), SELR("allContexts"));
            long k = all ? (long)((unsigned long (*)(id, SEL))p_msg)(all, SELR("count")) : 0;
            lgd("touchroute: Carousel CAContext count ", k);
            for (long i = 0; i < k && i < 16; i++) {
                id cx = ((id (*)(id, SEL, unsigned long))p_msg)(all, SELR("objectAtIndex:"), (unsigned long)i);
                g_ln = 0; lb_s("[NGLR] touchroute:   CAContext "); lb_s(p_className(p_objGetClass(cx)));
                lb_s(" contextId 0x"); lb_x(((unsigned (*)(id, SEL))p_msg)(cx, SELR("contextId")));
                lb_flush();
            }
            dump_all_windows();
        }
    }
    ((void (*)(id, SEL, void *))g_sethid_orig)(self, cmd, hev);
}
static IMP g_logo_new_orig, g_logo_inc_orig, g_logo_dec_orig, g_puiw_vis_orig;
static const char *desc(id o) {
    if (!o) return "nil";
    id d = ((id (*)(id, SEL))p_msg)(o, SELR("description"));
    const char *c = d ? ((const char *(*)(id, SEL))p_msg)(d, SELR("UTF8String")) : NULL;
    return c ? c : "?";
}
static id hook_logo_new(id self, SEL cmd, id name) {
    id h = ((id (*)(id, SEL, id))g_logo_new_orig)(self, cmd, name);
    static int n; if (++n <= 40) lgs("touchroute: logo newLogoHandle: ", desc(name));
    return h;
}
static void hook_logo_inc(id self, SEL cmd, id h) {
    static int n; if (++n <= 40) lgs("touchroute: logo handle +1 ", desc(h));
    ((void (*)(id, SEL, id))g_logo_inc_orig)(self, cmd, h);
}
static void hook_logo_dec(id self, SEL cmd, id h) {
    static int n; if (++n <= 40) lgs("touchroute: logo handle -1 ", desc(h));
    ((void (*)(id, SEL, id))g_logo_dec_orig)(self, cmd, h);
}
static void hook_puiw_vis(id self, SEL cmd, signed char v) {
    ((void (*)(id, SEL, signed char))g_puiw_vis_orig)(self, cmd, v);
    static int n; if (++n <= 40) {
        id cx = ((id (*)(id, SEL, id))p_msg)(self, SELR("valueForKey:"),
                 ((id (*)(id, SEL, const char *))p_msg)((id)p_getClass("NSString"), SELR("stringWithUTF8String:"), "_context"));
        g_ln = 0; lb_s("[NGLR] touchroute: PUIProgressWindow setVisible "); lb_d(v);
        lb_s(" contextId 0x"); lb_x(cx ? ((unsigned (*)(id, SEL))p_msg)(cx, SELR("contextId")) : 0); lb_flush();
        /* F-018: after the face is up, new progress windows keep appearing on top; who shows them? */
        if (v && n >= 4 && n <= 14) {
            typedef struct { const char *fname; void *fbase; const char *sname; void *saddr; } dlinfo_t;
            static int (*p_dladdr)(const void *, dlinfo_t *);
            if (!p_dladdr) p_dladdr = (int (*)(const void *, dlinfo_t *))dlsym(RTLD_DEFAULT, "dladdr");
            void **fp = (void **)__builtin_frame_address(0);
            for (int i = 0; i < 12 && fp && p_dladdr; i++) {
                void *ra = fp[1]; dlinfo_t di = {0};
                if (!ra) break;
                g_ln = 0; lb_s("[NGLR] touchroute:   progress caller "); lb_d(i); lb_s(" 0x"); lb_x((unsigned)(unsigned long)ra);
                if (p_dladdr(ra, &di) && di.sname) { lb_s(" "); lb_s(di.sname); lb_s("+0x"); lb_x((unsigned)((char *)ra - (char *)di.saddr)); }
                if (di.fname) { const char *b = di.fname; for (const char *q = b; *q; q++) if (*q == '/') b = q + 1; lb_s(" ("); lb_s(b); lb_s(")"); }
                lb_flush();
                void **nfp = (void **)fp[0];
                if (nfp <= fp) break;
                fp = nfp;
            }
        }
    }
}
static IMP g_gm_reload_orig, g_gm_apply_orig, g_gm_prep_orig, g_gm_load_orig;
static void hook_gm_reload(id self, SEL cmd, signed char a, signed char b) {
    lgd("touchroute: glance _reloadGlanceDefinitions... reset ", b);
    ((void (*)(id, SEL, signed char, signed char))g_gm_reload_orig)(self, cmd, a, b);
}
static void hook_gm_apply(id self, SEL cmd, id upd, id comp) {
    lgs("touchroute: glance _applyGlanceUpdate: ", desc(upd));
    ((void (*)(id, SEL, id, id))g_gm_apply_orig)(self, cmd, upd, comp);
}
static void hook_gm_prep(id self, SEL cmd, id g, id comp) {
    static int n; if (++n <= 30) lgs("touchroute: glance _prepareViewControllerForGlance: ", desc(g));
    ((void (*)(id, SEL, id, id))g_gm_prep_orig)(self, cmd, g, comp);
}
static id hook_gm_load(id self, SEL cmd) {
    id r = ((id (*)(id, SEL))g_gm_load_orig)(self, cmd);
    long n = r ? (long)((unsigned long (*)(id, SEL))p_msg)(r, SELR("count")) : -1;
    lgd("touchroute: glance _loadGlanceDefinitions count ", n);
    return r;
}
#define NGS_N 6
static const char *g_ngs_names[NGS_N] = { "loadSettings", "_fetchDefaultSettings", "_fetchWatchKitGlances",
    "didLoadGlanceDefinitions", "_hasSettings", "_filterGlanceDefinitionsByRestrictionsIntoArray:" };
static IMP g_ngs_orig[NGS_N];
#define NGS_HOOK0(i) static id hook_ngs##i(id self, SEL cmd, id a) { \
    static int n; int lg_on = ++n <= 6; \
    if (lg_on) { g_ln = 0; lb_s("[NGLR] touchroute: NGS enter "); lb_s(g_ngs_names[i]); lb_s(" main "); lb_d(p_pthread_main_np ? p_pthread_main_np() : -1); lb_flush(); } \
    id r = ((id (*)(id, SEL, id))g_ngs_orig[i])(self, cmd, a); \
    if (lg_on) { g_ln = 0; lb_s("[NGLR] touchroute: NGS leave "); lb_s(g_ngs_names[i]); lb_flush(); } \
    return r; }
NGS_HOOK0(0) NGS_HOOK0(1) NGS_HOOK0(2) NGS_HOOK0(3) NGS_HOOK0(4) NGS_HOOK0(5)
static IMP g_gm_settings_cb_orig;
static void hook_gm_settings_cb(id self, SEL cmd, id sm, id defs, signed char a, signed char b) {
    lgd("touchroute: glance settingsManager:reloadedGlanceDefinitions: count ",
        defs ? (long)((unsigned long (*)(id, SEL))p_msg)(defs, SELR("count")) : -1);
    ((void (*)(id, SEL, id, id, signed char, signed char))g_gm_settings_cb_orig)(self, cmd, sm, defs, a, b);
}
static IMP g_gvf_init_orig, g_gm_qa_orig;
static id hook_gvf_init(id self, SEL cmd, id paths) {
    lgs("touchroute: CSLGlanceViewControllerFactory initWithBundlePaths: enter ", desc(paths));
    id r = ((id (*)(id, SEL, id))g_gvf_init_orig)(self, cmd, paths);
    lg("touchroute: CSLGlanceViewControllerFactory initWithBundlePaths: leave");
    return r;
}
static void hook_gm_qa(id self, SEL cmd, id blk) {
    static int n; if (++n <= 10) lgd("touchroute: glance _queueAsync: #", n);
    ((void (*)(id, SEL, id))g_gm_qa_orig)(self, cmd, blk);
}
static IMP g_bl_orig, g_ble_orig, g_gvf_lc_orig;
static const char *bpath(id b) {
    id pth = ((id (*)(id, SEL))p_msg)(b, SELR("bundlePath"));
    const char *c = pth ? ((const char *(*)(id, SEL))p_msg)(pth, SELR("UTF8String")) : NULL;
    return c ? c : "?";
}
static signed char hook_bl(id self, SEL cmd) {
    const char *b = bpath(self); int on = has_sub(b, "Glance");
    if (on) lgs("touchroute: NSBundle load enter ", b);
    signed char r = ((signed char (*)(id, SEL))g_bl_orig)(self, cmd);
    if (on) lgs("touchroute: NSBundle load leave ", b);
    return r;
}
static signed char hook_ble(id self, SEL cmd, id *err) {
    const char *b = bpath(self); int on = has_sub(b, "Glance");
    if (on) lgs("touchroute: NSBundle loadAndReturnError enter ", b);
    signed char r = ((signed char (*)(id, SEL, id *))g_ble_orig)(self, cmd, err);
    if (on) lgs("touchroute: NSBundle loadAndReturnError leave ", b);
    return r;
}
static id hook_gvf_lc(id self, SEL cmd, id paths) {
    lg("touchroute: factory _loadClassesFromBundlePaths: enter");
    id r = ((id (*)(id, SEL, id))g_gvf_lc_orig)(self, cmd, paths);
    lg("touchroute: factory _loadClassesFromBundlePaths: leave");
    return r;
}
static void install_touchroute(void) {
    Class w = p_getClass("UIWindow"), te = p_getClass("UITouchesEvent");
    if (!w || !te) { lg("touchroute: UIKit classes missing"); return; }
    g_wwc_orig = p_replace(p_objGetClass((id)w), SELR("_windowWithContextId:"), (IMP)hook_wwc, "@12@0:4I8");
    g_hitctx_orig = p_replace(te, SELR("_windowServerHitTestContextId"), (IMP)hook_hitctx, "I8@0:4");
    g_addtouch_orig = p_replace(te, SELR("_addTouch:forDelayedDelivery:"), (IMP)hook_addtouch, "v13@0:4@8c12");
    g_hittp_orig = p_replace(p_objGetClass((id)w), SELR("_hitTestToPoint:forEvent:windowServerHitTestWindow:screen:"), (IMP)hook_hittp, "@28@0:4{CGPoint=ff}8@16@20@24");
    if (!g_hittp_orig) lg("touchroute: +_hitTestToPoint:... missing");
    RS(p_bks_ctx, "BKSHIDEventGetContextIDFromEvent");
    Class lm = p_getClass("CSLUILogoManager"), pw = p_getClass("PUIProgressWindow");
    if (lm) {
        g_logo_new_orig = p_replace(lm, SELR("newLogoHandle:"), (IMP)hook_logo_new, "@12@0:4@8");
        g_logo_inc_orig = p_replace(lm, SELR("logoHandleDidIncrementRefCount:"), (IMP)hook_logo_inc, "v12@0:4@8");
        g_logo_dec_orig = p_replace(lm, SELR("logoHandleDidDecrementRefCount:"), (IMP)hook_logo_dec, "v12@0:4@8");
    }
    Class gm = p_getClass("CSLGlanceManager");
    if (gm) {
        g_gm_reload_orig = p_replace(gm, SELR("_reloadGlanceDefinitionsIncludingSelectionCandidates:reset:"), (IMP)hook_gm_reload, "v16@0:4B8B12");
        g_gm_apply_orig = p_replace(gm, SELR("_applyGlanceUpdate:completion:"), (IMP)hook_gm_apply, "v16@0:4@8@?12");
        g_gm_prep_orig = p_replace(gm, SELR("_prepareViewControllerForGlance:completion:"), (IMP)hook_gm_prep, "v16@0:4@8@?12");
        g_gm_load_orig = p_replace(gm, SELR("_loadGlanceDefinitions"), (IMP)hook_gm_load, "@8@0:4");
    }
    Class ngs = p_getClass("NGSSettingsManager");
    if (ngs) {
        IMP hk[NGS_N] = { (IMP)hook_ngs0, (IMP)hook_ngs1, (IMP)hook_ngs2, (IMP)hook_ngs3, (IMP)hook_ngs4, (IMP)hook_ngs5 };
        const char *ty[NGS_N] = { "v8@0:4", "@8@0:4", "@8@0:4", "v8@0:4", "c8@0:4", "@12@0:4@8" };
        for (int i = 0; i < NGS_N; i++) g_ngs_orig[i] = p_replace(ngs, SELR(g_ngs_names[i]), hk[i], ty[i]);
    } else lg("touchroute: NGSSettingsManager class missing");
    Class gvf = p_getClass("CSLGlanceViewControllerFactory");
    Class nb = p_getClass("NSBundle");
    if (nb) { g_bl_orig = p_replace(nb, SELR("load"), (IMP)hook_bl, "c8@0:4"); g_ble_orig = p_replace(nb, SELR("loadAndReturnError:"), (IMP)hook_ble, "c12@0:4^@8"); }
    if (gvf) g_gvf_lc_orig = p_replace(gvf, SELR("_loadClassesFromBundlePaths:"), (IMP)hook_gvf_lc, "@12@0:4@8");
    if (gvf) g_gvf_init_orig = p_replace(gvf, SELR("initWithBundlePaths:"), (IMP)hook_gvf_init, "@12@0:4@8");
    if (gm) g_gm_qa_orig = p_replace(gm, SELR("_queueAsync:"), (IMP)hook_gm_qa, "v12@0:4@?8");
    if (gm) g_gm_settings_cb_orig = p_replace(gm, SELR("settingsManager:reloadedGlanceDefinitions:includingSelectionCandidates:reset:"), (IMP)hook_gm_settings_cb, "v24@0:4@8@12B16B20");
    if (pw) g_puiw_vis_orig = p_replace(pw, SELR("setVisible:"), (IMP)hook_puiw_vis, "v12@0:4c8");
    lg((g_logo_new_orig && g_puiw_vis_orig) ? "touchroute: logo/progress-window probes installed" : "touchroute: logo/progress-window probes incomplete");
    g_sethid_orig = p_replace(te, SELR("_setHIDEvent:"), (IMP)hook_sethid, "v12@0:4^v8");
    if (!p_bks_ctx || !g_sethid_orig) lg("touchroute: BKS context getter or _setHIDEvent: missing");
    lg((g_wwc_orig && g_hitctx_orig && g_addtouch_orig) ? "touchroute installed" : "touchroute: a method was missing");
}
static void install_orblp(int log) {
    Class app = p_getClass ? p_getClass("PUICApplication") : NULL;
    if (!app || !p_objGetClass || !p_replace) { if (log) lg("orblp: PUICApplication missing; NOT installed"); return; }
    IMP o = p_replace(p_objGetClass((id)app), SELR("supportsOrb"), (IMP)hook_supportsOrb, "c8@0:4");
    if (!log) return;
    g_orb_log = 1;
    lg(o ? "orblp installed: +[PUICApplication supportsOrb] -> NO (stock ORB long-press path)" : "orblp: +supportsOrb was missing; added anyway");
    Class orb = p_getClass("ORBTapGestureRecognizer");
    if (orb) {
        g_orb_lpbegan_orig = p_replace(orb, SELR("_updateLongPressForTouchesBegan:event:"), (IMP)hook_orb_lpbegan, "v16@0:4@8@12");
        g_orb_cleanup_orig = p_replace(orb, SELR("_cleanupLongPressGesture"), (IMP)hook_orb_cleanup, "v8@0:4");
        if (!p_className) RS(p_className, "class_getName");
        g_orb_tb_orig = p_replace(orb, SELR("touchesBegan:withEvent:"), (IMP)hook_orb_tb, "v16@0:4@8@12");
        g_orb_te_orig = p_replace(orb, SELR("touchesEnded:withEvent:"), (IMP)hook_orb_te, "v16@0:4@8@12");
        g_orb_tc_orig = p_replace(orb, SELR("touchesCancelled:withEvent:"), (IMP)hook_orb_tc, "v16@0:4@8@12");
        lg((g_orb_tb_orig && g_orb_lpbegan_orig) ? "orblp: ORB touch probes installed" : "orblp: ORB method missing; probes incomplete");
        Class w = p_getClass("UIWindow");
        if (w) g_win_send_orig = p_replace(w, SELR("sendEvent:"), (IMP)hook_win_send, "v12@0:4@8");
        install_touchroute();
    }
}

/* ---- uidump (flag 2097152): what can be tapped on the current screen, for the app crawler ----
 * In every injected app process (and Carousel), the main queue walks the key window every 0.75 s.
 * When the set of visible tappable elements changes and then holds still for one more tick, it
 * prints "[UID] screen ..." and one "[UID] e ..." line per element, in screen points:
 *   table/collection cells, enabled UIControls, views with a tap gesture recognizer.
 * Read-only: it sends only getters.  rebuild/22-app-crawl.py consumes the lines. */
typedef struct { float x, y, w, h; } ud_rect;
static const char *ud_bid = "?"; static char ud_tag[24] = "[UID] ";
static unsigned long ud_sig_prev, ud_sig_logged; static int ud_seq;
static Class ud_cls_cell, ud_cls_ccell, ud_cls_ctrl, ud_cls_label, ud_cls_tap, ud_cls_scroll;
static const char *(*ud_cn)(const void *);
static int ud_kind(id v, Class c) { return v && c && MSG(signed char, id, SEL, Class)(v, SELR("isKindOfClass:"), c); }
static const char *ud_str(id ns) { return ns ? MSG(const char *, id, SEL)(ns, SELR("UTF8String")) : NULL; }
static const char *ud_text(id v, int depth) {
    if (!v || depth > 5) return NULL;
    const char *t = ud_str(MSG(id, id, SEL)(v, SELR("accessibilityLabel")));
    if (t && *t) return t;
    if (ud_kind(v, ud_cls_label)) { t = ud_str(MSG(id, id, SEL)(v, SELR("text"))); if (t && *t) return t; }
    if (MSG(signed char, id, SEL, SEL)(v, SELR("respondsToSelector:"), SELR("currentTitle"))) { t = ud_str(MSG(id, id, SEL)(v, SELR("currentTitle"))); if (t && *t) return t; }
    id subs = MSG(id, id, SEL)(v, SELR("subviews")); unsigned long n = subs ? MSG(unsigned long, id, SEL)(subs, SELR("count")) : 0;
    for (unsigned long i = 0; i < n; i++) { t = ud_text(MSG(id, id, SEL, unsigned long)(subs, SELR("objectAtIndex:"), i), depth + 1); if (t) return t; }
    return NULL;
}
#define UD_MAX 48
static struct { const char *cls; const char *txt; ud_rect r; } ud_el[UD_MAX]; static int ud_n; static unsigned long ud_sig;
static struct { ud_rect r; float content, off; } ud_sc[6]; static int ud_ns;
static const char *ud_icon_bid(id v) {
    /* honeycomb icon -> bundle id: try the likely getters on the view, then on its model objects */
    static const char *direct[] = { "bundleIdentifier", "applicationBundleIdentifier", "bundleIdentifierForIcon", "applicationIdentifier", "applicationBundleID", "leafIdentifier", "identifier", "bundleID", "displayName", "accessibilityLabel", 0 };
    static const char *model[] = { "application", "icon", "appProxy", "applicationProxy", "app", "item", 0 };
    for (int i = 0; direct[i]; i++)
        if (MSG(signed char, id, SEL, SEL)(v, SELR("respondsToSelector:"), SELR(direct[i]))) {
            const char *t = ud_str(MSG(id, id, SEL)(v, SELR(direct[i]))); if (t && *t) return t; }
    {   /* CSLUIApplicationIconView has only -setIcon: (c3/c4): read its _icon ivar */
        void *(*giv)(void *, const char *) = (void *(*)(void *, const char *))dlsym(RTLD_DEFAULT, "class_getInstanceVariable");
        id (*gi)(id, void *) = (id (*)(id, void *))dlsym(RTLD_DEFAULT, "object_getIvar");
        void *iv = giv ? giv((void *)MSG(Class, id, SEL)(v, SELR("class")), "_icon") : 0;
        id m = (iv && gi) ? gi(v, iv) : 0;
        for (int k = 0; m && direct[k]; k++)
            if (MSG(signed char, id, SEL, SEL)(m, SELR("respondsToSelector:"), SELR(direct[k]))) {
                const char *t = ud_str(MSG(id, id, SEL)(m, SELR(direct[k]))); if (t && *t) return t; }
        static int mdumped;
        if (m && !mdumped) {
            mdumped = 1;
            void *(*cml2)(void *, unsigned int *) = (void *(*)(void *, unsigned int *))dlsym(RTLD_DEFAULT, "class_copyMethodList");
            SEL (*mgn)(void *) = (SEL (*)(void *))dlsym(RTLD_DEFAULT, "method_getName");
            const char *(*sgn)(SEL) = (const char *(*)(SEL))dlsym(RTLD_DEFAULT, "sel_getName");
            if (cml2 && mgn && sgn) {
                unsigned int n = 0; void **ms = (void **)cml2((void *)MSG(Class, id, SEL)(m, SELR("class")), &n);
                g_ln = 0; lb_s(ud_tag); lb_s("iconmodel "); lb_s(ud_cn ? ud_cn(MSG(const void *, id, SEL)(m, SELR("class"))) : "?");
                for (unsigned int i = 0; ms && i < n; i++) {
                    if (g_ln > 420) { lb_flush(); g_ln = 0; lb_s(ud_tag); lb_s("iconmodel+"); }
                    lb_s(" "); lb_s(sgn(mgn(ms[i]))); }
                lb_flush();
            }
        }
    }
    for (int i = 0; model[i]; i++)
        if (MSG(signed char, id, SEL, SEL)(v, SELR("respondsToSelector:"), SELR(model[i]))) {
            id m = MSG(id, id, SEL)(v, SELR(model[i]));
            for (int k = 0; m && direct[k]; k++)
                if (MSG(signed char, id, SEL, SEL)(m, SELR("respondsToSelector:"), SELR(direct[k]))) {
                    const char *t = ud_str(MSG(id, id, SEL)(m, SELR(direct[k]))); if (t && *t) return t; }
        }
    static int dumped;
    if (!dumped && MSG(signed char, id, SEL, SEL)(v, SELR("respondsToSelector:"), SELR("icon"))) {
        id m = MSG(id, id, SEL)(v, SELR("icon"));
        if (m) v = m;   /* list the icon model's methods: that is where the app identity lives */
    }
    if (!dumped) {   /* once: list the icon class's methods, so the right getter can be found */
        dumped = 1;
        unsigned int (*cml)(void *, unsigned int *) = 0; void *(*cml2)(void *, unsigned int *) = (void *(*)(void *, unsigned int *))dlsym(RTLD_DEFAULT, "class_copyMethodList");
        SEL (*mgn)(void *) = (SEL (*)(void *))dlsym(RTLD_DEFAULT, "method_getName");
        const char *(*sgn)(SEL) = (const char *(*)(SEL))dlsym(RTLD_DEFAULT, "sel_getName");
        (void)cml;
        if (cml2 && mgn && sgn) {
            unsigned int n = 0; void **ms = (void **)cml2((void *)MSG(Class, id, SEL)(v, SELR("class")), &n);
            g_ln = 0; lb_s(ud_tag); lb_s("iconmethods");
            for (unsigned int i = 0; ms && i < n; i++) {
                if (g_ln > 420) { lb_flush(); g_ln = 0; lb_s(ud_tag); lb_s("iconmethods+"); }
                lb_s(" "); lb_s(sgn(mgn(ms[i]))); }
            lb_flush();
        }
    }
    return NULL;
}
static void ud_add(id v, ud_rect r, const char *why) {
    if (ud_n >= UD_MAX) return;
    if (r.x + r.w <= 0 || r.y + r.h <= 0 || r.x >= 240 || r.y >= 432 || r.w < 4 || r.h < 4) return;
    ud_el[ud_n].cls = ud_cn ? ud_cn(MSG(const void *, id, SEL)(v, SELR("class"))) : why;
    ud_el[ud_n].txt = (why[0] == 'i' && why[1] == 'c') ? ud_icon_bid(v) : 0;
    if (!ud_el[ud_n].txt) ud_el[ud_n].txt = ud_text(v, 0);
    ud_el[ud_n].r = r; ud_n++;
    /* honeycomb icons jiggle and fisheye-scale all the time: hash their frames on a 16-point grid,
     * or the screen never counts as stable and is reported tens of seconds late (c3) */
    int q = (why[0] == 'i' && why[1] == 'c') ? 16 : 1;
    ud_sig = ud_sig * 31 + (unsigned long)((r.x / q) * 7 + (r.y / q) * 131 + (r.w / q) * 3 + r.h / q) + (unsigned long)ud_el[ud_n - 1].cls;
}
static void ud_walk(id v, id win, int depth) {
    if (!v || depth > 30 || ud_n >= UD_MAX) return;
    if (MSG(signed char, id, SEL)(v, SELR("isHidden"))) return;
    if (MSG(float, id, SEL)(v, SELR("alpha")) < 0.02f) return;
    ud_rect b = MSG(ud_rect, id, SEL)(v, SELR("bounds"));
    ud_rect r = MSG(ud_rect, id, SEL, ud_rect, id)(v, SELR("convertRect:toView:"), b, win);
    int take = 0;
    if (ud_kind(v, ud_cls_cell) || ud_kind(v, ud_cls_ccell)) take = 1;
    else if (ud_cn && has_sub(ud_cn(MSG(const void *, id, SEL)(v, SELR("class"))), "IconView")) take = 2;   /* honeycomb app icon */
    else if (ud_kind(v, ud_cls_ctrl) && MSG(signed char, id, SEL)(v, SELR("isEnabled"))) take = 1;
    else if (!ud_kind(v, ud_cls_scroll)) {
        id grs = MSG(id, id, SEL)(v, SELR("gestureRecognizers")); unsigned long n = grs ? MSG(unsigned long, id, SEL)(grs, SELR("count")) : 0;
        for (unsigned long i = 0; i < n; i++) if (ud_kind(MSG(id, id, SEL, unsigned long)(grs, SELR("objectAtIndex:"), i), ud_cls_tap)) take = 1;
    }
    if (take == 2) {
        /* F-027 tail: app icon images draw ~40 pt inside 58 pt icons.  Once the honeycomb has
         * settled, describe a few icons' subviews and images. */
        static int iconsub;
        if (ud_seq >= 2 && iconsub < 4 && r.w > 45 && r.w < 100) {
            iconsub++;
            id subs = MSG(id, id, SEL)(v, SELR("subviews")); unsigned long n = subs ? MSG(unsigned long, id, SEL)(subs, SELR("count")) : 0;
            ud_rect vb = MSG(ud_rect, id, SEL)(v, SELR("bounds"));
            g_ln = 0; lb_s(ud_tag); lb_s("iconsub "); lb_s(ud_cn ? ud_cn(MSG(const void *, id, SEL)(v, SELR("class"))) : "?");
            lb_s(" frame "); lb_d((long)r.w); lb_s(" bounds "); lb_d((long)vb.w); lb_s(" subviews "); lb_d((long)n); lb_flush();
            id ly = MSG(id, id, SEL)(v, SELR("layer"));
            static unsigned long (*cgw)(void *), (*cgh)(void *);
            if (!cgw) { cgw = (unsigned long (*)(void *))dlsym(RTLD_DEFAULT, "CGImageGetWidth"); cgh = (unsigned long (*)(void *))dlsym(RTLD_DEFAULT, "CGImageGetHeight"); }
            void *ct = ly ? (void *)MSG(id, id, SEL)(ly, SELR("contents")) : 0;
            g_ln = 0; lb_s(ud_tag); lb_s("iconsub   layer gravity "); lb_s(ly ? ud_str(MSG(id, id, SEL)(ly, SELR("contentsGravity"))) : "-");
            lb_s(" contentsScale*100 "); lb_d(ly ? (long)(MSG(float, id, SEL)(ly, SELR("contentsScale")) * 100) : -1);
            lb_s(" contents "); lb_d(ct && cgw ? (long)cgw(ct) : -1); lb_s("x"); lb_d(ct && cgh ? (long)cgh(ct) : -1);
            id sl = ly ? MSG(id, id, SEL)(ly, SELR("sublayers")) : 0; unsigned long nsl = sl ? MSG(unsigned long, id, SEL)(sl, SELR("count")) : 0;
            lb_s(" sublayers "); lb_d((long)nsl); lb_flush();
            if (ct && cgw) {
                static void *(*cdp)(void *), *(*cpc)(void *); static const unsigned char *(*cbp)(void *); static unsigned long (*bpr)(void *), (*bpp)(void *);
                if (!cdp) { cdp = dlsym(RTLD_DEFAULT, "CGImageGetDataProvider"); cpc = dlsym(RTLD_DEFAULT, "CGDataProviderCopyData");
                            cbp = dlsym(RTLD_DEFAULT, "CFDataGetBytePtr"); bpr = dlsym(RTLD_DEFAULT, "CGImageGetBytesPerRow"); bpp = dlsym(RTLD_DEFAULT, "CGImageGetBitsPerPixel"); }
                void *dat = cdp && cpc ? cpc(cdp(ct)) : 0; const unsigned char *px = dat && cbp ? cbp(dat) : 0;
                long w = (long)cgw(ct), h = (long)cgh(ct), rb = (long)bpr(ct), bp = (long)bpp(ct) / 8, x0 = w, x1 = -1, y0 = h, y1 = -1;
                for (long y = 0; px && bp == 4 && y < h; y++) for (long x = 0; x < w; x++) {
                    const unsigned char *q = px + y * rb + x * 4;
                    if (q[0] | q[1] | q[2] | q[3]) { if (x < x0) x0 = x; if (x > x1) x1 = x; if (y < y0) y0 = y; if (y > y1) y1 = y; } }
                g_ln = 0; lb_s(ud_tag); lb_s("iconsub   contents opaque bbox x "); lb_d(x0); lb_s(".."); lb_d(x1); lb_s(" y "); lb_d(y0); lb_s(".."); lb_d(y1);
                lb_s(" bpp "); lb_d(bp * 8); lb_flush();
                static void (*cfr)(void *); if (!cfr) cfr = dlsym(RTLD_DEFAULT, "CFRelease"); if (dat && cfr) cfr(dat);
            }
            for (unsigned long i = 0; i < nsl && i < 4; i++) {
                id l2 = MSG(id, id, SEL, unsigned long)(sl, SELR("objectAtIndex:"), i);
                ud_rect lb2 = MSG(ud_rect, id, SEL)(l2, SELR("bounds")); void *c2 = (void *)MSG(id, id, SEL)(l2, SELR("contents"));
                g_ln = 0; lb_s(ud_tag); lb_s("iconsub     sublayer "); lb_s(ud_cn ? ud_cn(MSG(const void *, id, SEL)(l2, SELR("class"))) : "?");
                lb_s(" bounds "); lb_d((long)lb2.w); lb_s(" gravity "); lb_s(ud_str(MSG(id, id, SEL)(l2, SELR("contentsGravity"))));
                lb_s(" scale*100 "); lb_d((long)(MSG(float, id, SEL)(l2, SELR("contentsScale")) * 100));
                lb_s(" contents "); lb_d(c2 && cgw ? (long)cgw(c2) : -1); lb_flush();
            }
            for (unsigned long i = 0; i < n && i < 6; i++) {
                id sv = MSG(id, id, SEL, unsigned long)(subs, SELR("objectAtIndex:"), i);
                ud_rect sb = MSG(ud_rect, id, SEL)(sv, SELR("bounds"));
                ud_rect sr = MSG(ud_rect, id, SEL, ud_rect, id)(sv, SELR("convertRect:toView:"), sb, win);
                g_ln = 0; lb_s(ud_tag); lb_s("iconsub   "); lb_s(ud_cn ? ud_cn(MSG(const void *, id, SEL)(sv, SELR("class"))) : "?");
                lb_s(" bounds "); lb_d((long)sb.w); lb_s(" onscreen "); lb_d((long)sr.w);
                if (MSG(signed char, id, SEL, SEL)(sv, SELR("respondsToSelector:"), SELR("image"))) {
                    id img = MSG(id, id, SEL)(sv, SELR("image"));
                    typedef struct { float w, h; } ud_size;
                    if (img) { ud_size z = MSG(ud_size, id, SEL)(img, SELR("size")); float sc = MSG(float, id, SEL)(img, SELR("scale"));
                        lb_s(" image "); lb_d((long)z.w); lb_s("pt@"); lb_d((long)sc); lb_s("x"); }
                    lb_s(" contentMode "); lb_d(MSG(long, id, SEL)(sv, SELR("contentMode")));
                }
                lb_flush();
            }
        }
        ud_add(v, r, "icon"); return;
    }
    if (take && MSG(signed char, id, SEL)(v, SELR("isUserInteractionEnabled"))) { ud_add(v, r, "view"); if (ud_kind(v, ud_cls_cell) || ud_kind(v, ud_cls_ctrl)) return; }
    if (ud_kind(v, ud_cls_scroll) && ud_ns < 6) {   /* scrollable content beyond the screen */
        typedef struct { float w, h; } ud_size; ud_size cs = MSG(ud_size, id, SEL)(v, SELR("contentSize"));
        typedef struct { float x, y; } ud_pt; ud_pt off = MSG(ud_pt, id, SEL)(v, SELR("contentOffset"));
        if (cs.h > b.h + 2) { ud_sc[ud_ns].r = r; ud_sc[ud_ns].content = cs.h; ud_sc[ud_ns].off = off.y; ud_ns++; ud_sig = ud_sig * 31 + (unsigned long)(off.y * 3) + 7; }
    }
    id subs = MSG(id, id, SEL)(v, SELR("subviews")); unsigned long n = subs ? MSG(unsigned long, id, SEL)(subs, SELR("count")) : 0;
    for (unsigned long i = 0; i < n; i++) ud_walk(MSG(id, id, SEL, unsigned long)(subs, SELR("objectAtIndex:"), i), win, depth + 1);
}
static const char *ud_topvc(id win) {
    id vc = MSG(id, id, SEL)(win, SELR("rootViewController"));
    for (int i = 0; vc && i < 8; i++) {
        id p = MSG(id, id, SEL)(vc, SELR("presentedViewController"));
        if (p) { vc = p; continue; }
        if (MSG(signed char, id, SEL, SEL)(vc, SELR("respondsToSelector:"), SELR("topViewController"))) { id t = MSG(id, id, SEL)(vc, SELR("topViewController")); if (t && t != vc) { vc = t; continue; } }
        if (MSG(signed char, id, SEL, SEL)(vc, SELR("respondsToSelector:"), SELR("currentPageController"))) { id t = MSG(id, id, SEL)(vc, SELR("currentPageController")); if (t && t != vc) { vc = t; continue; } }
        break;
    }
    return vc && ud_cn ? ud_cn(MSG(const void *, id, SEL)(vc, SELR("class"))) : "-";
}
static void ud_tick(void *ctx) {
    id app = MSG(id, id, SEL)((id)p_getClass("UIApplication"), SELR("sharedApplication"));
    id win = app ? MSG(id, id, SEL)(app, SELR("keyWindow")) : 0;
    ud_n = 0; ud_ns = 0; ud_sig = 17;
    if (win) ud_walk(win, NULL, 0);
    if (win && ud_sig == ud_sig_prev && ud_sig != ud_sig_logged) {
        ud_sig_logged = ud_sig; ud_seq++;
        g_ln = 0; lb_s(ud_tag); lb_s("screen "); lb_d(ud_seq); lb_s(" app="); lb_s(ud_bid); lb_s(" vc="); lb_s(ud_topvc(win)); lb_s(" n="); lb_d(ud_n); lb_flush();
        for (int i = 0; i < ud_n; i++) {
            g_ln = 0; lb_s(ud_tag); lb_s("e "); lb_d(i); lb_s(" "); lb_d((long)ud_el[i].r.x); lb_s(" "); lb_d((long)ud_el[i].r.y); lb_s(" ");
            lb_d((long)ud_el[i].r.w); lb_s(" "); lb_d((long)ud_el[i].r.h); lb_s(" "); lb_s(ud_el[i].cls); lb_s(" |"); lb_s(ud_el[i].txt ? ud_el[i].txt : ""); lb_flush();
        }
        for (int i = 0; i < ud_ns; i++) {
            g_ln = 0; lb_s(ud_tag); lb_s("scroll "); lb_d((long)ud_sc[i].r.x); lb_s(" "); lb_d((long)ud_sc[i].r.y); lb_s(" "); lb_d((long)ud_sc[i].r.w); lb_s(" ");
            lb_d((long)ud_sc[i].r.h); lb_s(" content "); lb_d((long)ud_sc[i].content); lb_s(" offset "); lb_d((long)ud_sc[i].off); lb_flush();
        }
        g_ln = 0; lb_s(ud_tag); lb_s("end "); lb_d(ud_seq); lb_flush();
    }
    ud_sig_prev = ud_sig;
    void (*daf)(unsigned long long, void *, void *, void (*)(void *)) = (void (*)(unsigned long long, void *, void *, void (*)(void *)))dlsym(RTLD_DEFAULT, "dispatch_after_f");
    unsigned long long (*dtime)(unsigned long long, long long) = (unsigned long long (*)(unsigned long long, long long))dlsym(RTLD_DEFAULT, "dispatch_time");
    void *mq = dlsym(RTLD_DEFAULT, "_dispatch_main_q");
    if (daf && dtime && mq) daf(dtime(0, 750000000LL), mq, ctx, ud_tick);
}
static void install_uidump(void) {
    RS(p_msg, "objc_msgSend"); RS(p_getClass, "objc_getClass"); RS(p_sel, "sel_registerName");
    ud_cn = (const char *(*)(const void *))dlsym(RTLD_DEFAULT, "class_getName");
    if (g_con < 0) g_con = p_open("/dev/console", 1, 0);
    ud_cls_cell = p_getClass("UITableViewCell"); ud_cls_ccell = p_getClass("UICollectionViewCell"); ud_cls_ctrl = p_getClass("UIControl");
    ud_cls_label = p_getClass("UILabel"); ud_cls_tap = p_getClass("UITapGestureRecognizer"); ud_cls_scroll = p_getClass("UIScrollView");
    id mb = MSG(id, id, SEL)((id)p_getClass("NSBundle"), SELR("mainBundle")); const char *b = mb ? ud_str(MSG(id, id, SEL)(mb, SELR("bundleIdentifier"))) : NULL;
    if (b) ud_bid = b;
    { int (*gp)(void) = (int (*)(void))dlsym(RTLD_DEFAULT, "getpid"); int pid = gp ? gp() : 0; char t[24]; int n = 0, d = 1;
      const char *h = "[UID:"; while (*h) t[n++] = *h++;
      while (d * 10 <= pid) d *= 10;
      for (; d; d /= 10) t[n++] = (char)('0' + (pid / d) % 10);
      t[n++] = ']'; t[n++] = ' '; t[n] = 0; for (int i = 0; i <= n; i++) ud_tag[i] = t[i]; }
    void (*daf)(unsigned long long, void *, void *, void (*)(void *)) = (void (*)(unsigned long long, void *, void *, void (*)(void *)))dlsym(RTLD_DEFAULT, "dispatch_after_f");
    unsigned long long (*dtime)(unsigned long long, long long) = (unsigned long long (*)(unsigned long long, long long))dlsym(RTLD_DEFAULT, "dispatch_time");
    void *mq = dlsym(RTLD_DEFAULT, "_dispatch_main_q");
    if (daf && dtime && mq && ud_cls_ctrl) { daf(dtime(0, 3000000000LL), mq, NULL, ud_tick); g_ln = 0; lb_s(ud_tag); lb_s("armed app="); lb_s(ud_bid); lb_flush(); }
}

/* ---- calendar import (D-012): inside NanoCalendar, which already holds the calendar
 * write entitlement (com.apple.private.calendar.watchos-mutable-database) and the
 * Calendar TCC grant.  Each /var/mobile/Media/n31_import/*.ics is imported with Apple's own
 * -[EKEventStore importICSData:intoCalendar:options:] into a local calendar named "iPod"
 * (created once), then renamed to *.ics.imported so a later launch does not import it again.
 * No SQLite is written by hand. */
static id ics_ns(const char *s) { return MSG(id, id, SEL, const char *)((id)p_getClass("NSString"), SELR("stringWithUTF8String:"), s); }
static void ics_log(const char *a, const char *b, long n) {
    g_ln = 0; lb_s("[ICS] "); lb_s(a); if (b) { lb_s(" "); lb_s(b); } if (n != -999) { lb_s(" "); lb_d(n); } lb_flush();
}
static id ics_calendar(id store) {
    id cals = MSG(id, id, SEL, long)(store, SELR("calendarsForEntityType:"), 0);
    long n = cals ? MSG(long, id, SEL)(cals, SELR("count")) : 0;
    for (long i = 0; i < n; i++) {
        id c = MSG(id, id, SEL, long)(cals, SELR("objectAtIndex:"), i);
        const char *t = ud_str(MSG(id, id, SEL)(c, SELR("title")));
        if (t && streq(t, "iPod")) return c;
    }
    id src = MSG(id, id, SEL)(store, SELR("localSource"));
    if (!src) {
        id srcs = MSG(id, id, SEL)(store, SELR("sources")); long m = srcs ? MSG(long, id, SEL)(srcs, SELR("count")) : 0;
        for (long i = 0; i < m && !src; i++) {
            id s = MSG(id, id, SEL, long)(srcs, SELR("objectAtIndex:"), i);
            if (MSG(long, id, SEL)(s, SELR("sourceType")) == 0) src = s;
        }
        ics_log("sources", 0, m);
    }
    if (!src) {
        /* A standalone watch has no source at all: its sources come from the iPhone's pairing sync.
         * Create the local one with EventKit's own +[EKSource sourceWithEventStore:] and
         * -[EKEventStore saveSource:error:]; type 0 is EKSourceTypeLocal (D-013). */
        Class sc = p_getClass("EKSource");
        id ns = sc ? MSG(id, id, SEL, id)((id)sc, SELR("sourceWithEventStore:"), store) : 0;
        if (ns) {
            MSG(void, id, SEL, id)(ns, SELR("setTitle:"), ics_ns("On My iPod"));
            id po = MSG(signed char, id, SEL, SEL)(ns, SELR("respondsToSelector:"), SELR("persistentObject")) ? MSG(id, id, SEL)(ns, SELR("persistentObject")) : 0;
            if (po && MSG(signed char, id, SEL, SEL)(po, SELR("respondsToSelector:"), SELR("setSourceType:"))) MSG(void, id, SEL, long)(po, SELR("setSourceType:"), 0);
            if (po && MSG(signed char, id, SEL, SEL)(po, SELR("respondsToSelector:"), SELR("setEnabled:"))) MSG(void, id, SEL, signed char)(po, SELR("setEnabled:"), 1);
            id err = 0;
            signed char ok = MSG(signed char, id, SEL, id, id *)(store, SELR("saveSource:error:"), ns, &err);
            ics_log("created local source, ok", 0, ok);
            if (!ok && err) ics_log("error", ud_str(MSG(id, id, SEL)(err, SELR("description"))), -999);
            if (ok) {
                src = ns;
                ics_log("source type now", 0, MSG(long, id, SEL)(ns, SELR("sourceType")));
            }
        } else ics_log("EKSource sourceWithEventStore: failed", 0, -999);
    }
    if (!src) { ics_log("no local source; using the default calendar", 0, -999); return MSG(id, id, SEL)(store, SELR("defaultCalendarForNewEvents")); }
    id c = MSG(id, id, SEL, long, id)((id)p_getClass("EKCalendar"), SELR("calendarForEntityType:eventStore:"), 0, store);
    MSG(void, id, SEL, id)(c, SELR("setTitle:"), ics_ns("iPod"));
    MSG(void, id, SEL, id)(c, SELR("setSource:"), src);
    id err = 0;
    signed char ok = MSG(signed char, id, SEL, id, signed char, id *)(store, SELR("saveCalendar:commit:error:"), c, 1, &err);
    ics_log("created calendar iPod, ok", 0, ok);
    if (!ok && err) ics_log("error", ud_str(MSG(id, id, SEL)(err, SELR("description"))), -999);
    return ok ? c : MSG(id, id, SEL)(store, SELR("defaultCalendarForNewEvents"));
}
static void ics_run(void *ctx) {
    (void)ctx;
    static const char *dir = "/var/mobile/Media/n31_import";
    id fm = MSG(id, id, SEL)((id)p_getClass("NSFileManager"), SELR("defaultManager"));
    id names = MSG(id, id, SEL, id, id *)(fm, SELR("contentsOfDirectoryAtPath:error:"), ics_ns(dir), 0);
    long n = names ? MSG(long, id, SEL)(names, SELR("count")) : 0;
    long todo = 0;
    for (long i = 0; i < n; i++) { const char *f = ud_str(MSG(id, id, SEL, long)(names, SELR("objectAtIndex:"), i)); long l = 0; while (f && f[l]) l++;
        if (l > 4 && streq(f + l - 4, ".ics")) todo++; }
    if (!todo) return;
    {   /* diagnostics (ci3: XPC error 4099 and no Calendar.sqlitedb): is calaccessd there and registered? */
        int (*acc)(const char *, int) = (int (*)(const char *, int))dlsym(RTLD_DEFAULT, "access");
        int (*blu)(unsigned, const char *, unsigned *) = (int (*)(unsigned, const char *, unsigned *))dlsym(RTLD_DEFAULT, "bootstrap_look_up");
        unsigned *bp = (unsigned *)dlsym(RTLD_DEFAULT, "bootstrap_port");
        ics_log("calaccessd binary access", 0, acc ? acc("/System/Library/PrivateFrameworks/CalendarDaemon.framework/Support/calaccessd", 1) : -2);
        static const char *svc[] = { "com.apple.calaccessd", "com.apple.calaccessd.xpc", "com.apple.tccd", 0 };
        for (int i = 0; svc[i]; i++) { unsigned port = 0; ics_log("bootstrap_look_up", svc[i], (blu && bp) ? blu(*bp, svc[i], &port) : -2); }
    }
    Class cs = p_getClass("EKEventStore");
    if (!cs) { ics_log("EKEventStore missing", 0, -999); return; }
    id store = MSG(id, id, SEL)(MSG(id, id, SEL)((id)cs, SELR("alloc")), SELR("init"));
    ics_log("authorization status (3 = authorized)", 0, MSG(long, id, SEL, long)((id)cs, SELR("authorizationStatusForEntityType:"), 0));
    id cal = ics_calendar(store);
    if (!cal) { ics_log("no calendar to import into", 0, -999); return; }
    for (long i = 0; i < n; i++) {
        id nm = MSG(id, id, SEL, long)(names, SELR("objectAtIndex:"), i);
        const char *f = ud_str(nm); long l = 0; while (f && f[l]) l++;
        if (!(l > 4 && streq(f + l - 4, ".ics"))) continue;
        id path = MSG(id, id, SEL, id)(ics_ns(dir), SELR("stringByAppendingPathComponent:"), nm);
        id data = MSG(id, id, SEL, id)((id)p_getClass("NSData"), SELR("dataWithContentsOfFile:"), path);
        if (!data) { ics_log("unreadable", f, -999); continue; }
        id res = MSG(id, id, SEL, id, id, unsigned long)(store, SELR("importICSData:intoCalendar:options:"), data, cal, 0);
        long cnt = (res && MSG(signed char, id, SEL, SEL)(res, SELR("respondsToSelector:"), SELR("count"))) ? MSG(long, id, SEL)(res, SELR("count")) : -1;
        ics_log("imported", f, cnt);
        id done = MSG(id, id, SEL, id)(path, SELR("stringByAppendingString:"), ics_ns(".imported"));
        MSG(signed char, id, SEL, id, id, id *)(fm, SELR("moveItemAtPath:toPath:error:"), path, done, 0);
    }
}
static void install_icsimport(void) {
    if (g_con < 0) g_con = p_open("/dev/console", 1, 0);
    void (*daf)(unsigned long long, void *, void *, void (*)(void *)) = (void (*)(unsigned long long, void *, void *, void (*)(void *)))dlsym(RTLD_DEFAULT, "dispatch_after_f");
    unsigned long long (*dtime)(unsigned long long, long long) = (unsigned long long (*)(unsigned long long, long long))dlsym(RTLD_DEFAULT, "dispatch_time");
    void *mq = dlsym(RTLD_DEFAULT, "_dispatch_main_q");
    if (daf && dtime && mq) daf(dtime(0, 3000000000LL), mq, NULL, ics_run);
}

/* ---- hexpack (flag 16777216): a compact honeycomb with no holes.
 * Carousel lays icons out from DefaultIconPositions.plist ({bundle id: [q, r]}, axial hex
 * coordinates, the clock at [0, 0]), which is drawn for a full watch.  Apps this image does not
 * install (Maps, Messages, Mail, Phone, Remote, Passbook, Weather) leave holes, and the first
 * layout is saved as IconPositions and reused.  After -[CSLIconPositionsStore loadPositions] and
 * -loadDefaultPositions, keep only installed apps, order them by (ring, angle) to keep Apple's
 * relative order, give them the cells of a spiral from the centre in the same order, and build
 * the graph with Carousel's own -[CSLHexAppGraph initFromPropertyList:]. */
static double (*hp_atan2)(double, double);
static int hp_ring(int q, int r) { int a = q < 0 ? -q : q, b = r < 0 ? -r : r, c = q + r < 0 ? -(q + r) : q + r; return a > b ? (a > c ? a : c) : (b > c ? b : c); }
static double hp_angle(int q, int r) { double x = q + r * 0.5, y = r * 0.8660254; double a = hp_atan2 ? hp_atan2(y, x) : 0; return a < 0 ? a + 6.2831853 : a; }
static int hp_installed(id bid) {
    const char *b = ud_str(bid);
    if (b && streq(b, "com.apple.carousel.clock")) return 1;
    Class lp = p_getClass("LSApplicationProxy");
    id px = lp ? MSG(id, id, SEL, id)((id)lp, SELR("applicationProxyForIdentifier:"), bid) : 0;
    if (!px) return 0;
    id st = MSG(signed char, id, SEL, SEL)(px, SELR("respondsToSelector:"), SELR("appState")) ? MSG(id, id, SEL)(px, SELR("appState")) : 0;
    if (st && MSG(signed char, id, SEL, SEL)(st, SELR("respondsToSelector:"), SELR("isInstalled"))) return MSG(signed char, id, SEL)(st, SELR("isInstalled")) ? 1 : 0;
    return MSG(id, id, SEL)(px, SELR("bundleURL")) ? 1 : 0;
}
static id hp_num(int v) { return MSG(id, id, SEL, int)((id)p_getClass("NSNumber"), SELR("numberWithInt:"), v); }
static id hp_pack(id g, const char *who) {
    if (!g || !MSG(signed char, id, SEL, SEL)(g, SELR("respondsToSelector:"), SELR("archiveToPropertyList"))) return g;
    id pl = MSG(id, id, SEL)(g, SELR("archiveToPropertyList"));
    if (!pl || !MSG(signed char, id, SEL, Class)(pl, SELR("isKindOfClass:"), p_getClass("NSDictionary"))) {
        g_ln = 0; lb_s("[NGLR] hexpack: "); lb_s(who); lb_s(" property list is not a dictionary: "); lb_s(ud_str(MSG(id, id, SEL)(pl, SELR("description")))); lb_flush();
        return g;
    }
    enum { HPMAX = 64 };
    static struct { id bid; int q, r, ring; double ang; } el[HPMAX];
    int n = 0, dropped = 0;
    id keys = MSG(id, id, SEL)(pl, SELR("allKeys"));
    long kc = MSG(long, id, SEL)(keys, SELR("count"));
    for (long i = 0; i < kc && n < HPMAX; i++) {
        id k = MSG(id, id, SEL, long)(keys, SELR("objectAtIndex:"), i);
        id v = MSG(id, id, SEL, id)(pl, SELR("objectForKey:"), k);
        if (!v || !MSG(signed char, id, SEL, Class)(v, SELR("isKindOfClass:"), p_getClass("NSArray")) || MSG(long, id, SEL)(v, SELR("count")) < 2) return g;   /* unknown format: leave it */
        if (!hp_installed(k)) { dropped++; continue; }
        int q = MSG(int, id, SEL)(MSG(id, id, SEL, long)(v, SELR("objectAtIndex:"), 0), SELR("intValue"));
        int r = MSG(int, id, SEL)(MSG(id, id, SEL, long)(v, SELR("objectAtIndex:"), 1), SELR("intValue"));
        el[n].bid = k; el[n].q = q; el[n].r = r; el[n].ring = hp_ring(q, r); el[n].ang = hp_angle(q, r); n++;
    }
    /* order the apps, and separately the cells of a spiral, by (ring, angle); the clock stays at the centre */
    for (int i = 1; i < n; i++) for (int j = i; j > 0 && (el[j].ring < el[j-1].ring || (el[j].ring == el[j-1].ring && el[j].ang < el[j-1].ang)); j--) {
        __typeof__(el[0]) t = el[j]; el[j] = el[j-1]; el[j-1] = t; }
    static int cq[HPMAX], cr[HPMAX]; static double ca[HPMAX]; static int cring[HPMAX]; int nc = 0;
    static const int dq[6] = { 1, 1, 0, -1, -1, 0 }, dr[6] = { 0, -1, -1, 0, 1, 1 };
    cq[nc] = 0; cr[nc] = 0; cring[nc] = 0; ca[nc] = 0; nc++;
    for (int k = 1; nc < n && k < 6; k++) {
        int q = -k, r = k;   /* dir 4 times k */
        int start = nc;
        for (int d = 0; d < 6; d++) for (int j = 0; j < k; j++) {
            if (nc < HPMAX) { cq[nc] = q; cr[nc] = r; cring[nc] = k; ca[nc] = hp_angle(q, r); nc++; }
            q += dq[d]; r += dr[d];
        }
        for (int i = start + 1; i < nc; i++) for (int j = i; j > start && ca[j] < ca[j-1]; j--) {
            int t = cq[j]; cq[j] = cq[j-1]; cq[j-1] = t; t = cr[j]; cr[j] = cr[j-1]; cr[j-1] = t;
            double u = ca[j]; ca[j] = ca[j-1]; ca[j-1] = u; }
    }
    /* a partly filled last ring takes its first cells in angle order: no holes inside the honeycomb */
    int moved = 0;
    id out = MSG(id, id, SEL)((id)p_getClass("NSMutableDictionary"), SELR("dictionary"));
    for (int i = 0; i < n && i < nc; i++) {
        id pos[2] = { hp_num(cq[i]), hp_num(cr[i]) };
        id arr = MSG(id, id, SEL, id *, unsigned long)((id)p_getClass("NSArray"), SELR("arrayWithObjects:count:"), pos, 2);
        MSG(void, id, SEL, id, id)(out, SELR("setObject:forKey:"), arr, el[i].bid);
        if (cq[i] != el[i].q || cr[i] != el[i].r) moved++;
        g_ln = 0; lb_s("[NGLR] hexpack: at "); lb_s(ud_str(el[i].bid)); lb_s(" "); lb_d(cq[i]); lb_s(" "); lb_d(cr[i]); lb_flush();
    }
    g_ln = 0; lb_s("[NGLR] hexpack: "); lb_s(who); lb_s(" apps "); lb_d(n); lb_s(" not installed "); lb_d(dropped); lb_s(" moved "); lb_d(moved); lb_flush();
    if (!moved && !dropped) return g;
    Class gc = p_getClass("CSLHexAppGraph");
    id ng = gc ? MSG(id, id, SEL, id)(MSG(id, id, SEL)((id)gc, SELR("alloc")), SELR("initFromPropertyList:"), out) : 0;
    return ng ? ng : g;
}
static id (*orig_hp_load)(id, SEL), (*orig_hp_def)(id, SEL);
static id hook_hp_load(id self, SEL c) { return hp_pack(orig_hp_load(self, c), "saved"); }
static id hook_hp_def(id self, SEL c) { return hp_pack(orig_hp_def(self, c), "default"); }

/* ---- crownlog (flag 134217728): CROWN-SUBSTITUTE 4a.  Count crown events reaching PepperUICore's
 * sequencer and log what it reads from each: -_puic_isCrownEvent and -_puic_percentRotationDelta. */
static IMP g_crown_upd_o; static int g_crown_n;
static void hook_crown_upd(id self, SEL cmd, id ev) {
    int n = ++g_crown_n;
    if (n <= 40) {
        long isc = ev ? (long)MSG(signed char, id, SEL)(ev, SELR("_puic_isCrownEvent")) : -1;
        double dd = ev ? MSG(double, id, SEL)(ev, SELR("_puic_percentRotationDelta")) : 0;
        float df = ev ? MSG(float, id, SEL)(ev, SELR("_puic_percentRotationDelta")) : 0;
        g_ln = 0; lb_s("[NGLR] crownlog #"); lb_d(n); lb_s(" seq "); lb_x((unsigned long)self); lb_s(" isCrown "); lb_d(isc);
        lb_s(" delta*1000 f "); lb_d((long)(df * 1000)); lb_s(" d "); lb_d((long)(dd * 1000));
        id dl = MSG(id, id, SEL)(self, SELR("delegate"));
        lb_s(" delegate "); lb_s(dl ? ud_str(MSG(id, id, SEL)(MSG(id, id, SEL)(dl, SELR("class")), SELR("description"))) : "nil");
        id app = MSG(id, id, SEL)((id)p_getClass("UIApplication"), SELR("sharedApplication"));
        id kw = app ? MSG(id, id, SEL)(app, SELR("keyWindow")) : 0; id fr = kw ? MSG(id, id, SEL)(kw, SELR("firstResponder")) : 0;
        lb_s(" keyWindow "); lb_s(kw ? ud_str(MSG(id, id, SEL)(MSG(id, id, SEL)(kw, SELR("class")), SELR("description"))) : "nil");
        lb_s(" firstResponder "); lb_s(fr ? ud_str(MSG(id, id, SEL)(MSG(id, id, SEL)(fr, SELR("class")), SELR("description"))) : "nil"); lb_flush();
    }
    ((void (*)(id, SEL, id))g_crown_upd_o)(self, cmd, ev);
}
static IMP g_fv_wheel_o;
static void hook_fv_wheel(id self, SEL cmd, id ev) {
    static int n; if (++n <= 20) { g_ln = 0; lb_s("[NGLR] crownlog NTKFaceView _wheelChangedWithEvent: #"); lb_d(n); lb_s(" "); lb_s(ud_str(MSG(id, id, SEL)(MSG(id, id, SEL)(self, SELR("class")), SELR("description"))));
        const unsigned char *iv = (const unsigned char *)self;
        lb_s(" iv101 "); lb_d(iv[0x101]); lb_s(" iv102 "); lb_d(iv[0x102]); lb_s(" iv158 "); lb_d(iv[0x158]);
        lb_s(" canStartTimeScrubbing "); lb_d((long)MSG(signed char, id, SEL)(self, SELR("_canStartTimeScrubbing")));
        id tv = MSG(signed char, id, SEL, SEL)(self, SELR("respondsToSelector:"), SELR("timeView")) ? MSG(id, id, SEL)(self, SELR("timeView")) : 0;
        id sc = tv && MSG(signed char, id, SEL, SEL)(tv, SELR("respondsToSelector:"), SELR("analogScene")) ? MSG(id, id, SEL)(tv, SELR("analogScene")) : 0;
        if (sc) { lb_s(" scene "); lb_s(ud_str(MSG(id, id, SEL)(MSG(id, id, SEL)(sc, SELR("class")), SELR("description")))); lb_s(" paused "); lb_d((long)MSG(signed char, id, SEL)(sc, SELR("isPaused"))); }
        lb_flush(); }
    ((void (*)(id, SEL, id))g_fv_wheel_o)(self, cmd, ev);
}
/* ---- shdump (flag 268435456): write every GLSL source ngsl compiles to
 * /private/var/mobile/Library/ngsl/<fnv1a64>.<v|f>.glsl (once per source), for the
 * Mac-side shader AOT build. Apple-derived: the files stay local, never committed. */
extern int open(const char *, int, ...);
extern long write(int, const void *, unsigned long);
extern int close(int);
extern int mkdir(const char *, unsigned short);
extern int fsync(int);
/* aotcheck (flag 536870912): the first 20000 AOT invocations also run the interpreter
 * and compare (sw/ngsl.c). Logs each mismatching program once and a running tally. */
static void aot_report(uint64_t h, int same) {
    static unsigned ok, bad; static unsigned long long badh[16]; static int nb;
    if (same) ok++; else {
        bad++; int seen = 0; for (int i = 0; i < nb; i++) if (badh[i] == h) seen = 1;
        if (!seen && nb < 16) { badh[nb++] = h; g_ln = 0; lb_s("[NGLR] aotcheck MISMATCH program ");
            for (int i = 15; i >= 0; i--) { char c[2] = { "0123456789abcdef"[(h >> (4 * i)) & 15], 0 }; lb_s(c); } lb_flush(); }
    }
    if (((ok + bad) % 2000) == 0) { g_ln = 0; lb_s("[NGLR] aotcheck same "); lb_d(ok); lb_s(" differ "); lb_d(bad); lb_flush(); }
}
static void neon_report(int what, int same) {
    static unsigned long long ok[2], bad[2];
    if (same) ok[what]++; else if (bad[what]++ < 8) { g_ln = 0; lb_s(what ? "[NGLR] neonchk varyings MISMATCH #" : "[NGLR] neonchk bilinear MISMATCH #"); lb_d((long)bad[what]); lb_flush(); }
    if (((ok[what] + bad[what]) % 500000ULL) == 0) { g_ln = 0; lb_s(what ? "[NGLR] neonchk varyings same " : "[NGLR] neonchk bilinear same "); lb_d((long)ok[what]); lb_s(" differ "); lb_d((long)bad[what]); lb_flush(); }
}
static void ctex_report(int same) {
    static unsigned long long ok, bad;
    if (same) ok++; else if (bad++ < 8) { g_ln = 0; lb_s("[NGLR] ctexchk MISMATCH #"); lb_d((long)bad); lb_flush(); }
    if (((ok + bad) % 200000ULL) == 0) { g_ln = 0; lb_s("[NGLR] ctexchk same "); lb_d((long)ok); lb_s(" differ "); lb_d((long)bad); lb_flush(); }
}
static void shdump_hook(int stage, const char *src) {
    unsigned long long h = 0xcbf29ce484222325ULL; unsigned long n = 0;
    for (const unsigned char *q = (const unsigned char *)src; *q; q++, n++) { h ^= *q; h *= 0x100000001b3ULL; }
    char path[96] = "/private/var/mobile/Library/ngsl/"; int k = 33;
    for (int i = 15; i >= 0; i--) path[k++] = "0123456789abcdef"[(h >> (4 * i)) & 15];
    path[k++] = '.'; path[k++] = stage ? 'f' : 'v';
    const char *ext = ".glsl"; for (int i = 0; ext[i]; i++) path[k++] = ext[i];
    path[k] = 0;
    int mr = mkdir("/private/var/mobile/Library/ngsl", 0755);
    int fd = open(path, 0x0001 | 0x0200 | 0x0800, 0644);   /* O_WRONLY|O_CREAT|O_EXCL */
    static int nfail; extern int *__error(void);
    if (fd < 0 && *__error() == 17) return;   /* EEXIST: already dumped */
    if (fd < 0) { if (nfail++ < 4) { g_ln = 0; lb_s("[NGLR] shdump open failed errno "); lb_d(*__error()); lb_s(" mkdir "); lb_d(mr); lb_s(" "); lb_s(path + 33); lb_flush(); } return; }
    write(fd, src, n); fsync(fd); close(fd);   /* fsync: the run ends with a hard quit, unsynced data never reaches the image */
    g_ln = 0; lb_s("[NGLR] shdump "); lb_s(path + 33); lb_flush();
}

#ifdef NB05_TRACE
/* NB-05 real-input trace sink: /private/var/mobile/Library/nb05/<phash>.trc, appended records
 * { 'NBTR', nregs, rc, ns, rin[nregs], rout[nregs], samp[ns*11] } (little-endian, floats raw). */
static void nb05_trace_hook(unsigned long long h, int nregs, const float *rin, const float *rout, int rc, int ns, const float *samp) {
    char path[80] = "/private/var/mobile/Library/nb05/"; int k = 33;
    for (int i = 15; i >= 0; i--) path[k++] = "0123456789abcdef"[(h >> (4 * i)) & 15];
    path[k++] = '.'; path[k++] = 't'; path[k++] = 'r'; path[k++] = 'c'; path[k] = 0;
    mkdir("/private/var/mobile/Library/nb05", 0755);
    int fd = open(path, 0x0001 | 0x0200 | 0x0008, 0644);   /* O_WRONLY|O_CREAT|O_APPEND */
    if (fd < 0) return;
    int hd[4] = { 0x5254424e, nregs, rc, ns };
    write(fd, hd, sizeof hd); write(fd, rin, 4ul * (unsigned)nregs); write(fd, rout, 4ul * (unsigned)nregs);
    if (ns > 0) write(fd, samp, 44ul * (unsigned)ns);
    fsync(fd); close(fd);
}
#endif

static IMP g_lv_wheel_o;
static void hook_lv_wheel(id self, SEL cmd, id ev) {
    static int n;
    if (n < 30) { n++;
        id ws = MSG(id, id, SEL)((id)p_getClass("IOSSHLMainWorkspace"), SELR("sharedInstance"));
        id h = MSG(id, id, SEL)(self, SELR("crownInputHandler"));
        /* ivar offsets slide at runtime (non-fragile ivars): use the getters */
        id iv60 = MSG(id, id, SEL)(self, SELR("fieldOfIconsView"));
        int iv68 = MSG(signed char, id, SEL, SEL)(self, SELR("respondsToSelector:"), SELR("viewMode")) ? (int)MSG(long, id, SEL)(self, SELR("viewMode")) : -1;
        id tb = iv60 && MSG(signed char, id, SEL, SEL)(iv60, SELR("respondsToSelector:"), SELR("targetBundleIdentifier")) ? MSG(id, id, SEL)(iv60, SELR("targetBundleIdentifier")) : 0;
        g_ln = 0; lb_s("[NGLR] crownlog launcher wheel #"); lb_d(n);
        lb_s(" isEditing "); lb_d((long)MSG(signed char, id, SEL)(self, SELR("isEditing")));
        lb_s(" busy "); lb_d(ws ? (long)MSG(signed char, id, SEL)(ws, SELR("isBusy")) : -1);
        lb_s(" handler "); lb_s(h ? ud_str(MSG(id, id, SEL)(MSG(id, id, SEL)(h, SELR("class")), SELR("description"))) : "nil");
        lb_s(" field "); lb_s(iv60 ? ud_str(MSG(id, id, SEL)(MSG(id, id, SEL)(iv60, SELR("class")), SELR("description"))) : "nil");
        lb_s(" viewMode "); lb_d(iv68); lb_s(" target "); lb_s(tb ? ud_str(tb) : "nil"); lb_flush(); }
    ((void (*)(id, SEL, id))g_lv_wheel_o)(self, cmd, ev);
    if (n <= 30) { id h = MSG(id, id, SEL)(self, SELR("crownInputHandler"));
        g_ln = 0; lb_s("[NGLR] crownlog launcher wheel after handler "); lb_s(h ? ud_str(MSG(id, id, SEL)(MSG(id, id, SEL)(h, SELR("class")), SELR("description"))) : "nil"); lb_flush(); }
}
static IMP g_lv_zoom_o;
static void hook_lv_zoom(id self, SEL cmd, id bid, signed char interactive) {
    static int n;
    if (n < 30) { n++; g_ln = 0; lb_s("[NGLR] crownlog dispatchZoomNavigationRequest bid "); lb_s(bid ? ud_str(bid) : "nil");
        lb_s(" interactive "); lb_d(interactive); lb_flush(); }
    ((void (*)(id, SEL, id, signed char))g_lv_zoom_o)(self, cmd, bid, interactive);
}
static IMP g_sq_dlf_o, g_sq_udl_o, g_sq_nobs_o, g_sq_setoff_o, g_sq_upd_o, g_sq_ndl_o;
static int g_sq_cnt[6];
static void sq_log(int k, const char *nm, id self, double v, long b) {
    id dl = MSG(id, id, SEL)(self, SELR("delegate"));
    if (!dl || !MSG(signed char, id, SEL, Class)(dl, SELR("isKindOfClass:"), p_getClass("CSLLauncherStandardZoomSequencer"))) return;
    if (g_sq_cnt[k]++ >= 25) return;
    extern unsigned long long mach_absolute_time(void);
    g_ln = 0; lb_s("[NGLR] crownlog sq t_ms "); lb_d((long)(mach_absolute_time() / 24000ULL)); lb_s(" "); lb_s(nm); lb_s(" #"); lb_d(g_sq_cnt[k]); lb_s(" "); lb_x((unsigned long)self);
    lb_s(" v*1000 "); lb_d((long)(v * 1000)); lb_s(" b "); lb_d(b);
    lb_s(" off*1000 "); lb_d((long)(MSG(double, id, SEL)(self, SELR("offset")) * 1000));
    lb_s(" smooth "); lb_d(MSG(signed char, id, SEL)(self, SELR("isSmoothingEnabled"))); lb_flush();
}
static void hook_sq_dlf(id self, SEL cmd, id dl) { sq_log(0, "displayLinkFired", self, 0, 0); ((void (*)(id, SEL, id))g_sq_dlf_o)(self, cmd, dl); }
static void hook_sq_udl(id self, SEL cmd) { ((void (*)(id, SEL))g_sq_udl_o)(self, cmd); sq_log(1, "updateDisplayLink", self, 0, 0); }
static void hook_sq_nobs(id self, SEL cmd) { sq_log(2, "notifyObserversOfOffsetChange", self, 0, 0); ((void (*)(id, SEL))g_sq_nobs_o)(self, cmd); }
static void hook_sq_setoff(id self, SEL cmd, double o, signed char nd, signed char sup) { sq_log(3, "_setOffset:notifyDelegate", self, o, nd); ((void (*)(id, SEL, double, signed char, signed char))g_sq_setoff_o)(self, cmd, o, nd, sup); }
static void hook_sq_upd(id self, SEL cmd, double d, double ts, signed char adj) { sq_log(4, "_updateOffsetWithRotationalDelta", self, d, adj); ((void (*)(id, SEL, double, double, signed char))g_sq_upd_o)(self, cmd, d, ts, adj); }
static signed char hook_sq_ndl(id self, SEL cmd) { signed char r = ((signed char (*)(id, SEL))g_sq_ndl_o)(self, cmd); sq_log(5, "_needsDisplayLink", self, 0, r); return r; }
static IMP g_zs_odc_o, g_zs_spring_o, g_zs_rtf_o;
static long zs_ivar_b(id o, const char *nm) {   /* runtime ivar offset lookup (non-fragile) */
    void *(*civ)(void *, const char *) = (void *(*)(void *, const char *))dlsym(RTLD_DEFAULT, "class_getInstanceVariable");
    long (*ivo)(void *) = (long (*)(void *))dlsym(RTLD_DEFAULT, "ivar_getOffset");
    void *iv = civ && ivo ? civ(MSG(void *, id, SEL)(o, SELR("class")), nm) : 0;
    return iv ? ivo(iv) : -1;
}
static void hook_zs_odc(id self, SEL cmd, id seq) {
    static int n; if (n < 60) { n++;
        double off = seq ? MSG(double, id, SEL)(seq, SELR("offset")) : -9, opr = seq ? MSG(double, id, SEL)(seq, SELR("offsetPerRevolution")) : -9;
        double st = seq ? MSG(double, id, SEL)(seq, SELR("start")) : -9, en = seq ? MSG(double, id, SEL)(seq, SELR("end")) : -9;
        long o1 = zs_ivar_b(self, "_startResistanceAfterCrossingLauncherDetent"), o2 = zs_ivar_b(self, "_resistanceTimer");
        g_ln = 0; lb_s("[NGLR] crownlog offsetDidChange off*1000 "); lb_d((long)(off * 1000)); lb_s(" opr*1000 "); lb_d((long)(opr * 1000));
        lb_s(" start*1000 "); lb_d((long)(st * 1000)); lb_s(" end*1000 "); lb_d((long)(en * 1000));
        lb_s(" resistAfterDetent "); lb_d(o1 >= 0 ? ((unsigned char *)self)[o1] : -1); lb_s(" timer "); lb_s(o2 >= 0 && *(void **)((char *)self + o2) ? "set" : "nil"); lb_flush(); }
    ((void (*)(id, SEL, id))g_zs_odc_o)(self, cmd, seq);
}
static void hook_zs_spring(id self, SEL cmd, float z) {
    static int n; if (n < 60) { n++; g_ln = 0; lb_s("[NGLR] crownlog springForZoom*1000 "); lb_d((long)(z * 1000)); lb_flush(); }
    ((void (*)(id, SEL, float))g_zs_spring_o)(self, cmd, z);
}
static IMP g_zs_art_o, g_zs_cws_o, g_zs_cpl_o;
static void zs_tlog(const char *nm) { extern unsigned long long mach_absolute_time(void); g_ln = 0; lb_s("[NGLR] crownlog zs t_ms "); lb_d((long)(mach_absolute_time() / 24000ULL)); lb_s(" "); lb_s(nm); lb_flush(); }
static void hook_zs_art(id self, SEL cmd) { zs_tlog("animatorReachedTarget"); ((void (*)(id, SEL))g_zs_art_o)(self, cmd); }
static void hook_zs_cws(id self, SEL cmd) { zs_tlog("completeWithSnap"); ((void (*)(id, SEL))g_zs_cws_o)(self, cmd); }
static void hook_zs_cpl(id self, SEL cmd) { zs_tlog("complete"); ((void (*)(id, SEL))g_zs_cpl_o)(self, cmd); }
static void hook_zs_rtf(id self, SEL cmd, id t) {
    g_ln = 0; lb_s("[NGLR] crownlog resistanceTimerFired"); lb_flush();
    ((void (*)(id, SEL, id))g_zs_rtf_o)(self, cmd, t);
}
static IMP g_zs_setzoom_o, g_zt_update_o, g_zt_begin_o, g_zt_done_o;
static void hook_zs_setzoom(id self, SEL cmd, float z, signed char upd) {
    static int n; if (n < 40) { n++; g_ln = 0; lb_s("[NGLR] crownlog seq setZoom*1000 "); lb_d((long)(z * 1000)); lb_s(" upd "); lb_d(upd); lb_flush(); }
    ((void (*)(id, SEL, float, signed char))g_zs_setzoom_o)(self, cmd, z, upd);
}
static void hook_zt_update(id self, SEL cmd, id seq, float z) {
    static int n; if (n < 40) { n++; g_ln = 0; lb_s("[NGLR] crownlog transaction updateZoom*1000 "); lb_d((long)(z * 1000)); lb_flush(); }
    ((void (*)(id, SEL, id, float))g_zt_update_o)(self, cmd, seq, z);
}
static void hook_zt_begin(id self, SEL cmd, id seq, signed char b) {
    g_ln = 0; lb_s("[NGLR] crownlog transaction willBegin "); lb_d(b); lb_flush();
    ((void (*)(id, SEL, id, signed char))g_zt_begin_o)(self, cmd, seq, b);
}
static void hook_zt_done(id self, SEL cmd, id seq, signed char b) {
    g_ln = 0; lb_s("[NGLR] crownlog transaction didComplete "); lb_d(b); lb_flush();
    ((void (*)(id, SEL, id, signed char))g_zt_done_o)(self, cmd, seq, b);
}
static IMP g_app_send_o;
static void hook_app_send(id self, SEL cmd, id ev) {
    long t = ev ? MSG(long, id, SEL)(ev, SELR("type")) : -1;
    static int n;
    if (t != 0 && n < 40) { n++;
        id kw = MSG(id, id, SEL)(self, SELR("keyWindow")); id fr = kw ? MSG(id, id, SEL)(kw, SELR("firstResponder")) : 0;
        g_ln = 0; lb_s("[NGLR] crownlog sendEvent type "); lb_d(t); lb_s(" "); lb_s(ud_str(MSG(id, id, SEL)(MSG(id, id, SEL)(ev, SELR("class")), SELR("description"))));
        lb_s(" firstResponder "); lb_s(fr ? ud_str(MSG(id, id, SEL)(MSG(id, id, SEL)(fr, SELR("class")), SELR("description"))) : "nil"); lb_flush(); }
    ((void (*)(id, SEL, id))g_app_send_o)(self, cmd, ev);
}
/* ---- audiotest: minimal "does it make sound" check, bypassing every music UI gate.
 * Carousel writes a 3 s 440 Hz sine (generated here, no Apple data) as a WAV, then plays it
 * through AVAudioPlayer under AVAudioSessionCategoryPlayback. Run with NANO7_AUDIO_OUT=x.wav
 * and measure the captured I2S stream on the host. */
static id g_at_player;
static void audiotest_play(void *ctx) {
    (void)ctx;
    const char *path = "/private/var/mobile/Library/n31tone.wav";
    { int fm = open("/private/var/mobile/Library/n31tone.m4a", 0); if (fm >= 0) { close(fm); path = "/private/var/mobile/Library/n31tone.m4a"; g_ln = 0; lb_s("[NGLR] audiotest using AAC file n31tone.m4a"); lb_flush(); goto play; } }
    enum { RATE = 44100, SECS = 3, N = RATE * SECS };
    static short pcm[N * 2];
    float c2 = 1.99607132886337f, y1 = 0.06264832417874369f, y2 = 0.f;
    for (int i = 0; i < N; i++) { short v = (short)(y2 * 8000.f); pcm[2 * i] = pcm[2 * i + 1] = v; float y = c2 * y1 - y2; y2 = y1; y1 = y; }
    unsigned char h[44] = { 'R','I','F','F', 0,0,0,0, 'W','A','V','E', 'f','m','t',' ', 16,0,0,0, 1,0, 2,0,
        RATE & 255, (RATE >> 8) & 255, 0, 0, 0x10, 0xb1, 0x02, 0, 4,0, 16,0, 'd','a','t','a', 0,0,0,0 };
    unsigned dl = N * 4, rl = dl + 36;
    for (int k = 0; k < 4; k++) { h[4 + k] = (unsigned char)(rl >> (8 * k)); h[40 + k] = (unsigned char)(dl >> (8 * k)); }
    int fd = open(path, 0x0001 | 0x0200 | 0x0400, 0644);   /* O_WRONLY|O_CREAT|O_TRUNC */
    if (fd >= 0) { write(fd, h, 44); write(fd, pcm, sizeof pcm); close(fd); }
    g_ln = 0; lb_s("[NGLR] audiotest wav written fd "); lb_d(fd); lb_flush();
play:
    dlopen("/System/Library/Frameworks/AVFoundation.framework/AVFoundation", 1);
    id ses = MSG(id, id, SEL)((id)p_getClass("AVAudioSession"), SELR("sharedInstance"));
    id err = 0;
    signed char ok1 = ses ? MSG(signed char, id, SEL, id, id *)(ses, SELR("setCategory:error:"), ics_ns("AVAudioSessionCategoryPlayback"), &err) : -1;
    signed char ok2 = ses ? MSG(signed char, id, SEL, signed char, id *)(ses, SELR("setActive:error:"), 1, &err) : -1;
    g_ln = 0; lb_s("[NGLR] audiotest session "); lb_s(ses ? "ok" : "nil"); lb_s(" category "); lb_d(ok1); lb_s(" active "); lb_d(ok2);
    if (err) { lb_s(" err "); lb_s(ud_str(MSG(id, id, SEL)(err, SELR("description")))); }
    lb_flush();
    if (ses) { id rt = MSG(id, id, SEL)(ses, SELR("currentRoute")); g_ln = 0; lb_s("[NGLR] audiotest route "); lb_s(rt ? ud_str(MSG(id, id, SEL)(rt, SELR("description"))) : "nil"); lb_flush(); }
    id url = MSG(id, id, SEL, id)((id)p_getClass("NSURL"), SELR("fileURLWithPath:"), ics_ns(path));
    err = 0;
    id pl = MSG(id, id, SEL)((id)p_getClass("AVAudioPlayer"), SELR("alloc"));
    pl = pl ? MSG(id, id, SEL, id, id *)(pl, SELR("initWithContentsOfURL:error:"), url, &err) : 0;
    g_ln = 0; lb_s("[NGLR] audiotest player "); lb_s(pl ? "ok" : "nil");
    if (err) { lb_s(" err "); lb_s(ud_str(MSG(id, id, SEL)(err, SELR("description")))); }
    if (pl) {
        MSG(void, id, SEL, long)(pl, SELR("setNumberOfLoops:"), 2);
        signed char pr = MSG(signed char, id, SEL)(pl, SELR("prepareToPlay"));
        signed char pp = MSG(signed char, id, SEL)(pl, SELR("play"));
        lb_s(" prepare "); lb_d(pr); lb_s(" play "); lb_d(pp); lb_s(" playing "); lb_d(MSG(signed char, id, SEL)(pl, SELR("isPlaying")));
        g_at_player = pl;
    }
    lb_flush();
}
static void install_audiotest(void) {
    if (!p_getClass("CSLLauncherViewController")) return;   /* Carousel only */
    void (*daf)(unsigned long long, void *, void *, void (*)(void *)) = (void (*)(unsigned long long, void *, void *, void (*)(void *)))dlsym(RTLD_DEFAULT, "dispatch_after_f");
    unsigned long long (*dtime)(unsigned long long, long long) = (unsigned long long (*)(unsigned long long, long long))dlsym(RTLD_DEFAULT, "dispatch_time");
    /* a global queue, not main: Carousel's main thread is busy with the snapshot batch for minutes */
    void *(*gq)(long, unsigned long) = (void *(*)(long, unsigned long))dlsym(RTLD_DEFAULT, "dispatch_get_global_queue");
    void *q = gq ? gq(0, 0) : 0;
    if (daf && dtime && q) { daf(dtime(0, 150000000000LL), q, NULL, audiotest_play); g_ln = 0; lb_s("[NGLR] audiotest armed (+150 s, global queue)"); lb_flush(); }
}

/* ---- wdlog (F-030): Carousel raises "Transaction watchdog fired" when NanoMusic opens.
 * Log the transaction it fires on (its -description names the child transactions and what each
 * still waits for), the handler's timeout and the workspace's argument, then run the original. */
static IMP g_wd_fire_o, g_ws_fire_o;
static void wd_logobj(const char *tag, id o) {
    const char *d = o ? ud_str(MSG(id, id, SEL)(o, SELR("description"))) : "nil";
    if (!d) d = "?";
    for (int off = 0, part = 0; part < 40; part++) {
        g_ln = 0; lb_s("[NGLR] wdlog "); lb_s(tag); lb_s(" | ");
        while (d[off] && g_ln < 480) { char c = d[off++]; g_lb[g_ln++] = (c == '\n') ? ' ' : c; }
        lb_flush();
        if (!d[off]) break;
    }
}
static void hook_wd_fire(id self, SEL cmd, id tx) {
    extern unsigned long long mach_absolute_time(void);
    g_ln = 0; lb_s("[NGLR] wdlog handler fired t_ms "); lb_d((long)(mach_absolute_time() / 24000ULL));
    if (MSG(signed char, id, SEL, SEL)(self, SELR("respondsToSelector:"), SELR("watchdogTimeout"))) { double t = MSG(double, id, SEL)(self, SELR("watchdogTimeout")); lb_s(" timeout_ms "); lb_d((long)(t * 1000)); }
    lb_s(" tx class "); { const char *(*cn)(const void *) = (const char *(*)(const void *))dlsym(RTLD_DEFAULT, "class_getName"); lb_s(tx && cn ? cn(p_objGetClass(tx)) : "nil"); } lb_flush();
    wd_logobj("tx", tx);
    if (tx && MSG(signed char, id, SEL, SEL)(tx, SELR("respondsToSelector:"), SELR("childTransactions"))) wd_logobj("children", MSG(id, id, SEL)(tx, SELR("childTransactions")));
    ((void (*)(id, SEL, id))g_wd_fire_o)(self, cmd, tx);
}
static void hook_ws_fire(id self, SEL cmd, id arg) {
    wd_logobj("workspace arg", arg);
    ((void (*)(id, SEL, id))g_ws_fire_o)(self, cmd, arg);
}
/* ---- vidlog: why the Motion and Time-Lapse faces stay black.  Record every AVPlayerItem and
 * AVPlayer Carousel creates; every 2 s log a changed item status, its error (with the underlying
 * error) and error-log events, and each player's rate.  Read-only: nothing is changed. */
enum { VL_MAX = 16 };
static id vl_item[VL_MAX]; static long vl_st[VL_MAX]; static int vl_ni;
static id vl_pl[VL_MAX]; static float vl_rate[VL_MAX]; static int vl_np;
static IMP g_vl_iurl_o, g_vl_iasset_o, g_vl_pinit_o, g_vl_prep_o, g_vl_prate_o;
static void vl_logobj(const char *pre, id o) {
    const char *d = o ? ud_str(MSG(id, id, SEL)(o, SELR("description"))) : "(nil)";
    int len = 0; while (d && d[len]) len++;
    for (int off = 0; off < len || off == 0; off += 400) {
        g_ln = 0; lb_s("[NGLR] vidlog "); lb_s(pre); lb_s(off ? "+ " : " ");
        char buf[404]; int k = 0; for (; k < 400 && off + k < len; k++) buf[k] = d[off + k]; buf[k] = 0;
        lb_s(buf); lb_flush();
        if (!len) break;
    }
}
static void vl_add_item(id it) {
    if (!it || vl_ni >= VL_MAX) return;
    for (int i = 0; i < vl_ni; i++) if (vl_item[i] == it) return;
    MSG(id, id, SEL)(it, SELR("retain"));
    vl_item[vl_ni] = it; vl_st[vl_ni] = -1; vl_ni++;
    id as = MSG(id, id, SEL)(it, SELR("asset"));
    id url = as && MSG(signed char, id, SEL, SEL)(as, SELR("respondsToSelector:"), SELR("URL")) ? MSG(id, id, SEL)(as, SELR("URL")) : 0;
    g_ln = 0; lb_s("[NGLR] vidlog item #"); lb_d(vl_ni - 1); lb_s(" "); lb_s(url ? ud_str(MSG(id, id, SEL)(url, SELR("lastPathComponent"))) : "?"); lb_flush();
}
static void vl_add_player(id p) {
    if (!p || vl_np >= VL_MAX) return;
    for (int i = 0; i < vl_np; i++) if (vl_pl[i] == p) return;
    MSG(id, id, SEL)(p, SELR("retain")); vl_pl[vl_np] = p; vl_rate[vl_np] = -1; vl_np++;
}
static id hook_vl_iurl(id self, SEL c, id url) { id r = ((id (*)(id, SEL, id))g_vl_iurl_o)(self, c, url); vl_add_item(r); return r; }
static id hook_vl_iasset(id self, SEL c, id a) { id r = ((id (*)(id, SEL, id))g_vl_iasset_o)(self, c, a); vl_add_item(r); return r; }
static id hook_vl_pinit(id self, SEL c, id it) { id r = ((id (*)(id, SEL, id))g_vl_pinit_o)(self, c, it); vl_add_player(r); vl_add_item(it); return r; }
static void hook_vl_prep(id self, SEL c, id it) { vl_add_player(self); vl_add_item(it); ((void (*)(id, SEL, id))g_vl_prep_o)(self, c, it); }
static void hook_vl_prate(id self, SEL c, float r) { vl_add_player(self); ((void (*)(id, SEL, float))g_vl_prate_o)(self, c, r); }
static IMP g_vl_iassetk_o, g_vl_qins_o, g_vl_pvinit_o, g_vl_pvinit2_o;
static id vl_pv[4]; static int vl_npv, vl_pvdumps;
static id hook_vl_iassetk(id self, SEL c, id a, id k) { id r = ((id (*)(id, SEL, id, id))g_vl_iassetk_o)(self, c, a, k); vl_add_item(r); return r; }
static void hook_vl_qins(id self, SEL c, id it, id after) { vl_add_player(self); vl_add_item(it); ((void (*)(id, SEL, id, id))g_vl_qins_o)(self, c, it, after); }
static void vl_add_pv(id v) {
    if (!v || vl_npv >= 4) return;
    for (int i = 0; i < vl_npv; i++) if (vl_pv[i] == v) return;
    MSG(id, id, SEL)(v, SELR("retain")); vl_pv[vl_npv++] = v;
    g_ln = 0; lb_s("[NGLR] vidlog NTKVideoPlayerView #"); lb_d(vl_npv - 1); lb_s(" created"); lb_flush();
}
typedef struct { double x, y, w, h; } vl_rect64; typedef struct { float x, y, w, h; } vl_rect;
static id hook_vl_pvinit(id self, SEL c, vl_rect f) { id r = ((id (*)(id, SEL, vl_rect))g_vl_pvinit_o)(self, c, f); vl_add_pv(r); return r; }
static id hook_vl_pvinit2(id self, SEL c) { id r = ((id (*)(id, SEL))g_vl_pvinit2_o)(self, c); vl_add_pv(r); return r; }
/* Every property of one object, by KVC; read-only. */
static void vl_dump_props(const char *tag, id o) {
    if (!o) return;
    void **(*cpl)(void *, unsigned *) = (void **(*)(void *, unsigned *))dlsym(RTLD_DEFAULT, "class_copyPropertyList");
    const char *(*pn)(void *) = (const char *(*)(void *))dlsym(RTLD_DEFAULT, "property_getName");
    void *(*sup)(void *) = (void *(*)(void *))dlsym(RTLD_DEFAULT, "class_getSuperclass");
    const char *(*cn)(void *) = (const char *(*)(void *))dlsym(RTLD_DEFAULT, "class_getName");
    void *(*ogc)(id) = (void *(*)(id))dlsym(RTLD_DEFAULT, "object_getClass");
    if (!cpl || !pn || !sup || !cn || !ogc) return;
    for (void *k = ogc(o); k; k = sup(k)) {
        const char *kn = cn(k); if (kn[0] == 'U' && kn[1] == 'I') break; if (kn[0] == 'N' && kn[1] == 'S') break;
        unsigned cnt = 0; void **pl = cpl(k, &cnt);
        for (unsigned i = 0; pl && i < cnt; i++) {
            const char *n = pn(pl[i]);
            id ns = (id)MSG(id, id, SEL, const char *)((id)p_getClass("NSString"), SELR("stringWithUTF8String:"), n);
            id v = MSG(id, id, SEL, id)(o, SELR("valueForKey:"), ns);
            char pre[96]; int q = 0; const char *t = tag; while (*t && q < 40) pre[q++] = *t++; pre[q++] = ' ';
            t = kn; while (*t && q < 70) pre[q++] = *t++; pre[q++] = '.'; t = n; while (*t && q < 94) pre[q++] = *t++; pre[q] = 0;
            vl_logobj(pre, v);
        }
    }
}
/* Call trace through the NTK video path: one line per call (first 40 of each), with argument or result. */
#define VL_TR0(nm, sel) static IMP g_vt_##nm; static unsigned g_vc_##nm; \
    static void hv_##nm(id self, SEL c) { if (g_vc_##nm++ < 40) { g_ln = 0; lb_s("[NGLR] vidlog call " sel " #"); lb_d(g_vc_##nm); lb_flush(); } ((void (*)(id, SEL))g_vt_##nm)(self, c); }
#define VL_TRB(nm, sel) static IMP g_vt_##nm; static unsigned g_vc_##nm; \
    static signed char hv_##nm(id self, SEL c) { signed char r = ((signed char (*)(id, SEL))g_vt_##nm)(self, c); if (g_vc_##nm++ < 40) { g_ln = 0; lb_s("[NGLR] vidlog call " sel " -> "); lb_d(r); lb_flush(); } return r; }
#define VL_TR1(nm, sel) static IMP g_vt_##nm; static unsigned g_vc_##nm; \
    static void hv_##nm(id self, SEL c, id a) { if (g_vc_##nm++ < 40) vl_logobj("call " sel, a); ((void (*)(id, SEL, id))g_vt_##nm)(self, c, a); }
VL_TR1(load, "loadVideo:")
VL_TR0(perf, "_performNextRequest") VL_TRB(ready, "_readyToPerformRequest") VL_TR0(reveal, "_revealPlayerView")
VL_TRB(lrfd, "AVPlayerLayer isReadyForDisplay") VL_TR0(play, "play") VL_TR0(pplay, "_play") VL_TR0(prer, "_preroll") VL_TR0(hide, "_hidePlayerView")
VL_TR0(flv, "_loadVideoForListing") VL_TR0(fplay, "_playVideo") VL_TR0(fupd, "_updatePaused") VL_TR0(ffroz, "_applyFrozen")
VL_TR0(fqp, "_queuePreloadVideoTask") VL_TR0(fwake, "_handleScreenWake") VL_TR0(fnext, "_playNextVideo")
static IMP g_vt_cpi; static unsigned g_vc_cpi;
static id hv_cpi(id self, SEL c, id url) { id r = ((id (*)(id, SEL, id))g_vt_cpi)(self, c, url);
    if (g_vc_cpi++ < 40) { vl_logobj("call _createPlayerItemForVideoURL:", url); vl_logobj("  -> item", r); } vl_add_item(r); return r; }
static void vl_install_trace(void) {
    Class pv = p_getClass("NTKVideoPlayerView"), fb = p_getClass("NTKAVListingFaceBaseView");
#define VL_HOOK(k, nm, sel, ty) g_vt_##nm = k ? p_replace(k, SELR(sel), (IMP)hv_##nm, ty) : 0
    VL_HOOK(pv, load, "loadVideo:", "v12@0:4@8"); VL_HOOK(pv, perf, "_performNextRequest", "v8@0:4");
    VL_HOOK(pv, ready, "_readyToPerformRequest", "c8@0:4");
    { Class pl = p_getClass("AVPlayerLayer"); if (pl) VL_HOOK(pl, lrfd, "isReadyForDisplay", "c8@0:4"); } VL_HOOK(pv, reveal, "_revealPlayerView", "v8@0:4");
    VL_HOOK(pv, play, "play", "v8@0:4"); VL_HOOK(pv, pplay, "_play", "v8@0:4"); VL_HOOK(pv, prer, "_preroll", "v8@0:4");
    VL_HOOK(pv, hide, "_hidePlayerView", "v8@0:4"); VL_HOOK(pv, cpi, "_createPlayerItemForVideoURL:", "@12@0:4@8");
    VL_HOOK(fb, flv, "_loadVideoForListing", "v8@0:4"); VL_HOOK(fb, fplay, "_playVideo", "v8@0:4");
    VL_HOOK(fb, fupd, "_updatePaused", "v8@0:4"); VL_HOOK(fb, ffroz, "_applyFrozen", "v8@0:4");
    VL_HOOK(fb, fqp, "_queuePreloadVideoTask", "v8@0:4"); VL_HOOK(fb, fwake, "_handleScreenWake", "v8@0:4");
    VL_HOOK(fb, fnext, "_playNextVideo", "v8@0:4");
}
static void vl_tick(void *ctx) {
    if (vl_pvdumps < 3) {
        static int ticks; if (vl_npv && (++ticks % 15) == 0) { vl_pvdumps++;
            for (int i = 0; i < vl_npv; i++) { vl_dump_props("pv", vl_pv[i]);
                id sv = MSG(id, id, SEL)(vl_pv[i], SELR("superview"));
                for (int d = 0; sv && d < 4; d++, sv = MSG(id, id, SEL)(sv, SELR("superview"))) {
                    const char *(*cn)(void *) = (const char *(*)(void *))dlsym(RTLD_DEFAULT, "class_getName");
                    void *(*ogc)(id) = (void *(*)(id))dlsym(RTLD_DEFAULT, "object_getClass");
                    const char *n = cn(ogc(sv)); if (n[0] == 'N' && n[1] == 'T' && n[2] == 'K') { vl_dump_props("face", sv); break; } } } } }
    for (int i = 0; i < vl_ni; i++) {
        long st = MSG(long, id, SEL)(vl_item[i], SELR("status"));
        if (st != vl_st[i]) {
            vl_st[i] = st;
            g_ln = 0; lb_s("[NGLR] vidlog item #"); lb_d(i); lb_s(" status "); lb_d(st); lb_s(st == 1 ? " (ready)" : st == 2 ? " (FAILED)" : " (unknown)"); lb_flush();
            id err = MSG(id, id, SEL)(vl_item[i], SELR("error"));
            if (err) {
                vl_logobj("error", err);
                id ui = MSG(id, id, SEL)(err, SELR("userInfo"));
                id under = ui ? MSG(id, id, SEL, id)(ui, SELR("objectForKey:"), (id)MSG(id, id, SEL, const char *)((id)p_getClass("NSString"), SELR("stringWithUTF8String:"), "NSUnderlyingError")) : 0;
                if (under) vl_logobj("underlying", under);
            }
            id el = MSG(id, id, SEL)(vl_item[i], SELR("errorLog"));
            id ev = el ? MSG(id, id, SEL)(el, SELR("events")) : 0;
            long ne = ev ? MSG(long, id, SEL)(ev, SELR("count")) : 0;
            for (long k = 0; k < ne && k < 4; k++) {
                id e = MSG(id, id, SEL, long)(ev, SELR("objectAtIndex:"), k);
                g_ln = 0; lb_s("[NGLR] vidlog errorlog "); lb_d(MSG(long, id, SEL)(e, SELR("errorStatusCode"))); lb_s(" ");
                lb_s(ud_str(MSG(id, id, SEL)(e, SELR("errorDomain")))); lb_s(" "); lb_s(ud_str(MSG(id, id, SEL)(e, SELR("errorComment")))); lb_flush();
            }
        }
    }
    for (int i = 0; i < vl_np; i++) {
        float r = MSG(float, id, SEL)(vl_pl[i], SELR("rate"));
        if (r != vl_rate[i]) {
            vl_rate[i] = r;
            id cur = MSG(id, id, SEL)(vl_pl[i], SELR("currentItem"));
            int idx = -1; for (int k = 0; k < vl_ni; k++) if (vl_item[k] == cur) idx = k;
            g_ln = 0; lb_s("[NGLR] vidlog player #"); lb_d(i); lb_s(" rate*100 "); lb_d((long)(r * 100)); lb_s(" item #"); lb_d(idx); lb_flush();
            id perr = MSG(id, id, SEL)(vl_pl[i], SELR("error"));
            if (perr) vl_logobj("player error", perr);
        }
    }
    void (*daf)(unsigned long long, void *, void *, void (*)(void *)) = (void (*)(unsigned long long, void *, void *, void (*)(void *)))dlsym(RTLD_DEFAULT, "dispatch_after_f");
    unsigned long long (*dtime)(unsigned long long, long long) = (unsigned long long (*)(unsigned long long, long long))dlsym(RTLD_DEFAULT, "dispatch_time");
    void *mq = dlsym(RTLD_DEFAULT, "_dispatch_main_q");
    if (daf && dtime && mq) daf(dtime(0, 2000000000LL), mq, ctx, vl_tick);
}
/* D-022: ask VideoToolbox directly which codecs this image can decode (interposing does not see
 * calls between dyld-cache images, so the VTDecompressionSessionCreate probe stays silent). */
extern int CMVideoFormatDescriptionCreate(void *, unsigned, int, int, void *, void **);
extern void VTDecompressionSessionInvalidate(void *);
extern int VTDecompressionSessionCreate(void *, void *, void *, void *, const void *, void **);
static void vt_dummy_cb(void *a, void *b, int st, unsigned fl, void *img, long long pts_v, int pts_s, unsigned pts_f, long long pts_e, long long d_v, int d_s, unsigned d_f, long long d_e) {}
static void vt_try_codecs(void) {
    static const unsigned cc[] = { 'avc1', 'h263', 'mp4v', 'jpeg', 'hvc1', 'apcn' };
    for (unsigned i = 0; i < sizeof cc / sizeof cc[0]; i++) {
        void *fd = 0, *ses = 0; struct { void *cb; void *ref; } cbr = { (void *)vt_dummy_cb, 0 };
        int r1 = CMVideoFormatDescriptionCreate(0, cc[i], 272, 340, 0, &fd);
        int r2 = fd ? VTDecompressionSessionCreate(0, fd, 0, 0, &cbr, &ses) : -1;
        char c4[5] = { (char)(cc[i] >> 24), (char)(cc[i] >> 16), (char)(cc[i] >> 8), (char)cc[i], 0 };
        g_ln = 0; lb_s("[NGLR] vidlog vt-try "); lb_s(c4); lb_s(" fmt="); lb_d(r1); lb_s(" session="); lb_d(r2); lb_flush();
        if (ses) VTDecompressionSessionInvalidate(ses);   /* one-off test: the two objects leak */
    }
}
/* Face videos fill the screen (D-022 superseded by the H.264 engine, 2026-12-13).  The Motion and
 * Time-Lapse clips are 272x340, the shape of the watch screen, and NanoTimeKit leaves its AVPlayerLayer
 * at the default AVLayerVideoGravityResizeAspect: on a watch fit and fill are the same.  On the
 * 240x432 nano, fit letterboxes the video while the face's own poster/preview fills the screen, so
 * every AVPlayerLayer in Carousel is set to ResizeAspectFill when it gets its player (crops the sides,
 * like the preview).  Probe word "novidfill" keeps Apple's default. */
static IMP g_vf_setplayer; static unsigned g_vf_n;
static void hv_setplayer(id self, SEL c, id player) {
    ((void (*)(id, SEL, id))g_vf_setplayer)(self, c, player);
    id *fill = (id *)dlsym(RTLD_DEFAULT, "AVLayerVideoGravityResizeAspectFill");
    if (player && fill && *fill) {
        MSG(void, id, SEL, id)(self, SELR("setVideoGravity:"), *fill);
        if (g_vf_n++ < 4) { g_ln = 0; lb_s("[NGLR] vidfill: AVPlayerLayer -> ResizeAspectFill"); lb_flush(); }
    }
}
static void install_vidfill(void) {
    Class pl = p_getClass("AVPlayerLayer");
    if (pl) g_vf_setplayer = p_replace(pl, SELR("setPlayer:"), (IMP)hv_setplayer, "v12@0:4@8");
    g_ln = 0; lb_s(g_vf_setplayer ? "[NGLR] vidfill installed (face videos fill the screen)" : "[NGLR] vidfill: AVPlayerLayer not found"); lb_flush();
}
static void avc_log(const char *m, long v) { g_ln = 0; lb_s(m); lb_s(" "); lb_d(v); lb_flush(); }
static void install_vidlog(void) {
    vt_try_codecs();
    dlopen("/System/Library/Frameworks/AVFoundation.framework/AVFoundation", 1);
    Class ic = p_getClass("AVPlayerItem"), pc = p_getClass("AVPlayer");
    g_vl_iurl_o = ic ? p_replace(ic, SELR("initWithURL:"), (IMP)hook_vl_iurl, "@12@0:4@8") : 0;
    g_vl_iasset_o = ic ? p_replace(ic, SELR("initWithAsset:"), (IMP)hook_vl_iasset, "@12@0:4@8") : 0;
    g_vl_pinit_o = pc ? p_replace(pc, SELR("initWithPlayerItem:"), (IMP)hook_vl_pinit, "@12@0:4@8") : 0;
    g_vl_prep_o = pc ? p_replace(pc, SELR("replaceCurrentItemWithPlayerItem:"), (IMP)hook_vl_prep, "v12@0:4@8") : 0;
    g_vl_prate_o = pc ? p_replace(pc, SELR("setRate:"), (IMP)hook_vl_prate, "v12@0:4f8") : 0;
    g_vl_iassetk_o = ic ? p_replace(ic, SELR("initWithAsset:automaticallyLoadedAssetKeys:"), (IMP)hook_vl_iassetk, "@16@0:4@8@12") : 0;
    vl_install_trace();
    Class qp = p_getClass("AVQueuePlayer");
    g_vl_qins_o = qp ? p_replace(qp, SELR("insertItem:afterItem:"), (IMP)hook_vl_qins, "v16@0:4@8@12") : 0;
    Class pv = p_getClass("NTKVideoPlayerView");
    g_vl_pvinit_o = pv ? p_replace(pv, SELR("initWithFrame:"), (IMP)hook_vl_pvinit, "@24@0:4{CGRect={CGPoint=ff}{CGSize=ff}}8") : 0;
    g_vl_pvinit2_o = pv ? p_replace(pv, SELR("init"), (IMP)hook_vl_pvinit2, "@8@0:4") : 0;
    { void **(*cml)(void *, unsigned *) = (void **(*)(void *, unsigned *))dlsym(RTLD_DEFAULT, "class_copyMethodList");
      const char *(*sn)(void *) = (const char *(*)(void *))dlsym(RTLD_DEFAULT, "sel_getName");
      void *(*mn)(void *) = (void *(*)(void *))dlsym(RTLD_DEFAULT, "method_getName");
      static const char *const cls[] = { "NTKVideoPlayerView", "NTKAVListingFaceBaseView", "NTKVideoFaceView", "NTKVideoListing", "NTKVideoListingFactory", "NTKTimelapseListingFactory" };
      for (unsigned c = 0; cml && c < sizeof cls / sizeof cls[0]; c++) {
          void *k = p_getClass(cls[c]); unsigned cnt = 0; void **ml = k ? cml(k, &cnt) : 0;
          g_ln = 0; lb_s("[NGLR] vidlog methods "); lb_s(cls[c]); lb_s(k ? ":" : ": (no class)");
          for (unsigned i = 0; ml && i < cnt; i++) { lb_s(" "); lb_s(sn(mn(ml[i]))); if (g_ln > 400) { lb_flush(); g_ln = 0; lb_s("[NGLR] vidlog methods+"); } }
          lb_flush(); } }
    g_ln = 0; lb_s("[NGLR] vidlog installed item "); lb_d(g_vl_iurl_o != 0); lb_d(g_vl_iasset_o != 0); lb_s(" player "); lb_d(g_vl_pinit_o != 0); lb_d(g_vl_prep_o != 0); lb_d(g_vl_prate_o != 0); lb_flush();
    vl_tick(0);
}

/* ---- vidfix (default; "novidfix" turns it off): D-020.  The Motion and Time-Lapse faces stayed
 * black because -[NTKVideo videoURL] returned nil.  It appends "-compact" only when
 * NTKDeviceIsCompact() (= -[UIDevice puic_deviceVariant] == 0), and on this 240x432 screen
 * PepperUICore reports 1 (42 mm, F-024), which we keep for layout.  This Watch1,1 (38 mm) image
 * ships only the -compact videos (250 of 250 in NanoTimeKitAssets.bundle), so the 42 mm name finds
 * nothing.  When the original finds nothing, repeat its own lookup with the 38 mm name, in the
 * same bundle, .m4v then .mov.  Nothing is invented: a URL comes back only if the file exists. */
static IMP g_vf_url_o;
static unsigned g_vf_n;
static id vf_str(const char *c) { return (id)MSG(id, id, SEL, const char *)((id)p_getClass("NSString"), SELR("stringWithUTF8String:"), c); }
static id hook_vf_url(id self, SEL c) {
    id r = ((id (*)(id, SEL))g_vf_url_o)(self, c);
    if (r) return r;
    id name = MSG(id, id, SEL, id)(self, SELR("valueForKey:"), vf_str("name"));
    id bun = MSG(id, id, SEL, id)(self, SELR("valueForKey:"), vf_str("bundle"));
    if (!name || !bun) return r;
    /* Motion names carry no size; Time-Lapse names end in -regular (42 mm) where the 38 mm
     * file ends in -compact (timelapse-MackLake-019-regular -> ...-019-compact.mov). */
    id cn;
    if (MSG(signed char, id, SEL, id)(name, SELR("hasSuffix:"), vf_str("-compact"))) cn = name;
    else if (MSG(signed char, id, SEL, id)(name, SELR("hasSuffix:"), vf_str("-regular")))
        cn = MSG(id, id, SEL, id)(MSG(id, id, SEL, long)(name, SELR("substringToIndex:"), MSG(long, id, SEL)(name, SELR("length")) - 8),
                                  SELR("stringByAppendingString:"), vf_str("-compact"));
    else cn = MSG(id, id, SEL, id)(name, SELR("stringByAppendingString:"), vf_str("-compact"));
    static const char *const ext[] = { "m4v", "mov" };
    for (int i = 0; i < 2 && !r; i++)
        r = MSG(id, id, SEL, id, id)(bun, SELR("URLForResource:withExtension:"), cn, vf_str(ext[i]));
    if (g_vf_n++ < 12) { g_ln = 0; lb_s("[NGLR] vidfix "); lb_s(ud_str(cn)); lb_s(r ? " -> found" : " -> not in bundle"); lb_flush(); }
    return r;
}
static void install_vidfix(void) {
    Class v = p_getClass("NTKVideo");
    g_vf_url_o = v ? p_replace(v, SELR("videoURL"), (IMP)hook_vf_url, "@8@0:4") : 0;
    if (v) lg(g_vf_url_o ? "vidfix armed (-[NTKVideo videoURL] falls back to the 38 mm -compact asset)" : "vidfix: videoURL not found");
}

static void install_wdlog(void) {
    Class h = p_getClass("IOSSHLTransactionWatchdogHandler"), w = p_getClass("IOSSHLWorkspace");
    g_wd_fire_o = h ? p_replace(h, SELR("watchdogFiredForTransaction:"), (IMP)hook_wd_fire, "v12@0:4@8") : 0;
    g_ws_fire_o = w ? p_replace(w, SELR("watchdogFired:"), (IMP)hook_ws_fire, "v12@0:4@8") : 0;
    g_ln = 0; lb_s("[NGLR] wdlog installed handler "); lb_d(g_wd_fire_o != 0); lb_s(" workspace "); lb_d(g_ws_fire_o != 0); lb_flush();
}

static void install_crownlog(void) {
    dlopen("/System/Library/PrivateFrameworks/PepperUICore.framework/PepperUICore", 1);
    Class c = p_getClass("PUICCrownInputSequencer");
    g_crown_upd_o = c ? p_replace(c, SELR("updateWithCrownInputEvent:"), (IMP)hook_crown_upd, "v12@0:4@8") : 0;
    Class lvc = p_getClass("CSLLauncherViewController");
    g_lv_wheel_o = lvc ? p_replace(lvc, SELR("_wheelChangedWithEvent:"), (IMP)hook_lv_wheel, "v12@0:4@8") : 0;
    { Class zs = p_getClass("CSLLauncherStandardZoomSequencer"), zt = p_getClass("CSLLauncherZoomTransaction");
      g_zs_odc_o = zs ? p_replace(zs, SELR("crownInputSequencerOffsetDidChange:"), (IMP)hook_zs_odc, "v12@0:4@8") : 0;
      g_zs_spring_o = zs ? p_replace(zs, SELR("updateCurrentSpringForZoom:"), (IMP)hook_zs_spring, "v12@0:4f8") : 0;
      g_zs_rtf_o = zs ? p_replace(zs, SELR("resistanceTimerFired:"), (IMP)hook_zs_rtf, "v12@0:4@8") : 0;
      g_zs_art_o = zs ? p_replace(zs, SELR("animatorReachedTarget"), (IMP)hook_zs_art, "v8@0:4") : 0;
      g_zs_cws_o = zs ? p_replace(zs, SELR("completeWithSnap"), (IMP)hook_zs_cws, "v8@0:4") : 0;
      g_zs_cpl_o = zs ? p_replace(zs, SELR("complete"), (IMP)hook_zs_cpl, "v8@0:4") : 0;
      g_zs_setzoom_o = zs ? p_replace(zs, SELR("setZoom:updateCrownSequencer:"), (IMP)hook_zs_setzoom, "v16@0:4f8B12") : 0;
      g_zt_update_o = zt ? p_replace(zt, SELR("zoomSequencer:updateZoom:"), (IMP)hook_zt_update, "v16@0:4@8f12") : 0;
      g_zt_begin_o = zt ? p_replace(zt, SELR("zoomSequencer:willBegin:"), (IMP)hook_zt_begin, "v16@0:4@8B12") : 0;
      g_zt_done_o = zt ? p_replace(zt, SELR("zoomSequencer:didComplete:"), (IMP)hook_zt_done, "v16@0:4@8B12") : 0; }
    g_lv_zoom_o = lvc ? p_replace(lvc, SELR("dispatchZoomNavigationRequestWithBundleIdentifier:interactive:"), (IMP)hook_lv_zoom, "v16@0:4@8B12") : 0;
    Class ua = p_getClass("UIApplication");
    g_app_send_o = ua ? p_replace(ua, SELR("sendEvent:"), (IMP)hook_app_send, "v12@0:4@8") : 0;
    Class fv = p_getClass("NTKFaceView");
    g_fv_wheel_o = fv ? p_replace(fv, SELR("_wheelChangedWithEvent:"), (IMP)hook_fv_wheel, "v12@0:4@8") : 0;
    { void **(*cml)(void *, unsigned *) = (void **(*)(void *, unsigned *))dlsym(RTLD_DEFAULT, "class_copyMethodList");
      const char *(*sn)(void *) = (const char *(*)(void *))dlsym(RTLD_DEFAULT, "sel_getName");
      void *(*mn)(void *) = (void *(*)(void *))dlsym(RTLD_DEFAULT, "method_getName");
      void *cs = p_getClass("PUICCrownInputSequencer"); unsigned cnt = 0;
      void **ml = cs && cml ? cml(cs, &cnt) : 0;
      g_ln = 0; lb_s("[NGLR] crownlog PUICCrownInputSequencer methods:");
      for (unsigned k = 0; ml && k < cnt; k++) { lb_s(" "); lb_s(sn(mn(ml[k]))); if (g_ln > 400) { lb_flush(); g_ln = 0; lb_s("[NGLR] crownlog ..."); } }
      lb_flush(); }
    { Class cq = p_getClass("PUICCrownInputSequencer");
      if (cq) {
        g_sq_dlf_o = p_replace(cq, SELR("_displayLinkFired:"), (IMP)hook_sq_dlf, "v12@0:4@8");
        g_sq_udl_o = p_replace(cq, SELR("_updateDisplayLink"), (IMP)hook_sq_udl, "v8@0:4");
        g_sq_nobs_o = p_replace(cq, SELR("_notifyObserversOfOffsetChange"), (IMP)hook_sq_nobs, "v8@0:4");
        g_sq_setoff_o = p_replace(cq, SELR("_setOffset:notifyDelegate:suppressIndicatorVisibilityChanges:"), (IMP)hook_sq_setoff, "v20@0:4d8B16B20");
        g_sq_upd_o = p_replace(cq, SELR("_updateOffsetWithRotationalDelta:eventSourceTimestamp:adjustForCrownOrientation:"), (IMP)hook_sq_upd, "v28@0:4d8d16B24");
        g_sq_ndl_o = p_replace(cq, SELR("_needsDisplayLink"), (IMP)hook_sq_ndl, "B8@0:4");
      } }
    lg(g_crown_upd_o ? "crownlog armed (PUICCrownInputSequencer updateWithCrownInputEvent:)" : "crownlog: sequencer not found");
}
/* ---- svclog (flag 67108864): F-026.  Which mach services the app keeps asking for.  dyld applies
 * the __interpose pairs of an inserted library to every image; the wrappers only log when the flag
 * is set: the first 3 lookups of each name, then every 64th, with the running count and result. */
typedef unsigned int sv_port;
extern void *xpc_connection_create_mach_service(const char *, void *, unsigned long long);
extern int bootstrap_look_up(sv_port, const char *, sv_port *);
static int g_svclog;
static struct { const char *n; char buf[64]; unsigned cnt; } g_sv[48]; static int g_nsv;
static void sv_note(const char *via, const char *name, long res) {
    if (!g_svclog || !name) return;
    int i; for (i = 0; i < g_nsv; i++) if (strcmp(g_sv[i].buf, name) == 0) break;
    if (i == g_nsv) { if (g_nsv >= 48) return; strncpy(g_sv[i].buf, name, 63); g_nsv++; }
    unsigned c = ++g_sv[i].cnt;
    if (c > 3 && (c & 63)) return;
    g_ln = 0; lb_s("[NGLR] svclog "); lb_s(via); lb_s(" "); lb_s(name); lb_s(" #"); lb_d((long)c); lb_s(" -> "); lb_d(res); lb_flush();
}
static void *sv_xpc(const char *name, void *q, unsigned long long fl) {
    void *r = xpc_connection_create_mach_service(name, q, fl); sv_note("xpc", name, r ? 0 : -1); return r; }
static int sv_bs(sv_port bp, const char *name, sv_port *sp) {
    int r = bootstrap_look_up(bp, name, sp); sv_note("bootstrap", name, r); return r; }
/* F-031: with assetsd up, launchd and Carousel spin together.  Count XPC sends per connection name
 * (first 2 of each, then every 128th) to see which connection the app hammers. */
extern void xpc_connection_send_message(void *, void *);
extern void xpc_connection_send_message_with_reply(void *, void *, void *, void *);
extern void *xpc_connection_send_message_with_reply_sync(void *, void *);
extern const char *xpc_connection_get_name(void *);
extern void xpc_connection_cancel(void *);
static struct { char buf[64]; unsigned cnt; } g_sx[48]; static int g_nsx;
static void sx_note(const char *via, void *c) {
    if (!g_svclog || !c) return;
    const char *name = xpc_connection_get_name(c); if (!name) name = "(anon)";
    int i; for (i = 0; i < g_nsx; i++) if (strcmp(g_sx[i].buf, name) == 0) break;
    if (i == g_nsx) { if (g_nsx >= 48) return; strncpy(g_sx[i].buf, name, 63); g_nsx++; }
    unsigned n = ++g_sx[i].cnt;
    if (n > 2 && (n & 127)) return;
    g_ln = 0; lb_s("[NGLR] svclog "); lb_s(via); lb_s(" "); lb_s(name); lb_s(" #"); lb_d((long)n); lb_flush();
}
static void sx_send(void *c, void *m) { sx_note("send", c); xpc_connection_send_message(c, m); }
static void sx_sendr(void *c, void *m, void *q, void *h) { sx_note("sendr", c); xpc_connection_send_message_with_reply(c, m, q, h); }
static void *sx_sends(void *c, void *m) { sx_note("sends", c); return xpc_connection_send_message_with_reply_sync(c, m); }
static void sx_cancel(void *c) { sx_note("cancel", c); xpc_connection_cancel(c); }
/* vidlog: does VideoToolbox find a decoder for the face video (D-022)? */
extern int VTDecompressionSessionCreate(void *, void *, void *, void *, const void *, void **);
extern unsigned CMFormatDescriptionGetMediaSubType(void *);
static int vt_create(void *a, void *fd, void *spec, void *attr, const void *cb, void **out) {
    int r = VTDecompressionSessionCreate(a, fd, spec, attr, cb, out);
    if (g_vidlog) { unsigned t = fd ? CMFormatDescriptionGetMediaSubType(fd) : 0; char cc[5] = { (char)(t >> 24), (char)(t >> 16), (char)(t >> 8), (char)t, 0 };
        g_ln = 0; lb_s("[NGLR] vidlog VTDecompressionSessionCreate "); lb_s(cc); lb_s(" -> "); lb_d(r); lb_flush(); }
    return r;
}
__attribute__((used, section("__DATA,__interpose"))) static const struct { const void *rep, *orig; } g_sv_interpose[] = {
    { (const void *)vt_create, (const void *)VTDecompressionSessionCreate },
    { (const void *)sv_xpc, (const void *)xpc_connection_create_mach_service },
    { (const void *)sv_bs,  (const void *)bootstrap_look_up },
    { (const void *)sx_send,   (const void *)xpc_connection_send_message },
    { (const void *)sx_sendr,  (const void *)xpc_connection_send_message_with_reply },
    { (const void *)sx_sends,  (const void *)xpc_connection_send_message_with_reply_sync },
    { (const void *)sx_cancel, (const void *)xpc_connection_cancel },
};
/* ---- zoomprobe (flag 33554432): F-027.  The honeycomb stays frozen half-way through the
 * face -> icons zoom.  CSLIconFieldZoomAnimator is a spring stepped by a display link; log each
 * start, finish and (sampled) tick with current/target value, to see whether ticks stop or the
 * spring never converges. */
static IMP g_zp_fire_o, g_zp_start_o, g_zp_stop_o, g_zp_fin_o;
static unsigned g_zp_ticks;
static double (*zp_now)(void);
static void zp_log(const char *what, id self) {
    float cur = MSG(float, id, SEL)(self, SELR("currentValue"));
    float tgt = MSG(float, id, SEL)(self, SELR("targetValue"));
    float vel = MSG(float, id, SEL)(self, SELR("currentVelocity"));
    if (!zp_now) zp_now = (double (*)(void))dlsym(RTLD_DEFAULT, "CACurrentMediaTime");
    g_ln = 0; lb_s("[NGLR] zoomprobe "); lb_s(what); lb_s(" ticks "); lb_d(g_zp_ticks);
    lb_s(" cur*1000 "); lb_d((long)(cur * 1000)); lb_s(" tgt*1000 "); lb_d((long)(tgt * 1000));
    lb_s(" vel*1000 "); lb_d((long)(vel * 1000)); lb_s(" t_ms "); lb_d(zp_now ? (long)(zp_now() * 1000) : -1); lb_flush();
}
static void hook_zp_fire(id self, SEL cmd, id link) {
    ++g_zp_ticks;
    if (g_zp_ticks <= 6 || g_zp_ticks % 30 == 0) zp_log("tick", self);
    ((void (*)(id, SEL, id))g_zp_fire_o)(self, cmd, link);
}
static void hook_zp_start(id self, SEL cmd) { zp_log("start", self); ((void (*)(id, SEL))g_zp_start_o)(self, cmd); }
static void hook_zp_stop(id self, SEL cmd) { zp_log("stop", self); ((void (*)(id, SEL))g_zp_stop_o)(self, cmd); }
static void hook_zp_fin(id self, SEL cmd) { zp_log("finish", self); ((void (*)(id, SEL))g_zp_fin_o)(self, cmd); }
static IMP g_zp_hlinit_o, g_zp_hlupd_o;
static id hook_zp_hlinit(id self, SEL cmd, float d) {
    g_ln = 0; lb_s("[NGLR] zoomprobe "); lb_s(ud_str(MSG(id, id, SEL)(MSG(id, id, SEL)(self, SELR("class")), SELR("description"))));
    lb_s(" initWithDefaultPixelDiameter*100 "); lb_d((long)(d * 100)); lb_flush();
    return ((id (*)(id, SEL, float))g_zp_hlinit_o)(self, cmd, d);
}
typedef struct { float w, h; } zp_size;
static void zp_bbox(const char *what, id img);
static IMP g_zp_icon_o, g_zp_resize_o;
static void zp_img(const char *what, id img) {
    static int n; if (++n > 16) return;
    zp_size z = img ? MSG(zp_size, id, SEL)(img, SELR("size")) : (zp_size){ -1, -1 };
    float sc = img ? MSG(float, id, SEL)(img, SELR("scale")) : -1;
    g_ln = 0; lb_s("[NGLR] zoomprobe icon "); lb_s(what); lb_s(" size "); lb_d((long)z.w); lb_s("x"); lb_d((long)z.h); lb_s(" scale*100 "); lb_d((long)(sc * 100)); lb_flush();
}
static id hook_zp_icon(id cls, SEL cmd, id app, signed char ph) {
    id r = ((id (*)(id, SEL, id, signed char))g_zp_icon_o)(cls, cmd, app, ph);
    zp_img("iconImageForApplication ->", r); zp_bbox("generator out", r); return r;
}
static id hook_zp_resize(id cls, SEL cmd, id img, zp_size ns) {
    zp_img("resizeImage in", img);
    g_ln = 0; lb_s("[NGLR] zoomprobe icon resize newSize*100 "); lb_d((long)(ns.w * 100)); lb_s("x"); lb_d((long)(ns.h * 100)); lb_flush();
    id r = ((id (*)(id, SEL, id, zp_size))g_zp_resize_o)(cls, cmd, img, ns);
    zp_img("resizeImage out", r); return r;
}
static IMP g_zp_vset_o, g_zp_aset_o;
static void zp_bbox(const char *what, id img) {
    static int n; if (++n > 24 || !img) return;
    zp_size z = MSG(zp_size, id, SEL)(img, SELR("size")); float sc = MSG(float, id, SEL)(img, SELR("scale"));
    void *ct = (void *)MSG(id, id, SEL)(img, SELR("CGImage"));
    static unsigned long (*cgw)(void *), (*cgh)(void *), (*bpr)(void *), (*bpp)(void *); static void *(*cdp)(void *), *(*cpc)(void *); static const unsigned char *(*cbp)(void *); static void (*cfr)(void *);
    if (!cgw) { cgw = dlsym(RTLD_DEFAULT, "CGImageGetWidth"); cgh = dlsym(RTLD_DEFAULT, "CGImageGetHeight"); bpr = dlsym(RTLD_DEFAULT, "CGImageGetBytesPerRow"); bpp = dlsym(RTLD_DEFAULT, "CGImageGetBitsPerPixel");
                cdp = dlsym(RTLD_DEFAULT, "CGImageGetDataProvider"); cpc = dlsym(RTLD_DEFAULT, "CGDataProviderCopyData"); cbp = dlsym(RTLD_DEFAULT, "CFDataGetBytePtr"); cfr = dlsym(RTLD_DEFAULT, "CFRelease"); }
    long w = ct ? (long)cgw(ct) : -1, h = ct ? (long)cgh(ct) : -1, x0 = 9999, x1 = -1;
    void *dat = ct ? cpc(cdp(ct)) : 0; const unsigned char *px = dat ? cbp(dat) : 0;
    if (px && bpp(ct) == 32) for (long y = h / 2, x = 0; x < w; x++) { const unsigned char *q = px + y * (long)bpr(ct) + x * 4; if (q[0] | q[1] | q[2] | q[3]) { if (x < x0) x0 = x; x1 = x; } }
    if (dat) cfr(dat);
    g_ln = 0; lb_s("[NGLR] zoomprobe icon "); lb_s(what); lb_s(" "); lb_s(ud_str(MSG(id, id, SEL)(MSG(id, id, SEL)(img, SELR("class")), SELR("description"))));
    lb_s(" size "); lb_d((long)z.w); lb_s(" scale*100 "); lb_d((long)(sc * 100)); lb_s(" px "); lb_d(w); lb_s("x"); lb_d(h); lb_s(" midrow opaque "); lb_d(x0); lb_s(".."); lb_d(x1); lb_flush();
}
static void hook_zp_vset(id self, SEL cmd, id icon) { zp_bbox("view setIcon:", icon);
    { static int n; if (icon && MSG(float, id, SEL)(icon, SELR("scale")) == 1.0f && ++n <= 4) {
        g_ln = 0; lb_s("[NGLR] zoomprobe icon setIcon scale1 caller lr=0x"); lb_x((unsigned long)__builtin_return_address(0));
        static void *(*gih)(unsigned); if (!gih) gih = dlsym(RTLD_DEFAULT, "_dyld_get_image_header"); lb_s(" exe=0x"); lb_x(gih ? (unsigned long)gih(0) : 0);
        struct { const char *fn; void *fb; const char *sn; void *sa; } di = {0}; static int (*dla)(const void *, void *); if (!dla) dla = dlsym(RTLD_DEFAULT, "dladdr");
        if (dla && dla(__builtin_return_address(0), &di)) { lb_s(" in "); lb_s(di.fn ? di.fn : "?"); lb_s(" base=0x"); lb_x((unsigned long)di.fb); lb_s(" sym "); lb_s(di.sn ? di.sn : "?"); }
        lb_flush(); } } ((void (*)(id, SEL, id))g_zp_vset_o)(self, cmd, icon); }
static void hook_zp_aset(id self, SEL cmd, id icon) { zp_bbox("app setIcon:", icon); ((void (*)(id, SEL, id))g_zp_aset_o)(self, cmd, icon); }
static void install_zoomprobe(void) {
    Class c = p_getClass("CSLIconFieldZoomAnimator");
    if (!c) { lg("zoomprobe: no CSLIconFieldZoomAnimator"); return; }
    g_zp_fire_o = p_replace(c, SELR("animatorDisplayLinkFired:"), (IMP)hook_zp_fire, "v12@0:4@8");
    g_zp_start_o = p_replace(c, SELR("startAnimator"), (IMP)hook_zp_start, "v8@0:4");
    g_zp_stop_o = p_replace(c, SELR("stopAnimator"), (IMP)hook_zp_stop, "v8@0:4");
    g_zp_fin_o = p_replace(c, SELR("finishAnimating"), (IMP)hook_zp_fin, "v8@0:4");
    Class hl = p_getClass("CSLHexLayout");
    if (hl) g_zp_hlinit_o = p_replace(hl, SELR("initWithDefaultPixelDiameter:"), (IMP)hook_zp_hlinit, "@12@0:4f8");
    Class iv = p_getClass("CSLUIApplicationIconView"), ca = p_getClass("CSLUICarouselApplication");
    if (iv) g_zp_vset_o = p_replace(iv, SELR("setIcon:"), (IMP)hook_zp_vset, "v12@0:4@8");
    if (ca) g_zp_aset_o = p_replace(ca, SELR("setIcon:"), (IMP)hook_zp_aset, "v12@0:4@8");
    Class ig = p_getClass("CSLUIApplicationIconGenerator");
    if (ig) { Class igm = p_objGetClass((id)ig);
        g_zp_icon_o = p_replace(igm, SELR("iconImageForApplication:placeholder:"), (IMP)hook_zp_icon, "@16@0:4@8B12");
        g_zp_resize_o = p_replace(igm, SELR("resizeImage:newSize:"), (IMP)hook_zp_resize, "@20@0:4@8{CGSize=ff}12"); }
    lg("zoomprobe installed");
}


static void install_hexpack(void) {
    hp_atan2 = (double (*)(double, double))dlsym(RTLD_DEFAULT, "atan2");
    Class st = p_getClass("CSLIconPositionsStore");
    if (st) {
        orig_hp_load = (__typeof__(orig_hp_load))p_replace(st, SELR("loadPositions"), (IMP)hook_hp_load, "@8@0:4");
        orig_hp_def = (__typeof__(orig_hp_def))p_replace(st, SELR("loadDefaultPositions"), (IMP)hook_hp_def, "@8@0:4");
    }
    lg(orig_hp_load && orig_hp_def ? "hexpack installed (compact honeycomb)" : "hexpack: CSLIconPositionsStore methods missing");
}

/* anim=NN: shorten animations in Carousel.  Measured on the 13V604 release shim
 * (trace1): CAAnimation -setDuration: is called on CASpringAnimation instances with
 * 400/506 ms while the face redraws; CATransaction +setAnimationDuration: was not
 * called on this path.  Both are wrapped so the knob covers either route. */
static int g_anim_dur_logged;
static IMP g_anim_dur_o, g_anim_tx_dur_o;
static void hook_anim_dur(id self, SEL cmd, double d)
{
    double orig = d;
    if (g_anim_pct > 0 && d > 0.0 && d < 3600.0)
        d = d * (double)g_anim_pct / 100.0;
    if (!g_anim_dur_logged++) {
        g_ln = 0; lb_s("[NGLR] animdur first -setDuration ms "); lb_d((long)(orig * 1000.0 + 0.5));
        lb_s(" -> "); lb_d((long)(d * 1000.0 + 0.5)); lb_flush();
    }
    ((void (*)(id, SEL, double))g_anim_dur_o)(self, cmd, d);
}
static void hook_anim_tx_dur(id self, SEL cmd, double d)
{
    if (g_anim_pct > 0 && d > 0.0 && d < 3600.0)
        d = d * (double)g_anim_pct / 100.0;
    ((void (*)(id, SEL, double))g_anim_tx_dur_o)(self, cmd, d);
}
static void install_animdur(void)
{
    Class ac = p_getClass("CAAnimation"), tc = p_getClass("CATransaction");
    if (ac) g_anim_dur_o = p_replace(ac, SELR("setDuration:"), (IMP)hook_anim_dur, "v16@0:4d8");
    if (tc) g_anim_tx_dur_o = p_replace(p_objGetClass((id)tc), SELR("setAnimationDuration:"), (IMP)hook_anim_tx_dur, "v16@0:4d8");
    g_ln = 0; lb_s("[NGLR] animdur pct "); lb_d(g_anim_pct);
    lb_s(" CAAnimation "); lb_s(g_anim_dur_o ? "ok" : "missing");
    lb_s(" CATransaction "); lb_s(g_anim_tx_dur_o ? "ok" : "missing"); lb_flush();
}

/* fps=NN: cap CADisplayLink in Carousel.  The 13V604 face creates a CADisplayLink
 * whose target is SKDisplayLink; frameInterval N means one callback every N vsyncs
 * (N=2 -> 30 fps, 3 -> 20 fps on the 60 Hz grid). */
static int g_dl_fps_n;
static IMP g_dl_fps_o;
static id hook_dl_fps(id cls, SEL cmd, id target, SEL action)
{
    id link = ((id (*)(id, SEL, id, SEL))g_dl_fps_o)(cls, cmd, target, action);
    if (link && g_fps_cap > 0) {
        long iv = (60 + g_fps_cap / 2) / g_fps_cap;
        if (iv < 1) iv = 1;
        MSG(void, id, SEL, long)(link, SELR("setFrameInterval:"), iv);
        if (g_dl_fps_n++ < 6) {
            g_ln = 0; lb_s("[NGLR] fpscap link #"); lb_d(g_dl_fps_n);
            lb_s(" target "); lb_s(target && p_objGetClass && p_className ? p_className(p_objGetClass(target)) : "?");
            lb_s(" fps "); lb_d(g_fps_cap); lb_s(" interval "); lb_d((long)iv); lb_flush();
        }
    }
    return link;
}
static void install_fpscap(void)
{
    Class dl = p_getClass("CADisplayLink");
    if (dl) g_dl_fps_o = p_replace(p_objGetClass((id)dl), SELR("displayLinkWithTarget:selector:"), (IMP)hook_dl_fps, "@16@0:4@8:12");
    g_ln = 0; lb_s("[NGLR] fpscap fps "); lb_d(g_fps_cap); lb_s(" CADisplayLink ");
    lb_s(g_dl_fps_o ? "ok" : "missing"); lb_flush();
}

static void warm_xpc_once(void *ctx) {
    (void)ctx;
    void *mq = dlsym((void *)-2, "_dispatch_main_q");
    void (*resume)(void *) = (void (*)(void *))dlsym((void *)-2, "xpc_connection_resume");
    if (!mq || !resume) {
        ngl_logf_once("warmxpc-miss", "[NGL] warmxpc: missing queue or resume");
        return;
    }
    void *c1 = xpc_connection_create_mach_service("com.apple.calaccessd", mq, 0);
    void *c2 = xpc_connection_create_mach_service("com.apple.medialibraryd.xpc", mq, 0);
    void *c3 = xpc_connection_create_mach_service("com.apple.calaccessd.xpc", mq, 0);
    extern void xpc_connection_set_event_handler(void *, void (^)(void *));
    void *(*mkdict)(void *, void *, unsigned long) = (void *(*)(void *, void *, unsigned long))dlsym((void *)-2, "xpc_dictionary_create");
    void (*sendmsg)(void *, void *) = (void (*)(void *, void *))dlsym((void *)-2, "xpc_connection_send_message");
    if (c1) { xpc_connection_set_event_handler(c1, ^(void *ev) { (void)ev; }); resume(c1); }
    if (c2) { xpc_connection_set_event_handler(c2, ^(void *ev) { (void)ev; }); resume(c2); }
    if (c3) { xpc_connection_set_event_handler(c3, ^(void *ev) { (void)ev; }); resume(c3); }
    if (mkdict && sendmsg) {
        void *m = mkdict(0, 0, 0);
        if (m) { if (c1) sendmsg(c1, m); if (c2) sendmsg(c2, m); if (c3) sendmsg(c3, m); }
    }
    ngl_logf_once("warmxpc-created", "[NGL] warmxpc: connections created");
    ngl_logf_once("warmxpc-resumed", "[NGL] warmxpc: connections resumed");
}

/* Photos guard: with tccd + assetsd but no paired iPhone, NanoPhotos' locket
 * observer keeps reconnecting to com.apple.nanophotos.progress and makes
 * Carousel/launchd spin.  Stop that notification handler; local faces stay. */
static IMP g_npto_sync_o;
static void hook_npto_sync(id self, SEL cmd) { (void)self; (void)cmd; }
static void install_photosguard(void) {
    Class c = p_getClass("NPTOLocketSyncObserver");
    if (!c) { lg("photosguard: class not found"); return; }
    g_npto_sync_o = p_replace(c, SELR("_syncNotificationHandler"), (IMP)hook_npto_sync, "v@:");
    lg(g_npto_sync_o ? "photosguard: _syncNotificationHandler disabled" : "photosguard: method not found");
}

static void trigger_tcc_on_calendar(void) {
    {
        int fd = p_open("/tmp/n31_tcc_on", 0x601, 0666);
        if (fd >= 0) { p_write(fd, "1", 1); p_close(fd); lg("dyn tcc: trigger file written"); }
    }
    {
        int (*acc)(const char *, int) = (int (*)(const char *, int))dlsym((void *)-2, "access");
        int (*uslp)(unsigned) = (int (*)(unsigned))dlsym((void *)-2, "usleep");
        for (int i = 0; acc && i < 100; i++) {
            if (acc("/tmp/n31_tcc_ready", 0) == 0) break;
            if (uslp) uslp(100000);
        }
        if (uslp) uslp(500000);
    }
}

static void (*g_cal_vwa_orig)(id, SEL, signed char);
static void hook_cal_view_will_appear(id self, SEL cmd, signed char animated) {
    id app = MSG(id, id, SEL)((id)p_getClass("UIApplication"), SELR("sharedApplication"));
    long st = app ? MSG(long, id, SEL)(app, SELR("applicationState")) : 2;
    if (st == 0) trigger_tcc_on_calendar();
    if (g_cal_vwa_orig) ((void (*)(id, SEL, signed char))g_cal_vwa_orig)(self, cmd, animated);
}
static void install_cal_trigger_hook(void) {
    Class vc = p_getClass("UIViewController");
    if (!vc) { lg("dyn tcc: UIViewController missing"); return; }
    g_cal_vwa_orig = (void (*)(id, SEL, signed char))p_replace(vc, SELR("viewWillAppear:"), (IMP)hook_cal_view_will_appear, "v12@0:4c8");
    lg(g_cal_vwa_orig ? "dyn tcc: viewWillAppear hook installed" : "dyn tcc: viewWillAppear hook failed");
}

static void install_cal_foreground_observer(void) {
    Class nc = p_getClass("NSNotificationCenter");
    if (!nc || !p_msg) { lg("dyn tcc: NSNotificationCenter missing"); return; }
    id center = ((id (*)(id, SEL))p_msg)((id)nc, SELR("defaultCenter"));
    id name = 0;
    void **gp = (void **)dlsym((void *)-2, "UIApplicationWillEnterForegroundNotification");
    if (gp && *gp) name = (id)*gp;
    if (!name) {
        Class sc = p_getClass("NSString");
        if (sc) name = ((id (*)(id, SEL, const char *))p_msg)((id)sc, SELR("stringWithUTF8String:"), "UIApplicationWillEnterForegroundNotification");
    }
    if (!center || !name) { lg("dyn tcc: foreground notification unavailable"); return; }
    void (^blk)(id) = ^(id n) { (void)n; trigger_tcc_on_calendar(); };
    void (*add)(id, SEL, id, id, id, void (^)(id)) = (void (*)(id, SEL, id, id, id, void (^)(id)))p_msg;
    add(center, SELR("addObserverForName:object:queue:usingBlock:"), name, 0, 0, blk);
    lg("dyn tcc: foreground observer installed");
}

__attribute__((constructor)) static void ng_route_init(void) {
    RS(p_open, "open"); RS(p_write, "write"); RS(p_read, "read"); RS(p_close, "close");
    if (!p_open || !p_read || !p_close || !p_write) return;
    const char *(*gp)(void) = (const char *(*)(void))dlsym(RTLD_DEFAULT, "getprogname");
    const char *pn = gp ? gp() : NULL;
    if (pn && streq(pn, "backboardd")) {
        int bf = flag_on();
        if (bf & 64) g_con = p_open("/dev/console", 1 /* O_WRONLY */, 0);
        if (bf & 64) install_bbsw();
        return;
    }
    int flags = flag_on();
    if (pn) {
        RS(p_getClass, "objc_getClass"); RS(p_sel, "sel_registerName"); RS(p_objGetClass, "object_getClass");
        RS(p_replace, "class_replaceMethod"); RS(p_msg, "objc_msgSend");
        g_orb_carousel = streq(pn, "Carousel") ? 1 : 0;
        if (!(flags & 256)) {
            install_orblp(0);   /* every injected process, Carousel included; logging hooks come later */
            if (streq(pn, "NanoCalendar")) { trigger_tcc_on_calendar(); install_icsimport(); install_cal_trigger_hook(); install_cal_foreground_observer(); }
        }
        /* uidump is a measurement tool: keep it available even when orblp is disabled. */
        if (flags & 2097152) install_uidump();
    }
    if (!pn || !streq(pn, "Carousel")) return;
    if (!flags && g_anim_pct <= 0) return;

    RS(p_getpid, "getpid"); RS(p_mprotect, "mprotect"); RS(p_dflush, "sys_dcache_flush"); RS(p_iflush, "sys_icache_invalidate");
    RS(p_key_create, "pthread_key_create"); RS(p_getspecific, "pthread_getspecific"); RS(p_setspecific, "pthread_setspecific");
    RS(p_pthread_self, "pthread_self"); RS(p_pthread_main_np, "pthread_main_np");
    RS(p_mutex_lock, "pthread_mutex_lock"); RS(p_mutex_unlock, "pthread_mutex_unlock");
    RS(p_msg, "objc_msgSend"); RS(p_msgSuper, "objc_msgSendSuper"); RS(p_getClass, "objc_getClass"); RS(p_sel, "sel_registerName");
    RS(p_selName, "sel_getName"); RS(p_superclass, "class_getSuperclass"); RS(p_objGetClass, "object_getClass");
    RS(p_copyMethods, "class_copyMethodList"); RS(p_methName, "method_getName"); RS(p_methTypes, "method_getTypeEncoding");
    RS(p_replace, "class_replaceMethod"); RS(p_retain, "objc_retain"); RS(p_release, "objc_release"); RS(p_free, "free"); RS(p_malloc, "malloc");
    RS(p_dispatch_async_f, "dispatch_async_f"); p_main_q = dlsym(RTLD_DEFAULT, "_dispatch_main_q");

    g_con = p_open("/dev/console", 1 /* O_WRONLY */, 0);
    g_logfd = p_open("/var/mobile/ng_route.log", 0x0001 | 0x0200 | 0x0400 /* WRONLY|CREAT|TRUNC */, 0644);
    lgd("ng_route active in Carousel, pid ", p_getpid ? p_getpid() : -1);

    if (!p_mprotect || !p_key_create || !p_getspecific || !p_setspecific || !p_msg || !p_msgSuper || !p_replace || !p_copyMethods || !p_retain || !p_release || !p_malloc) {
        lg("a required libSystem/objc symbol is missing; NOTHING installed");
        return;
    }
    if (p_key_create(&g_key_obj, NULL) || p_key_create(&g_key_ngl, NULL)) { lg("pthread_key_create failed; NOTHING installed"); return; }
    ngl_set_tls(tls_ngl, tls_ngl_set);
    ngl_set_log(ngl_log_sink);
    if (g_anim_pct > 0) install_animdur();
    if (g_fps_cap > 0) { RS(p_className, "class_getName"); install_fpscap(); }
    {   /* perf counters: low 32 bits of mach_absolute_time, ticks per microsecond */
        int (*tbi)(unsigned *); RS(tbi, "mach_timebase_info"); RS(p_mat, "mach_absolute_time");
        unsigned tb[2] = { 0, 0 };
        if (tbi && p_mat && tbi(tb) == 0 && tb[0]) ngl_set_clock(clk_lo, (1000u * tb[1]) / tb[0]);
    }

    void *cg = dlopen("/System/Library/Frameworks/CoreGraphics.framework/CoreGraphics", RTLD_NOW);
    void *ios = dlopen("/System/Library/Frameworks/IOSurface.framework/IOSurface", RTLD_NOW);
    if (!ios) ios = dlopen("/System/Library/PrivateFrameworks/IOSurface.framework/IOSurface", RTLD_NOW);
    void *h = cg ? cg : RTLD_DEFAULT;
    p_CGColorSpaceCreateDeviceRGB = (__typeof__(p_CGColorSpaceCreateDeviceRGB))dlsym(h, "CGColorSpaceCreateDeviceRGB");
    p_CGDataProviderCreateWithData = (__typeof__(p_CGDataProviderCreateWithData))dlsym(h, "CGDataProviderCreateWithData");
    p_CGImageCreate = (__typeof__(p_CGImageCreate))dlsym(h, "CGImageCreate");
    p_CGImageRelease = (__typeof__(p_CGImageRelease))dlsym(h, "CGImageRelease");
    p_CGDataProviderRelease = (__typeof__(p_CGDataProviderRelease))dlsym(h, "CGDataProviderRelease");
    void *hs = ios ? ios : RTLD_DEFAULT;
    p_IOSurfaceLock = (__typeof__(p_IOSurfaceLock))dlsym(hs, "IOSurfaceLock");
    p_IOSurfaceUnlock = (__typeof__(p_IOSurfaceUnlock))dlsym(hs, "IOSurfaceUnlock");
    p_IOSurfaceGetBaseAddressOfPlane = (__typeof__(p_IOSurfaceGetBaseAddressOfPlane))dlsym(hs, "IOSurfaceGetBaseAddressOfPlane");
    p_IOSurfaceGetBytesPerRowOfPlane = (__typeof__(p_IOSurfaceGetBytesPerRowOfPlane))dlsym(hs, "IOSurfaceGetBytesPerRowOfPlane");
    p_IOSurfaceGetWidthOfPlane = (__typeof__(p_IOSurfaceGetWidthOfPlane))dlsym(hs, "IOSurfaceGetWidthOfPlane");
    p_IOSurfaceGetHeightOfPlane = (__typeof__(p_IOSurfaceGetHeightOfPlane))dlsym(hs, "IOSurfaceGetHeightOfPlane");
    p_IOSurfaceGetPixelFormat = (__typeof__(p_IOSurfaceGetPixelFormat))dlsym(hs, "IOSurfaceGetPixelFormat");
    g_rgb = p_CGColorSpaceCreateDeviceRGB ? p_CGColorSpaceCreateDeviceRGB() : NULL;
    if (!g_rgb || !p_CGImageCreate) lg("CoreGraphics symbols missing: present will fail (logged per present)");
    if (!p_IOSurfaceLock || !p_IOSurfaceGetBaseAddressOfPlane) lg("IOSurface symbols missing: texImageIOSurface will fail");

    if (!(flags & 256)) install_orblp(1);
    if (flags & 2) install_img2x();
    if (flags & 4) install_nosnap();
    if (g_sg_k >= 0) { RS(p_className, "class_getName"); if (!g_cleanFace_orig) install_snapflush(); lgd("snapgen armed: first face index ", g_sg_k); }
    if (flags & 16) { g_snap_flush = 1; install_snapflush(); }
    if (flags & 2048) { RS(p_cls_ivar, "class_getInstanceVariable"); RS(p_obj_ivar, "object_getIvar"); if (!g_cleanFace_orig) install_snapflush(); }
    if (flags & 1024) { RS(p_arpush, "objc_autoreleasePoolPush"); RS(p_arpop, "objc_autoreleasePoolPop");
        g_snap_pool = p_arpush && p_arpop; if (!g_cleanFace_orig) install_snapflush(); lg(g_snap_pool ? "snappool armed" : "snappool: pool functions missing; NOT active");
        Class sc = p_getClass("NTKFaceSnapshotController");
        if (g_snap_pool && sc) { g_takeSnap_orig = p_replace(sc, SELR("_takeSnapshotOfFace:snapshotUIOnly:forceLockedUI:"), (IMP)hook_takeSnap, "@20@0:4@8c12c16");
            lg(g_takeSnap_orig ? "snappool: also wrapping -_takeSnapshotOfFace:snapshotUIOnly:forceLockedUI:" : "snappool: _takeSnapshotOfFace: not found"); } }
    if (flags & (4096 | 8192)) { RS(p_className, "class_getName"); RS(p_cls_ivar, "class_getInstanceVariable"); RS(p_obj_ivar, "object_getIvar");
        g_commit_drain = (p_cls_ivar && p_obj_ivar && p_arpush) ? ((flags & 8192) ? 2 : 1) : 0; if (!g_cleanFace_orig) install_snapflush();
        lg(g_commit_drain ? "commitdrain armed (UIApplication _postCommitActions/_observerBlocks after each snapshot)" : "commitdrain: needs snappool and ivar functions; NOT active"); }
    if (flags & 32) { install_viewlife(); if (!g_cleanFace_orig) install_snapflush(); }
    if (flags & 128) { RS(p_className, "class_getName"); install_linklife(); if (!g_skv_dealloc_orig) install_viewlife(); if (!g_cleanFace_orig) install_snapflush(); }
    if (flags & 512) install_nightlog();
    if (flags & 16384) install_chglog();
    if (flags & 32768) install_skprobe();
    if (flags & 65536) install_scrlog();
    if (flags & 131072) g_face45 |= 2;
    if (flags & 262144) g_face45 |= 1;
    if (flags & 524288) g_face45 |= 4;
    if (flags & 1048576) install_sk2x();
    if (flags & 4194304) install_zss();
    if (flags & 8388608) install_zeuslist();
    if (g_modfit) install_modfit();
    if (g_cxscale) install_cxscale();
    if (flags & 16777216) install_hexpack();
    if (flags & 33554432) install_zoomprobe();
    if (flags & 134217728) install_crownlog();
    if (g_audiotest) install_audiotest();
    if (g_blitu) ngb_selftest(ngl_log_sink);
    if (g_mbxq) ngm_selftest(ngl_log_sink);
    if (g_mbx) { extern int ngm_keep_rt; ngm_keep_rt = g_mbxrt; ngm_install(ngl_log_sink, g_mbx == 2); }
    if (g_acceltest) {
        /* The accelerometer service (0xff00/3, IOS7LeoHIDTouch) gets an explicit ReportInterval,
         * as locationd's step counter would ask through the HID event system. */
        void *(*matching)(const char *) = (void *(*)(const char *))dlsym(RTLD_DEFAULT, "IOServiceMatching");
        int (*getsvcs)(unsigned, void *, unsigned *) = (int (*)(unsigned, void *, unsigned *))dlsym(RTLD_DEFAULT, "IOServiceGetMatchingServices");
        unsigned (*next)(unsigned) = (unsigned (*)(unsigned))dlsym(RTLD_DEFAULT, "IOIteratorNext");
        void *(*getprop)(unsigned, void *, void *, unsigned) = (void *(*)(unsigned, void *, void *, unsigned))dlsym(RTLD_DEFAULT, "IORegistryEntryCreateCFProperty");
        int (*setprop)(unsigned, void *, void *) = (int (*)(unsigned, void *, void *))dlsym(RTLD_DEFAULT, "IORegistryEntrySetCFProperty");
        void *(*mkstr)(void *, const char *, unsigned) = (void *(*)(void *, const char *, unsigned))dlsym(RTLD_DEFAULT, "CFStringCreateWithCString");
        void *(*mknum)(void *, long, const void *) = (void *(*)(void *, long, const void *))dlsym(RTLD_DEFAULT, "CFNumberCreate");
        unsigned char (*numval)(void *, long, void *) = (unsigned char (*)(void *, long, void *))dlsym(RTLD_DEFAULT, "CFNumberGetValue");
        int found = 0, kr = -1;
        unsigned it = 0;
        if (matching && getsvcs && next && getprop && setprop && mkstr && mknum && numval &&
            getsvcs(0, matching("IOHIDEventService"), &it) == 0) {
            void *kpage = mkstr(0, "PrimaryUsagePage", 0x08000100), *kuse = mkstr(0, "PrimaryUsage", 0x08000100), *kri = mkstr(0, "ReportInterval", 0x08000100);
            for (unsigned svc; (svc = next(it)) != 0;) {
                int page = 0, use = 0;
                void *p = getprop(svc, kpage, 0, 0), *u = getprop(svc, kuse, 0, 0);
                if (p) numval(p, 9 /* kCFNumberIntType */, &page);
                if (u) numval(u, 9, &use);
                if (page == 0xff00 && use == 3) {
                    int us = 50000; void *n = mknum(0, 9, &us);
                    kr = setprop(svc, kri, n); found = 1; break;
                }
            }
        }
        g_ln = 0; lb_s("[NGLR] acceltest: accelerometer service "); lb_s(found ? "found" : "NOT found"); lb_s(", set ReportInterval 50000 us -> kr "); lb_x((unsigned long)(unsigned)kr); lb_flush();
    }
    if (g_blitgl) {
        static const ngl_hw hw = { ngb_hw_alloc, ngb_hw_release, ngb_hw_fill };
        if (ngb_open()) { ngl_set_hw(&hw); lg("blitgl: drawables and glClear on N31Blit"); }
        else lg("blitgl: N31Blit not available, CPU only");
    }
    if (g_wdlog) install_wdlog();
    if ((flags & 1) && !g_novidfix) install_vidfix();
    if (g_vidlog) install_vidlog();
    if ((flags & 1) && !g_novidfill) install_vidfill();
    if (!g_noavc) { extern int ng_avc_register(void (*)(const char *, long)); ng_avc_register(avc_log); }
    if (flags & 268435456) ngsl_compile_hook = shdump_hook;
#ifdef NB05_TRACE
    { extern void (*ngl_fs_trace_hook)(unsigned long long, int, const float *, const float *, int, int, const float *); ngl_fs_trace_hook = nb05_trace_hook; }
#endif
    if (flags & 1073741824) ngsl_aot_disable = 1;
    if (flags & 536870912) { ngsl_aot_check = 20000; ngsl_aot_report = aot_report; }
    { g_ln = 0; lb_s("[NGLR] shader AOT programs "); lb_d(ngsl_aot_count); lb_s(ngsl_aot_disable ? " (disabled)" : ""); lb_flush(); }
    if (flags & 67108864) { g_svclog = 1; lg("svclog armed (xpc_connection_create_mach_service, bootstrap_look_up)"); }
    if (flags & (131072 | 262144)) install_geolog();
    if (flags & 8) { g_memwarn_on = 1; lg("memwarn armed: UIKit memory warning every +6 MB of ngl heap past 8 MB"); }
    if (!(flags & 1)) { lg("nglr not in the flag: GL left on the stock stack"); return; }
    {
        void (*daf)(unsigned long long, void *, void *, void (*)(void *)) =
            (void (*)(unsigned long long, void *, void *, void (*)(void *)))dlsym((void *)-2, "dispatch_after_f");
        unsigned long long (*dtime)(unsigned long long, long long) =
            (unsigned long long (*)(unsigned long long, long long))dlsym((void *)-2, "dispatch_time");
        void *mq = dlsym((void *)-2, "_dispatch_main_q");
        if (daf && dtime && mq) daf(dtime(0, 30000000000LL), mq, 0, warm_xpc_once);
    }
    install_gl_routes();
    install_eagl_routes();
    install_photosguard();
    if (flags & 2048) install_ctxrr();
    lg("install complete");
}
