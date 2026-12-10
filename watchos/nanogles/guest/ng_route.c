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
static void lgd(const char *a, long v) { g_ln = 0; lb_s("[NGLR] "); lb_s(a); lb_d(v); lb_flush(); }
static void lgx(const char *a, unsigned long v) { g_ln = 0; lb_s("[NGLR] "); lb_s(a); lb_x(v); lb_flush(); }
static void ngl_log_sink(const char *m) { lg(m); }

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
typedef struct ectx { id obj; ngl_ctx *ngl; int api; id sharegroup; id label; int multithreaded; void *thread; } ectx;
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
        unsigned long pk; unsigned long hb = ngl_heap_bytes(&pk);
        lb_s(" heapKB "); lb_d((long)(hb >> 10)); lb_s(" peakKB "); lb_d((long)(pk >> 10));
        long vk = 0, rk = rss_kb(&vk); lb_s(" rssKB "); lb_d(rk); lb_s(" vszKB "); lb_d(vk);
        lb_s(" main "); lb_d(p_pthread_main_np ? p_pthread_main_np() : -1); lb_flush();
    }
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
static int has_sub(const char *h, const char *n) {
    for (; *h; h++) { const char *a = h, *b = n; while (*a && *b && *a == *b) { a++; b++; } if (!*b) return 1; }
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
    if (tc && ((float(*)(id, SEL))p_msg)(tc, SELR("displayScale")) >= 2.0f) return r;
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
static id hook_cleanFace(id self, SEL cmd, id face) {
    int live0 = g_live_ctx; unsigned long h0 = ngl_heap_bytes(NULL);
    id r = ((id (*)(id, SEL, id))g_cleanFace_orig)(self, cmd, face);
    int live1 = g_live_ctx; unsigned long h1 = ngl_heap_bytes(NULL);
    if (g_snap_flush) MSG(void, id, SEL)((id)p_getClass("CATransaction"), SELR("flush"));
    static int n;
    if (++n <= 40) {
        g_ln = 0; lb_s("[NGLR] snapflush #"); lb_d(n); lb_s(" main "); lb_d(p_pthread_main_np ? p_pthread_main_np() : -1);
        lb_s(" live before/after-clean/after-flush "); lb_d(live0); lb_s("/"); lb_d(live1); lb_s("/"); lb_d(g_live_ctx);
        lb_s(" heapKB "); lb_d((long)(h0 >> 10)); lb_s("/"); lb_d((long)(h1 >> 10)); lb_s("/"); lb_d((long)(ngl_heap_bytes(NULL) >> 10));
        lb_flush();
    }
    return r;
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

static int flag_on(void) {
    const char *paths[2] = { "/var/mobile/n31_probe", "/private/var/mobile/n31_probe" };
    for (int i = 0; i < 2; i++) {
        int fd = p_open(paths[i], 0, 0);
        if (fd < 0) continue;
        char b[64]; long n = p_read(fd, b, sizeof b - 1); p_close(fd);
        if (n <= 0) continue;
        b[n] = 0;
        for (int k = 0; b[k]; k++) if (b[k] >= 'A' && b[k] <= 'Z') b[k] = (char)(b[k] + 32);
        return (has_sub(b, "nglr") ? 1 : 0) | (has_sub(b, "img2x") ? 2 : 0) | (has_sub(b, "nosnap") ? 4 : 0) | (has_sub(b, "memwarn") ? 8 : 0) | (has_sub(b, "snapflush") ? 16 : 0) | (has_sub(b, "viewlife") ? 32 : 0) | (has_sub(b, "bbsw") ? 64 : 0) | (has_sub(b, "linklife") ? 128 : 0) | (has_sub(b, "noorblp") ? 256 : 0);
    }
    return 0;
}



/* linklife (flag "linklife", 128): do display links keep the snapshotted face views alive?
 * A CADisplayLink retains its target until -invalidate. Counts creations by target class and
 * invalidations; also turns on viewlife's dealloc counters. Measurement only. */
static const char *(*p_className)(Class);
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

/* orblp: long press in place of Force Touch, through Apple's own fallback (INTENT-LEDGER U37).
 * PepperUICore 13V604 already has it: -[ORBTapGestureRecognizer touchesBegan:withEvent:] reads a
 * once-computed flag = !+[PUICApplication supportsOrb]; when set it runs
 * -_updateLongPressForTouchesBegan:event:, which drives the Orb progress from a 0.65 s timer
 * instead of UITouch force. +supportsOrb is YES only when MobileGestalt ProductType starts with
 * "Watch1,1"/"Watch1,2" (disassembly 0x26fb5f60). This board reports Watch1,1 but has no force
 * sensor, so the stock answer is wrong for the hardware. Answering NO is the whole change: the
 * clock face's switcher, Carousel's orb zoom and every PUICActionController menu then get the
 * stock long-press path. Default on in every injected process; "noorblp" in n31_probe turns it off. */
static int g_orb_log;
static int hook_supportsOrb(id cls, SEL cmd) {
    (void)cls; (void)cmd; static int n;
    if (g_orb_log && ++n <= 3) lg("orblp: +supportsOrb asked -> NO");
    return 0;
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
            g_orb_latch_orig = p_replace(dc, SELR("ORBTapGestureRecognizerDidLatch:"), (IMP)hook_orb_latch, "v12@0:4@8");
            if (!g_orb_latch_orig) lg("orblp: delegate has no -ORBTapGestureRecognizerDidLatch:; latch not logged");
        }
    }
    ((void (*)(id, SEL, id, id))g_orb_lpbegan_orig)(self, cmd, touches, event);
}
static void hook_orb_cleanup(id self, SEL cmd) {
    lg("orblp: long-press gesture cleaned up");
    ((void (*)(id, SEL))g_orb_cleanup_orig)(self, cmd);
}
static IMP g_win_send_orig;
static void hook_win_send(id self, SEL cmd, id ev) {
    static int n;
    long ty = (long)((long (*)(id, SEL))p_msg)(ev, SELR("type"));
    if (ty != 3 && ++n <= 60) {
        id all = ((id (*)(id, SEL))p_msg)(ev, SELR("allTouches"));
        long cnt = all ? (long)((unsigned long (*)(id, SEL))p_msg)(all, SELR("count")) : -1;
        id t = all ? ((id (*)(id, SEL))p_msg)(all, SELR("anyObject")) : NULL;
        long ph = t ? (long)((long (*)(id, SEL))p_msg)(t, SELR("phase")) : -1;
        id grs = t ? ((id (*)(id, SEL))p_msg)(t, SELR("gestureRecognizers")) : NULL;
        long ng = grs ? (long)((unsigned long (*)(id, SEL))p_msg)(grs, SELR("count")) : -1;
        id tv = t ? ((id (*)(id, SEL))p_msg)(t, SELR("view")) : NULL;
        g_ln = 0; lb_s("[NGLR] orblp: UIWindow sendEvent win "); lb_s(p_className ? p_className(p_objGetClass(self)) : "?");
        lb_s(" type "); lb_d(ty); lb_s(" touches "); lb_d(cnt); lb_s(" phase "); lb_d(ph);
        lb_s(" view "); lb_s(tv && p_className ? p_className(p_objGetClass(tv)) : "nil"); lb_s(" grs "); lb_d(ng); lb_flush();
    }
    ((void (*)(id, SEL, id))g_win_send_orig)(self, cmd, ev);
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
    }
}

__attribute__((constructor)) static void ng_route_init(void) {
    RS(p_open, "open"); RS(p_write, "write"); RS(p_read, "read"); RS(p_close, "close");
    if (!p_open || !p_read || !p_close || !p_write) return;
    const char *(*gp)(void) = (const char *(*)(void))dlsym(RTLD_DEFAULT, "getprogname");
    const char *pn = gp ? gp() : NULL;
    if (pn && streq(pn, "backboardd")) {
        if (flag_on() & 64) {
            g_con = p_open("/dev/console", 1 /* O_WRONLY */, 0);
            install_bbsw();
        }
        return;
    }
    int flags = flag_on();
    if (pn && !(flags & 256)) {
        RS(p_getClass, "objc_getClass"); RS(p_sel, "sel_registerName"); RS(p_objGetClass, "object_getClass");
        RS(p_replace, "class_replaceMethod"); RS(p_msg, "objc_msgSend");
        install_orblp(0);   /* every injected process, Carousel included; logging hooks come later */
    }
    if (!pn || !streq(pn, "Carousel")) return;
    if (!flags) return;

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
    if (flags & 16) { g_snap_flush = 1; install_snapflush(); }
    if (flags & 32) { install_viewlife(); if (!g_cleanFace_orig) install_snapflush(); }
    if (flags & 128) { RS(p_className, "class_getName"); install_linklife(); if (!g_skv_dealloc_orig) install_viewlife(); if (!g_cleanFace_orig) install_snapflush(); }
    if (flags & 8) { g_memwarn_on = 1; lg("memwarn armed: UIKit memory warning every +6 MB of ngl heap past 8 MB"); }
    if (!(flags & 1)) { lg("nglr not in the flag: GL left on the stock stack"); return; }
    install_gl_routes();
    install_eagl_routes();
    lg("install complete");
}
