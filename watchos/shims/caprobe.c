/* Compile-time hook mask, so a crashing hook can be bisected without changing code paths:
 *   0x01 HID hook   0x02 sendEvent hook   0x04 view controller hooks
 *   0x08 render worker (watchOS 3)         0x10 launch-allow hooks
 *   0x20 tappedIcon hook                    0x40 window/method diagnostics
 *   0x100 class discovery thread (no render worker)
 *   0x1000 pre-hook sharedApplication probe   0x2000 UIKit method/IMP dump
 *   0x4000 CarouselStartup/CSLSetupAssistant class methods
 *   0x8000 UIApplication init/window-server class methods
 *   0x10000 watchOS 3.0 startup chain, instance methods (trace table)
 *   0x40000 thread stack dump via task_threads/thread_info (EXC_BAD_ACCESS on our kernel)
 *   0x80000 SIGPROF sample of the running thread (no mach task_threads)
 *   0x200000 MCProfileConnection XPC connect returns immediately (2.2 barrier-syncs on profiled)
 *   0x400000 also skip BKS check-in (off: backboardd must see the real check-in for HID)
 *   0x4000000 NSString hasPrefix: nil-argument guard (stops the Carousel abort)
 *   0x8000000 FrontBoard launch watchdog: stretch the scene-create time limit */
#ifndef CAP_HOOKS
#define CAP_HOOKS 0x7f
#endif

typedef unsigned long size_t;
typedef unsigned int uint32_t;
typedef int int32_t;
extern void *dlopen(const char *, int);
extern void *dlsym(void *, const char *);

static int (*p_open)(const char *, int, int);
static long (*p_read)(int, void *, size_t);
static long (*p_write)(int, const void *, size_t);
static int (*p_close)(int);
static unsigned int (*p_sleep)(unsigned int);
static int (*p_usleep)(unsigned int);
static unsigned long long (*p_mach_absolute_time)(void);
static int (*p_mach_timebase_info)(void *);
static uint32_t (*p_IOHIDEventGetType)(void *);
static long (*p_IOHIDEventGetIntegerValue)(void *, uint32_t);
static float (*p_IOHIDEventGetFloatValue)(void *, uint32_t);
static void *(*p_IOHIDEventGetChildren)(void *);
static long (*p_CFArrayGetCount)(void *);
static void *(*p_CFArrayGetValueAtIndex)(void *, long);
static void (*p_CFRelease)(void *);
static int (*p_pthread_create)(void *, const void *, void *(*)(void *), void *);
static void (*p_dispatch_async_f)(void *, void *, void (*)(void *));
static void *p_main_q;
static void *(*p_dispatch_get_main_queue)(void);
static int (*p_posix_spawn)(int *, const char *, const void *, const void *, char *const[], char *const[]);

static void *(*p_objc_getClass)(const char *);
static void *(*p_objc_allocateClassPair)(void *, const char *, void *);
static void *(*p_class_addMethod)(void *, void *, void *, const char *);
static void *(*p_objc_registerClassPair)(void *);
static void *(*p_class_createInstance)(void *, size_t);
static void *(*p_object_getClass)(void *);
static void *(*p_sel_registerName)(const char *);
static void *(*p_class_getInstanceMethod)(void *, void *);
static void *(*p_method_getImplementation)(void *);
static void *(*p_method_setImplementation)(void *, void *);
static void *(*p_objc_msgSend)(void *, void *, ...);
static const char *(*p_object_getClassName)(void *);
static int (*p_objc_getClassList)(void **, int);
static const char *(*p_class_getName)(void *);
static void *(*p_class_copyMethodList)(void *, unsigned int *);
static void *(*p_class_getSuperclass)(void *);
static void *(*p_method_getName)(void *);
static const char *(*p_sel_getName)(void *);
static const char *(*p_method_getTypeEncoding)(void *);
static unsigned int (*p_method_getNumberOfArguments)(void *);
static char *(*p_method_copyArgumentType)(void *, unsigned int);
static char *(*p_method_copyReturnType)(void *);
static void (*p_free)(void *);

static void *find_carousel_window(void **out_mvc);
static void enter_clock_mode(void);
static void dump_defaults(void);
static void try_hid_hooks(void);
static void try_vc_hooks(void);
static void n31_main_work(void *, void *);
static void n31_schedule_work(void);
static void n31_helper_setup(void);
static void *g_owm = 0;
static void (*orig_setWristState)(void *, void *, int);
static void (*orig_setSensorState)(void *, void *, int);
static void *call0(void *, const char *);
static void (*orig_owm_init)(void *, void *);
static void (*orig_owm_initOnWrist)(void *, void *);
static void dump_methods(void *, const char *);
static void log_caller(const char *tag, void *addr);
static unsigned int hook_handleHID(void *, void *, void *);
static const char *obj_name(void *o);
static int obj_responds(void *obj, const char *selname);
static const char *cls_name(void *cls);
static void dump_csl_classes(void);
static void try_watchdog_hooks(void);
static int detect_os_major(void);
static const char *find_str(const char *, const char *);

static void *(*p_CFPreferencesCopyAppValue)(const char *, const char *);
static void *(*p_IOSurfaceCreate)(void *);
static void *(*p_IOSurfaceLookup)(uint32_t);
static int (*p_IOSurfaceLock)(void *, uint32_t, uint32_t *);
static int (*p_IOSurfaceUnlock)(void *, uint32_t, uint32_t *);
static void *(*p_IOSurfaceGetBaseAddress)(void *);
static uint32_t (*p_IOSurfaceGetID)(void *);

static void *(*p_CGColorSpaceCreateDeviceRGB)(void);
static void *(*p_CGBitmapContextCreate)(void *, size_t, size_t, size_t, size_t, void *, uint32_t);
static void (*p_CGContextSaveGState)(void *);
static void (*p_CGContextRestoreGState)(void *);
static void (*p_CGContextTranslateCTM)(void *, float, float);
static void (*p_CGContextScaleCTM)(void *, float, float);
static void (*p_UIGraphicsPushContext)(void *);
static void (*p_UIGraphicsPopContext)(void);

#define O_RDONLY 0
#define O_WRONLY 1
#define O_CREAT 0x0200
#define O_TRUNC 0x0400
#define O_APPEND 0x0008

typedef struct { float x, y; } mypt;
typedef struct { float x, y, w, h; } cg_rect;

static void (*p_CGContextDrawImage)(void *, cg_rect, void *);
static void *(*p_CGBitmapContextCreateImage)(void *);
static void (*p_CGContextRelease)(void *);
static void (*p_CGColorSpaceRelease)(void *);
static void (*p_CGImageRelease)(void *);

/* ---- the guest's GL stack --------------------------------------------
 * Building a watch face makes Apple's Jet framework compile an OpenGL
 * shader.  The compile hands back no shader object and Jet asserts.  Before
 * blaming the emulator, ask the guest what its GL stack can do: can it
 * create a shader at all, and does it want a current EAGL context first? */
static void *g_gles;
static const char *(*p_glGetString)(unsigned int);
static unsigned int (*p_glCreateShader)(unsigned int);
static void (*p_glShaderSource)(unsigned int, int, const char *const *, const int *);
static void (*p_glCompileShader)(unsigned int);
static void (*p_glGetShaderiv)(unsigned int, unsigned int, int *);
static void (*p_glGetShaderInfoLog)(unsigned int, int, int *, char *);
static unsigned int (*p_glGetError)(void);
static void *(*p_EAGLContextAlloc)(void);
static unsigned int (*p_EAGLContextSetCurrentContext)(void *);
static void *(*p_EAGLGetCurrentContext)(void);

#define GL_VENDOR 0x1F00
#define GL_RENDERER 0x1F01
#define GL_VERSION 0x1F02
#define GL_SHADING_LANGUAGE_VERSION 0x8B8C
#define GL_FRAGMENT_SHADER 0x8B30
#define GL_VERTEX_SHADER 0x8B31
#define GL_COMPILE_STATUS 0x8B81

static int fd = -1;
static int fd_con = -1;
static char lbuf[240];
static unsigned int g_pid = 0;
/* Every line is prefixed with the pid: the shim is injected into every process, so without it
 * we cannot tell which process produced a line. */
#define LOG_PRE 14

static int streq(const char *a, const char *b)
{
    if (!a || !b) return 0;
    while (*a && *b) {
        if (*a != *b) return 0;
        a++; b++;
    }
    return (*a == 0 && *b == 0);
}

static int appc(char *d, int n, const char *s)
{
    while (s && *s && n < 190) d[n++] = *s++;
    return n;
}

static void emit(int n)
{
    char pre[LOG_PRE];
    int m = 0;
    pre[m++] = '[';
    pre[m++] = 'C';
    for (int i = 3; i >= 0; i--) {
        unsigned int nib = (g_pid >> (i * 4)) & 15;
        pre[m++] = (char)(nib < 10 ? '0' + nib : 'a' + nib - 10);
    }
    pre[m++] = ']';
    pre[m++] = ' ';
    if (fd >= 0) p_write(fd, pre, (size_t)m);
    if (fd_con >= 0) p_write(fd_con, pre, (size_t)m);
    if (fd >= 0) p_write(fd, lbuf + LOG_PRE, (size_t)(n - LOG_PRE));
    if (fd_con >= 0) p_write(fd_con, lbuf + LOG_PRE, (size_t)(n - LOG_PRE));
}

static void log1(const char *a)
{
    int n = appc(lbuf, LOG_PRE, a);
    lbuf[n++] = '\n';
    emit(n);
}

static void log_s(const char *a, const char *b)
{
    int n = appc(lbuf, LOG_PRE, a);
    n = appc(lbuf, n, b ? b : "(null)");
    lbuf[n++] = '\n';
    emit(n);
}

/* mach_absolute_time is system-wide monotonic, so a tick value written by the
 * Carousel process and a tick value written by the app process are directly
 * comparable: that is what makes the touch -> frame latency measurable. */
static void log_ticks(const char *tag)
{
    unsigned long long t = p_mach_absolute_time ? p_mach_absolute_time() : 0;
    int n = appc(lbuf, LOG_PRE, tag);
    lbuf[n++] = '0'; lbuf[n++] = 'x';
    for (int i = 15; i >= 0; i--) {
        unsigned int nib = (unsigned int)((t >> (i * 4)) & 15);
        lbuf[n++] = (char)(nib < 10 ? '0' + nib : 'a' + nib - 10);
    }
    lbuf[n++] = 0x0a;
    emit(n);
}

static void log2(const char *a, unsigned int v)
{
    int i, n = appc(lbuf, LOG_PRE, a);
    lbuf[n++] = '0'; lbuf[n++] = 'x';
    for (i = 7; i >= 0; i--) {
        unsigned int nib = (v >> (i * 4)) & 15;
        lbuf[n++] = (char)(nib < 10 ? '0' + nib : 'a' + nib - 10);
    }
    lbuf[n++] = '\n';
    emit(n);
}

/* Monotonic milliseconds (mach_absolute_time) so the touch -> frame latency can be
 * stated as a number instead of "it looked smooth". */
typedef struct { unsigned int numer; unsigned int denom; } n31_timebase;
static unsigned int g_tb_numer = 1;
static unsigned int g_tb_denom = 1;
static unsigned long long g_t0 = 0;

static unsigned int now_ms(void)
{
    if (!p_mach_absolute_time) return 0;
    unsigned long long t = p_mach_absolute_time();
    if (!g_t0) { g_t0 = t; return 0; }
    unsigned long long d = t - g_t0;
    return (unsigned int)((d * g_tb_numer) / g_tb_denom / 1000000ull);
}

static void *nsstr(const char *s)
{
    void *cls = p_objc_getClass("NSString");
    return p_objc_msgSend(cls, p_sel_registerName("stringWithUTF8String:"), s);
}

static void *nsnum(int v)
{
    void *cls = p_objc_getClass("NSNumber");
    return p_objc_msgSend(cls, p_sel_registerName("numberWithInt:"), v);
}

struct icon_map_entry {
    const char *bid;
    const char *path;
};

static const struct icon_map_entry g_app_icons[] = {
    {"com.apple.ActivityMonitorApp", "/Applications/ActivityMonitorApp.app/Activity88@2x.png"},
    {"com.apple.MobileSMS", "/Applications/MobileSMS.app/Messages88.png"},
    {"com.apple.NanoAlarm", "/Applications/NanoAlarm.app/icon_alarm_app_launcher_88px@2x.png"},
    {"com.apple.NanoCalendar", "/Applications/NanoCalendar.app/AppIcon-88@2x.png"},
    {"com.apple.NanoCamera", "/Applications/NanoCamera.app/AppIcon-88@2x.png"},
    {"com.apple.NanoMail", "/Applications/NanoMail.app/Mail88@2x.png"},
    {"com.apple.NanoMaps", "/Applications/NanoMaps.app/Maps88.png"},
    {"com.apple.NanoMusic", "/Applications/NanoMusic.app/AppIcon-88@2x.png"},
    {"com.apple.NanoPassbook", "/Applications/NanoPassbook.app/AppIcon-88@2x.png"},
    {"com.apple.NanoPhone", "/Applications/NanoPhone.app/Phone88.png"},
    {"com.apple.NanoPhotos", "/Applications/NanoPhotos.app/Icon-longlook-88h@2x.png"},
    {"com.apple.NanoRemote", "/Applications/NanoRemote.app/AppIcon-88x88@2x.png"},
    {"com.apple.NanoSettings", "/Applications/NanoSettings.app/settings_88x88@2x.png"},
    {"com.apple.NanoStopwatch", "/Applications/NanoStopwatch.app/AppIcon24x24@2x.png"},
    {"com.apple.private.NanoTimer", "/Applications/NanoTimer.app/AppIcon24x24@2x.png"},
    {"com.apple.weather.watchapp", "/Applications/NanoWeather.app/AppIcon24x24@2x.png"},
    {"com.apple.NanoWorldClock", "/Applications/NanoWorldClock.app/icon_worldclock_88px.png"},
    {"com.apple.SessionTrackerApp", "/Applications/SessionTrackerApp.app/Workout88@2x.png"},
    {"com.apple.stocks.watchapp", "/Applications/Stocks.app/AppIcon24x24@2x.png"}
};
#define NUM_APP_ICONS 19

static int lookup_icon_slot(const char *bid)
{
    for (int i = 0; i < NUM_APP_ICONS; i++) {
        if (streq(bid, g_app_icons[i].bid)) return i;
    }
    return -1;
}

static uint32_t g_icon_pool[24][44 * 44];
static void *g_circ_icons[NUM_APP_ICONS];

static void *make_circular_icon(void *imgCls, void *img, int slot)
{
    if (!img || slot < 0 || slot >= 24) return img;
    if (!p_CGColorSpaceCreateDeviceRGB || !p_CGBitmapContextCreate ||
        !p_CGContextDrawImage || !p_CGBitmapContextCreateImage) {
        return img;
    }
    void *cgImg = p_objc_msgSend(img, p_sel_registerName("CGImage"));
    if (!cgImg) return img;

    uint32_t *buf = g_icon_pool[slot];
    volatile uint32_t *vp = buf;
    for (int i = 0; i < 44 * 44; i++) vp[i] = 0x00000000u;

    void *cs = p_CGColorSpaceCreateDeviceRGB();
    if (!cs) return img;
    void *ctx = p_CGBitmapContextCreate(buf, 44, 44, 8, 44 * 4, cs, 0x2002);
    if (!ctx) {
        if (p_CGColorSpaceRelease) p_CGColorSpaceRelease(cs);
        return img;
    }
    cg_rect r = {6.0f, 6.0f, 32.0f, 32.0f};
    ((void (*)(void *, cg_rect, void *))p_CGContextDrawImage)(ctx, r, cgImg);

    for (int y = 0; y < 44; y++) {
        float dy = (float)y - 21.5f;
        for (int x = 0; x < 44; x++) {
            float dx = (float)x - 21.5f;
            if (dx * dx + dy * dy > 15.5f * 15.5f) {
                buf[y * 44 + x] = 0x00000000u;
            }
        }
    }

    void *out_cg = p_CGBitmapContextCreateImage(ctx);
    if (p_CGContextRelease) p_CGContextRelease(ctx);
    if (p_CGColorSpaceRelease) p_CGColorSpaceRelease(cs);
    if (!out_cg) return img;

    void *out_img = p_objc_msgSend(imgCls, p_sel_registerName("imageWithCGImage:"), out_cg);
    if (p_CGImageRelease) p_CGImageRelease(out_cg);
    return out_img ? out_img : img;
}

static void *g_mvc = 0;
static void *g_surf = 0;
static void *g_ctx = 0;
static uint32_t *g_base = 0;
static int g_setup_done = 0;
static int g_in_clock_mode = 0;
static void *g_clock_vc = 0;
static int g_worker_started = 0;
static int g_tick = 0;
static int g_launched_app = 0;
static uint32_t g_last_nonblack = 0;
static int g_is_carousel = 0;
static int g_os_major = 0;
static int g_using_shared_surf = 0;
static uint32_t g_own_sid = 0;   /* id of the surface the app paints into */

static unsigned int (*orig_handleHID)(void *, void *, void *);
static void (*orig_viewDidAppear)(void *, void *, int);
static void (*orig_viewDidLoad)(void *, void *);
static void (*orig_tappedIcon)(void *, void *, void *);
static void (*orig_sendEvent)(void *, void *, void *);

static uint32_t g_attached_sid = 0;
static int g_post_exit_recreate = 0;

/* UIApplication.applicationState == 0 means the app is active in front. */
static int app_is_foreground(void)
{
    if (!p_objc_msgSend || !p_objc_getClass) return 0;
    void *appCls = p_objc_getClass("UIApplication");
    void *app = appCls ? p_objc_msgSend(appCls, p_sel_registerName("sharedApplication")) : 0;
    if (!app) return 0;
    return ((unsigned int)p_objc_msgSend(app, p_sel_registerName("applicationState"))) == 0U;
}

static void ensure_surface(void)
{
    if (g_ctx || !p_IOSurfaceCreate || !p_CGBitmapContextCreate) return;
    if (!g_is_carousel && (CAP_HOOKS & 0x80000000)) {
        /* The kernel presents the HIGHEST-id non-black offscreen surface. The
         * Carousel's own surface always has the higher id, so an app that
         * paints into the surface the Carousel published never reaches the
         * screen once the Carousel has composited its own (stale) copy of the
         * app window. The app therefore paints into a surface of its own,
         * created after the Carousel's, so it wins the pick.
         *
         * The Carousel builds its composite surface of the app while the app
         * is brought to the foreground, which happens after the app process
         * started. A surface taken while the app is still in the background
         * would therefore be older than the Carousel's composite and would
         * lose the pick, so the app waits until it really is in front. */
        if (!app_is_foreground()) return;
        log1("[CAP] app paints into its own display surface");
    }
    if (!g_is_carousel && !(CAP_HOOKS & 0x80000000) && p_IOSurfaceLookup && p_open && p_read && p_close) {
        int sf = p_open("/tmp/n31_surfid.bin", O_RDONLY, 0);
        if (sf >= 0) {
            uint32_t sid = 0;
            long sr = p_read(sf, &sid, sizeof(sid));
            p_close(sf);
            if (sr == (long)sizeof(sid) && sid != 0) {
                g_surf = p_IOSurfaceLookup(sid);
                if (g_surf) {
                    g_using_shared_surf = 1;
                    g_attached_sid = sid;
                    log2("[CAP] attached shared IOSurface ID=", sid);
                }
            }
        }
    }
    if (!g_surf) {
        void *dict = p_objc_msgSend(p_objc_getClass("NSMutableDictionary"), p_sel_registerName("dictionary"));
        p_objc_msgSend(dict, p_sel_registerName("setObject:forKey:"), nsnum(240), nsstr("IOSurfaceWidth"));
        p_objc_msgSend(dict, p_sel_registerName("setObject:forKey:"), nsnum(432), nsstr("IOSurfaceHeight"));
        p_objc_msgSend(dict, p_sel_registerName("setObject:forKey:"), nsnum(4), nsstr("IOSurfaceBytesPerElement"));
        p_objc_msgSend(dict, p_sel_registerName("setObject:forKey:"), nsnum(960), nsstr("IOSurfaceBytesPerRow"));
        p_objc_msgSend(dict, p_sel_registerName("setObject:forKey:"), nsnum(414720), nsstr("IOSurfaceAllocSize"));
        p_objc_msgSend(dict, p_sel_registerName("setObject:forKey:"), nsnum(0x42475241), nsstr("IOSurfacePixelFormat"));
        /* A global IOSurface shares one budget per process: while the app is
         * in the foreground UIKit already holds the global surface of its own
         * window, and a second global surface cannot be created (IOSurfaceCreate
         * then returns NULL and the app has no surface to paint into, so the
         * screen stays black). The app's own surface is private to the app
         * process, so it is created non-global and does not compete. */
        int app_own_surf = (!g_is_carousel && (CAP_HOOKS & 0x80000000)) ? 1 : 0;
        p_objc_msgSend(dict, p_sel_registerName("setObject:forKey:"), nsnum(app_own_surf ? 0 : 1), nsstr("IOSurfaceIsGlobal"));
        g_surf = p_IOSurfaceCreate(dict);
        log2("[CAP] created IOSurface=", (unsigned)g_surf);
        if (!g_surf) return;
        if (p_IOSurfaceGetID) {
            uint32_t sid = p_IOSurfaceGetID(g_surf);
            g_own_sid = sid;
            log2("[CAP] IOSurface ID=", sid);
            if (!g_is_carousel && (CAP_HOOKS & 0x80000000) && sid != 0 && p_open && p_write && p_close) {
                int af = p_open("/tmp/n31_appsurf.bin", O_WRONLY | O_CREAT | O_TRUNC, 0666);
                if (af >= 0) {
                    p_write(af, &sid, sizeof(sid));
                    p_close(af);
                }
                log2("[CAP] app display surface ID=", sid);
            }
            if (g_is_carousel && sid != 0 && p_open && p_write && p_close) {
                int sf = p_open("/tmp/n31_surfid.bin", O_WRONLY | O_CREAT | O_TRUNC, 0666);
                if (sf >= 0) {
                    p_write(sf, &sid, sizeof(sid));
                    p_close(sf);
                }
            }

        }
    }
    if (p_IOSurfaceLock) p_IOSurfaceLock(g_surf, 0, 0);
    g_base = p_IOSurfaceGetBaseAddress ? (uint32_t *)p_IOSurfaceGetBaseAddress(g_surf) : 0;
    if (g_base) {
        void *cs = p_CGColorSpaceCreateDeviceRGB();
        g_ctx = p_CGBitmapContextCreate(g_base, 240, 432, 8, 960, cs, 0x2002);
        log2("[CAP] CGBitmapContext=", (unsigned)g_ctx);
    }
    if (p_IOSurfaceUnlock) p_IOSurfaceUnlock(g_surf, 0, 0);
}

static void recreate_surface(void)
{
    if (!g_is_carousel) return;
    /* Releasing the old surface before the new one exists leaves the Carousel
     * with nothing to draw into when the creation fails (the global IOSurface
     * budget of the process can be exhausted), and the Carousel then aborts.
     * Keep the old surface until the new one is really there. */
    void *old_ctx = g_ctx, *old_surf = g_surf;
    uint32_t *old_base = g_base;
    g_ctx = 0; g_surf = 0; g_base = 0;
    ensure_surface();
    if (!g_surf || !g_base) {
        g_ctx = old_ctx; g_surf = old_surf; g_base = old_base;
        log1("[CAP] surface recreate failed, keeping the old surface");
        return;
    }
    if (old_ctx && p_CGContextRelease) p_CGContextRelease(old_ctx);
    if (old_surf && p_CFRelease) p_CFRelease(old_surf);
}

/* After a push the Carousel re-composites the app window into a surface of
 * its own, and that surface has a higher id than the app's, so it wins the
 * kernel's highest-id pick and the screen keeps showing the page the app was
 * on before the push. The app therefore takes a fresh surface for a while
 * after every push: the next IOSurface id is higher than the Carousel's, so
 * the app's freshly painted surface wins the next swap. The old surface is
 * released only after the new one has been painted, so the screen never goes
 * black, and if the creation fails the old surface stays in use. */
static int g_recreate_after_push = 0;
static void render_window_to_surface(void *win);

static void take_newer_own_surface(void *win)
{
    if (g_is_carousel || !(CAP_HOOKS & 0x80000000)) return;
    void *old_ctx = g_ctx, *old_surf = g_surf;
    uint32_t *old_base = g_base;
    g_ctx = 0; g_surf = 0; g_base = 0;
    ensure_surface();
    if (!g_surf || !g_base) {
        /* creation failed: keep painting into the surface we already have */
        g_ctx = old_ctx; g_surf = old_surf; g_base = old_base;
        return;
    }
    if (win) render_window_to_surface(win);
    if (old_ctx && p_CGContextRelease) p_CGContextRelease(old_ctx);
    if (old_surf && p_CFRelease) p_CFRelease(old_surf);
    log2("[CAP] app took a newer surface id=", g_own_sid);
}

static void sync_shared_surface(void)
{
    if (g_is_carousel || !p_open || !p_read || !p_close) return;
    if (CAP_HOOKS & 0x80000000) return; /* the app owns its surface */
    int sf = p_open("/tmp/n31_surfid.bin", O_RDONLY, 0);
    if (sf < 0) return;
    uint32_t sid = 0;
    long sr = p_read(sf, &sid, sizeof(sid));
    p_close(sf);
    if (sr == (long)sizeof(sid) && sid != 0 && sid != g_attached_sid) {
        if (g_ctx && p_CGContextRelease) { p_CGContextRelease(g_ctx); g_ctx = 0; }
        if (g_surf && p_CFRelease) { p_CFRelease(g_surf); g_surf = 0; }
        g_base = 0;
        g_attached_sid = 0;
    }
}

/* Submit one PowerVR MBX Lite scene (cmdType 10) so the clear is a GPU
 * kick instead of a CPU store loop. Soft-fails until the user client opens. */
static int n31_mbx_ready;
static unsigned n31_mbx_shared;
static unsigned n31_mbx_ctx;

static int n31_mbx_clear(void)
{
    unsigned (*matching)(const char *);
    unsigned (*getsvc)(unsigned, unsigned);
    int (*svcopen)(unsigned, unsigned, unsigned, unsigned *);
    int (*call)(unsigned, unsigned, const unsigned long long *, unsigned,
                unsigned long long *, unsigned *);
    unsigned (*taskself)(void);
    unsigned dict, svc;
    int kr;
    unsigned long long token, buf, next;
    unsigned oc;
    unsigned *cmd;
    unsigned used;
    static const unsigned tri[] = {
        0x78000000u, 0xb00b0800u,
        0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x3f800000u,
        0x00000000u, 0x43f00000u, 0x00000000u, 0x00000000u, 0x3f800000u,
        0x00000000u, 0x00000000u, 0x44580000u, 0x00000000u, 0x3f800000u,
        0x00000003u,
        0xf0000000u
    };

    if (!n31_mbx_ready) {
        matching = dlsym((void *)-2, "IOServiceMatching");
        getsvc = dlsym((void *)-2, "IOServiceGetMatchingService");
        svcopen = (int (*)(unsigned, unsigned, unsigned, unsigned *))dlsym((void *)-2, "IOServiceOpen");
        call = (int (*)(unsigned, unsigned, const unsigned long long *, unsigned,
                        unsigned long long *, unsigned *))dlsym((void *)-2, "IOConnectCallScalarMethod");
        taskself = (unsigned (*)(void))dlsym((void *)-2, "mach_task_self");
        if (!taskself) taskself = (unsigned (*)(void))dlsym((void *)-2, "mach_task_self_");
        if (!matching || !getsvc || !svcopen || !call || !taskself) {
            log1("[CAP] MBX IOKit missing");
            return 0;
        }
        dict = matching("AppleMBXDevice");
        svc = dict ? getsvc(0, dict) : 0;
        if (!svc) {
            log1("[CAP] MBX service missing");
            return 0;
        }
        kr = svcopen(svc, taskself(), 0, &n31_mbx_shared);
        if (kr != 0) {
            log2("[CAP] MBX shared open kr=", (unsigned)kr);
            return 0;
        }
        kr = svcopen(svc, taskself(), 1, &n31_mbx_ctx);
        if (kr != 0) {
            log2("[CAP] MBX context open kr=", (unsigned)kr);
            return 0;
        }
        oc = 1;
        token = 0;
        kr = call(n31_mbx_shared, 0, 0, 0, &token, &oc);
        if (kr != 0) {
            log2("[CAP] MBX token kr=", (unsigned)kr);
            return 0;
        }
        oc = 0;
        kr = call(n31_mbx_ctx, 0, &token, 1, 0, &oc);
        if (kr != 0) {
            log2("[CAP] MBX bind kr=", (unsigned)kr);
            return 0;
        }
        n31_mbx_ready = 1;
        log2("[CAP] MBX client token=", (unsigned)token);
    }
    call = (int (*)(unsigned, unsigned, const unsigned long long *, unsigned,
                    unsigned long long *, unsigned *))dlsym((void *)-2, "IOConnectCallScalarMethod");
    if (!call) return 0;
    oc = 1;
    buf = 0;
    kr = call(n31_mbx_ctx, 2, 0, 0, &buf, &oc);
    if (kr != 0 || buf < 0x1000u) {
        log2("[CAP] MBX cmdbuf kr=", (unsigned)kr);
        return 0;
    }
    cmd = (unsigned *)(unsigned)buf;
    {
        unsigned *pkt = cmd + 4;
        unsigned *cc = pkt + 5;
        unsigned i;
        for (i = 0; i < 0x90u / 4u; i++) cc[i] = 0;
        cc[0x3c / 4] = 240u << 16;
        cc[0x40 / 4] = 432u << 16;
        cc[0x44 / 4] = 0x3727c5acu;
        cc[0x48 / 4] = 0x3727c5acu;
        cc[0x1c / 4] = 240u;
        cc[0x7c / 4] = (26u << 16) | 29u;
        for (i = 0; i < sizeof(tri) / 4u; i++) cc[0x90u / 4u + i] = tri[i];
        pkt[0] = 16u + 0x90u + sizeof(tri);
        pkt[1] = 10u;
        pkt[2] = 0x90u + sizeof(tri);
        pkt[3] = 0;
        pkt[4] = 0;
        used = 20u + 0x90u + sizeof(tri);
    }
    cmd[1] = used;
    oc = 1;
    next = 0;
    token = 0;
    kr = call(n31_mbx_ctx, 3, &token, 1, &next, &oc);
    if (kr != 0) {
        log2("[CAP] MBX submit kr=", (unsigned)kr);
        return 0;
    }
    log2("[CAP] MBX kick used=", used);
    return 1;
}

static int g_thumb_left;

/* Coarse ASCII thumbnail of what the app actually painted. It separates
 * "the app rendered the wrong page" from "the app rendered it but the screen
 * shows something else". */
static void thumb_dump(void)
{
    if (!g_base) return;
    for (int ry = 0; ry < 20; ry++) {
        char line[32];
        int n = 0;
        for (int rx = 0; rx < 12; rx++) {
            int mx = 0;
            for (int sy = 0; sy < 4; sy++) {
                int py = ry * 21 + sy * 5;
                if (py > 431) py = 431;
                for (int sx = 0; sx < 4; sx++) {
                    int px = rx * 20 + sx * 5;
                    if (px > 239) px = 239;
                    uint32_t v = g_base[py * 240 + px];
                    int r = (int)((v >> 16) & 0xff);
                    int gg = (int)((v >> 8) & 0xff);
                    int b = (int)(v & 0xff);
                    int mm = r > gg ? r : gg;
                    if (b > mm) mm = b;
                    if (mm > mx) mx = mm;
                }
            }
            line[n++] = mx > 40 ? '#' : '.';
        }
        line[n] = 0;
        log_s("[CAP] thumb ", line);
    }
}

static void render_window_to_surface(void *win)
{
    if (CAP_HOOKS & 0x40) log1("[CAP] rws enter");
    ensure_surface();
    if (CAP_HOOKS & 0x40) log1("[CAP] rws surface ready");
    if (!g_ctx || !g_base || !win) return;
    if (p_IOSurfaceLock) p_IOSurfaceLock(g_surf, 0, 0);
    /* The MBX clear kick reports dst=0 and the submit waits on the order of
     * seconds (hw_isp ~4s) on the main thread, which is the hitch and a
     * watchdog window. The kick does not reach the LCD. Clear on the CPU. */
    {
        volatile uint32_t *vp = g_base;
        for (int i = 0; i < 240 * 432; i++) vp[i] = 0xff010101u;
    }
    p_CGContextSaveGState(g_ctx);
    p_CGContextTranslateCTM(g_ctx, 0.0f, 432.0f);
    p_CGContextScaleCTM(g_ctx, 1.0f, -1.0f);
    if (p_UIGraphicsPushContext) p_UIGraphicsPushContext(g_ctx);
    void *layer = p_objc_msgSend(win, p_sel_registerName("layer"));
    if (layer) {
        p_objc_msgSend(layer, p_sel_registerName("renderInContext:"), g_ctx);
    }
    if (p_UIGraphicsPopContext) p_UIGraphicsPopContext();
    p_CGContextRestoreGState(g_ctx);

    uint32_t nonblack = 0;
    for (int i = 0; i < 240 * 432; i += 64) {
        if ((g_base[i] & 0x00ffffffu) != 0x00010101u) nonblack++;
    }
    if (nonblack > 0) g_base[27 * 240 + 15] |= 0x00010101u;
    if (p_IOSurfaceUnlock) p_IOSurfaceUnlock(g_surf, 0, 0);

    static int rcnt = 0;
    g_last_nonblack = nonblack;
    rcnt++;
    if (rcnt <= 20) log2("[CAP] rendered frame nonblack=", nonblack);
    if ((CAP_HOOKS & 0x10000000) && g_thumb_left > 0) {
        g_thumb_left--;
        thumb_dump();
    }
}

static void clear_surface_black(void)
{
    if (!g_surf || !g_base) return;
    if (p_IOSurfaceLock) p_IOSurfaceLock(g_surf, 0, 0);
    volatile uint32_t *vp = g_base;
    for (int i = 0; i < 240 * 432; i++) vp[i] = 0xff000000u;
    if (p_IOSurfaceUnlock) p_IOSurfaceUnlock(g_surf, 0, 0);
}

static unsigned int hook_allowAppLaunch(void *self, void *cmd)
{
    (void)self;
    (void)cmd;
    return 1;
}

static unsigned int hook_launchableDuringSetup(void *self, void *cmd)
{
    (void)self;
    (void)cmd;
    return 1;
}

static unsigned int hook_canLaunchApp(void *self, void *cmd, void *app, int bg, void *url, void **err)
{
    (void)self; (void)cmd; (void)bg; (void)url;
    void *bid = app ? p_objc_msgSend(app, p_sel_registerName("bundleIdentifier")) : 0;
    const char *cbid = bid ? (const char *)p_objc_msgSend(bid, p_sel_registerName("UTF8String")) : 0;
    if (cbid && streq(cbid, "com.apple.nanobuddy")) {
        return 0;
    }
    if (err) *err = 0;
    return 1;
}

static uint32_t g_fg_seq = 0;
static void write_fg_touch(uint32_t seq, int x, int y, uint32_t touch);
/* Bring the clock up without waiting for a crown press.
 *
 * The crown press is a race: the event is enqueued in the kernel HID queue
 * and dropped when the Carousel has not connected to the HID service yet,
 * so a round can end with the watch still on the Apple logo.  The clock
 * view controller is ours to push, so the face renderer does not need the
 * press at all. */
static int g_clock_auto = 0;
static int g_clock_guest_up = 0;

static void enter_clock_mode_cb(void *ctx)
{
    (void)ctx;
    enter_clock_mode();
}

static void enter_clock_mode(void);

static void hook_tappedIcon(void *self, void *cmd, void *bid)
{
    (void)cmd;
    const char *cbid = bid ? (const char *)p_objc_msgSend(bid, p_sel_registerName("UTF8String")) : 0;
    log_s("[CAP] TAPPED ICON bid=", cbid);
    if (cbid && streq(cbid, "com.apple.clock")) {
        enter_clock_mode();
        return;
    }
    write_fg_touch(0, 0, 0, 0);
    void *amCls = p_objc_getClass("IOSSHLApplicationsManager");
    void *am = amCls ? p_objc_msgSend(amCls, p_sel_registerName("sharedInstance")) : 0;
    void *app = (am && bid) ? p_objc_msgSend(am, p_sel_registerName("applicationWithBundleIdentifier:"), bid) : 0;
    void *wsCls = p_objc_getClass("IOSSHLMainWorkspace");
    void *ws = wsCls ? p_objc_msgSend(wsCls, p_sel_registerName("sharedInstance")) : 0;
    if (ws && app) {
        unsigned int ok = (unsigned int)p_objc_msgSend(ws, p_sel_registerName("activateApplication:"), app);
        log2("[CAP] tap activate ok=", ok);
        if (ok) return;
    }
    if (orig_tappedIcon) orig_tappedIcon(self, cmd, bid);
}

static void populate_icons(void *lvc, void *lview, int verbose)
{
    if (!lvc || !lview) return;
    void *subs = p_objc_msgSend(lview, p_sel_registerName("subviews"));
    unsigned int scnt = subs ? (unsigned int)p_objc_msgSend(subs, p_sel_registerName("count")) : 0;
    if (scnt == 0) return;
    void *s0 = p_objc_msgSend(subs, p_sel_registerName("objectAtIndex:"), 0);
    void *s0subs = p_objc_msgSend(s0, p_sel_registerName("subviews"));
    unsigned int s0cnt = s0subs ? (unsigned int)p_objc_msgSend(s0subs, p_sel_registerName("count")) : 0;
    void *c = s0cnt > 0 ? p_objc_msgSend(s0subs, p_sel_registerName("objectAtIndex:"), 0) : 0;
    void *csubs = c ? p_objc_msgSend(c, p_sel_registerName("subviews")) : 0;
    unsigned int ccnt = csubs ? (unsigned int)p_objc_msgSend(csubs, p_sel_registerName("count")) : 0;

    if (ccnt <= 1) {
        void *ig = p_objc_msgSend(lvc, p_sel_registerName("valueForKey:"), nsstr("_iconGraph"));
        void *ips = p_objc_msgSend(lvc, p_sel_registerName("valueForKey:"), nsstr("_iconPositionsStore"));
        if (ig) {
            for (int i = 0; i < NUM_APP_ICONS; i++) {
                p_objc_msgSend(ig, p_sel_registerName("addNodeWithBundleIdentifier:"), nsstr(g_app_icons[i].bid));
            }
            if (ips) p_objc_msgSend(lvc, p_sel_registerName("store:updatedIconGraph:"), ips, ig);
        }
        p_objc_msgSend(s0, p_sel_registerName("loadIconViews"));
        s0subs = p_objc_msgSend(s0, p_sel_registerName("subviews"));
        s0cnt = s0subs ? (unsigned int)p_objc_msgSend(s0subs, p_sel_registerName("count")) : 0;
        c = s0cnt > 0 ? p_objc_msgSend(s0subs, p_sel_registerName("objectAtIndex:"), 0) : 0;
        csubs = c ? p_objc_msgSend(c, p_sel_registerName("subviews")) : 0;
        ccnt = csubs ? (unsigned int)p_objc_msgSend(csubs, p_sel_registerName("count")) : 0;
    }

    if (ccnt > 0) {
        void *imgCls = p_objc_getClass("UIImage");
        unsigned int pop_cnt = 0;
        unsigned int log_idx = 0;
        for (unsigned int i = 0; i < ccnt; i++) {
            void *ic = p_objc_msgSend(csubs, p_sel_registerName("objectAtIndex:"), i);
            const char *cn = p_object_getClassName ? p_object_getClassName(ic) : 0;
            if (streq(cn, "CSLUIApplicationIconView") && imgCls) {
                void *node = p_objc_msgSend(ic, p_sel_registerName("node"));
                void *bid = node ? p_objc_msgSend(node, p_sel_registerName("bundleIdentifier")) : 0;
                const char *cbid = bid ? (const char *)p_objc_msgSend(bid, p_sel_registerName("UTF8String")) : 0;
                int slot = lookup_icon_slot(cbid);
                void *img = 0;
                if (slot >= 0) {
                    if (!g_circ_icons[slot]) {
                        void *raw = p_objc_msgSend(imgCls, p_sel_registerName("imageWithContentsOfFile:"), nsstr(g_app_icons[slot].path));
                        void *circ = make_circular_icon(imgCls, raw, slot);
                        if (circ) g_circ_icons[slot] = p_objc_msgSend(circ, p_sel_registerName("retain"));
                    }
                    img = g_circ_icons[slot];
                }
                /* Fallback only: on 2.2.2 Carousel's own icon generator has already set the full
                 * 80 px icon; the 44 px hand-made circle (30 px disc) drew icons at 70 % of
                 * their honeycomb frame (F-027 tail).  Fill in only a view that has no icon. */
                void *icl0 = p_objc_msgSend(ic, p_sel_registerName("layer"));
                if (img && !(icl0 && p_objc_msgSend(icl0, p_sel_registerName("contents")))) {
                    p_objc_msgSend(ic, p_sel_registerName("setIcon:"), img);
                    pop_cnt++;
                }
                p_objc_msgSend(ic, p_sel_registerName("setHidden:"), 0);
                ((void (*)(void *, void *, float))p_objc_msgSend)(ic, p_sel_registerName("setAlpha:"), 1.0f);
                if (verbose && log_idx < 12) {
                    log_idx++;
                    mypt pt = ((mypt (*)(void *, void *))p_objc_msgSend)(ic, p_sel_registerName("center"));
                    void *isubs2 = p_objc_msgSend(ic, p_sel_registerName("subviews"));
                    unsigned int icnt2 = isubs2 ? (unsigned int)p_objc_msgSend(isubs2, p_sel_registerName("count")) : 0;
                    void *icl = p_objc_msgSend(ic, p_sel_registerName("layer"));
                    void *iccont = icl ? p_objc_msgSend(icl, p_sel_registerName("contents")) : 0;
                    log_s("[CAP] ic bid=", cbid);
                    log2("[CAP]   cx=", (unsigned int)(int)pt.x);
                    log2("[CAP]   cy=", (unsigned int)(int)pt.y);
                    log2("[CAP]   subs=", icnt2);
                    log2("[CAP]   lcontents=", (unsigned int)iccont);
                }
            }
        }
        if (verbose) log2("[CAP] populated icons=", pop_cnt);
        if ((unsigned int)p_objc_msgSend(s0, p_sel_registerName("respondsToSelector:"), p_sel_registerName("revealViews:"))) {
            p_objc_msgSend(s0, p_sel_registerName("revealViews:"), csubs);
        }
        if ((unsigned int)p_objc_msgSend(s0, p_sel_registerName("respondsToSelector:"), p_sel_registerName("centerContentView"))) {
            p_objc_msgSend(s0, p_sel_registerName("centerContentView"));
        }
        p_objc_msgSend(s0, p_sel_registerName("layoutIconsForcedApply:forcedSubview:"), 1, 0);
    }
}

static volatile int g_rendering = 0;
static volatile int g_need_present = 0;
static volatile int g_app_rendering = 0;
/* switch_watch_face() was declared here but never defined. The call below was
 * removed too (FAILURES.md F-008): the accepted 2.2.2 binary predates both, so
 * deleting them restores the state that binary was built from. */
static void *get_shared_clock_vc(void);

static void setup_app_grid_and_render(void *ctx_unused);

/* The app paints into its own (higher id) surface while it is foreground. Once
 * the app is backgrounded that surface must go black again, otherwise it keeps
 * winning the kernel's highest-id pick and the Carousel is never seen. */
static void clear_app_surface_once(void)
{
    if (!(CAP_HOOKS & 0x80000000)) return;
    static uint32_t last_cleared = 0;
    if (!p_IOSurfaceLookup || !p_open || !p_read || !p_close) return;
    int sf = p_open("/tmp/n31_appsurf.bin", O_RDONLY, 0);
    if (sf < 0) return;
    uint32_t sid = 0;
    long sr = p_read(sf, &sid, sizeof(sid));
    p_close(sf);
    if (sr != (long)sizeof(sid) || sid == 0 || sid == last_cleared) return;
    void *sv = p_IOSurfaceLookup(sid);
    if (!sv) return;
    if (p_IOSurfaceLock) p_IOSurfaceLock(sv, 0, 0);
    volatile uint32_t *base = p_IOSurfaceGetBaseAddress ? (volatile uint32_t *)p_IOSurfaceGetBaseAddress(sv) : 0;
    if (base) {
        /* volatile: a plain loop over 414720 bytes gets compiled into
         * memset_pattern16, which this target's libSystem does not export. */
        for (int i = 0; i < 240 * 432; i++) base[i] = 0xff000000u;
    }
    if (p_IOSurfaceUnlock) p_IOSurfaceUnlock(sv, 0, 0);
    if (p_CFRelease) p_CFRelease(sv);
    last_cleared = sid;
    log2("[CAP] cleared app display surface id=", sid);
}

/* One snapshot may have started before the touch changed the tree. Finish, then
 * present once more so the finger is not waiting on the idle interval. */
static void finish_render(void)
{
    g_rendering = 0;
    if (g_need_present && p_dispatch_async_f && p_main_q) {
        g_need_present = 0;
        g_rendering = 1;
        p_dispatch_async_f(p_main_q, 0, setup_app_grid_and_render);
    }
}

static void request_present(void)
{
    if (!g_mvc || !p_dispatch_async_f || !p_main_q) return;
    if (!g_rendering) {
        g_rendering = 1;
        p_dispatch_async_f(p_main_q, 0, setup_app_grid_and_render);
    } else {
        g_need_present = 1;
    }
}

static void setup_app_grid_and_render(void *ctx_unused)
{
    (void)ctx_unused;
    if (!g_mvc || !p_objc_msgSend) {
        /* watchOS 3.0 never reaches -[CSLUIMainViewController viewDidAppear:]: take the window
         * UIKit already has so the compositor has a non-black surface to scan out. */
        if (g_os_major >= 3) {
            void *mvc = 0;
            if (CAP_HOOKS & 0x40) log1("[CAP] fb enter");
            void *win = find_carousel_window(&mvc);
            if (CAP_HOOKS & 0x40) log1("[CAP] fb window found");
            if (mvc && !g_mvc) {
                g_mvc = mvc;
                log_s("[CAP] mvc from window ", obj_name(mvc));
            }
            if (win) {
                if (CAP_HOOKS & 0x40) log1("[CAP] fb rendering");
                render_window_to_surface(win);
                if (CAP_HOOKS & 0x40) log1("[CAP] fb done");
            }
        }
        finish_render();
        return;
    }
    g_tick++;
    void *wsCls = p_objc_getClass("IOSSHLMainWorkspace");
    void *ws = wsCls ? p_objc_msgSend(wsCls, p_sel_registerName("sharedInstance")) : 0;
    unsigned int hasFg = (ws && obj_responds(ws, "hasForegroundApplication"))
        ? (unsigned int)p_objc_msgSend(ws, p_sel_registerName("hasForegroundApplication")) : 0;
    if (hasFg) {
        finish_render();
        return;
    }
    clear_app_surface_once();

    void *lvc = obj_responds(g_mvc, "launcherViewController")
        ? p_objc_msgSend(g_mvc, p_sel_registerName("launcherViewController")) : 0;
    void *lpar = lvc ? p_objc_msgSend(lvc, p_sel_registerName("parentViewController")) : 0;
    void *lview = lvc ? p_objc_msgSend(lvc, p_sel_registerName("view")) : 0;
    void *mview = obj_responds(g_mvc, "view") ? p_objc_msgSend(g_mvc, p_sel_registerName("view")) : 0;
    void *mwin = mview ? p_objc_msgSend(mview, p_sel_registerName("window")) : 0;

    if (g_setup_done && g_in_clock_mode) {
        if (g_post_exit_recreate > 0) {
        g_post_exit_recreate--;
        if (g_post_exit_recreate == 0) recreate_surface();
    }

    render_window_to_surface(mwin);
        finish_render();
        return;
    }

    if (!g_setup_done && lvc) {
        g_setup_done = 1;
        if (lpar) {
            void *top = p_objc_msgSend(lpar, p_sel_registerName("topViewController"));
            if (top && top != lvc) {
                g_clock_vc = p_objc_msgSend(top, p_sel_registerName("retain"));
                log_s("[CAP] saved g_clock_vc=", p_object_getClassName ? p_object_getClassName(top) : "(?)");
            }
            p_objc_msgSend(lpar, p_sel_registerName("popToViewController:animated:"), lvc, 0);
        }
        p_objc_msgSend(lvc, p_sel_registerName("setViewMode:animated:"), 1, 0);
        populate_icons(lvc, lview, 1);
        if (mview) {
            p_objc_msgSend(mview, p_sel_registerName("setNeedsLayout"));
            p_objc_msgSend(mview, p_sel_registerName("layoutIfNeeded"));
        }
    } else if (g_setup_done && g_last_nonblack < 0x100 && lvc) {
        unsigned int vm = (unsigned int)p_objc_msgSend(lvc, p_sel_registerName("viewMode"));
        if (vm == 1) {
            if (lpar) p_objc_msgSend(lpar, p_sel_registerName("popToViewController:animated:"), lvc, 0);
            p_objc_msgSend(lvc, p_sel_registerName("setViewMode:animated:"), 1, 0);
            populate_icons(lvc, lview, 0);
            if (mview) {
                p_objc_msgSend(mview, p_sel_registerName("setNeedsLayout"));
                p_objc_msgSend(mview, p_sel_registerName("layoutIfNeeded"));
            }
        }
    }

    if (g_post_exit_recreate > 0) {
        g_post_exit_recreate--;
        if (g_post_exit_recreate == 0) recreate_surface();
    }

    render_window_to_surface(mwin);
    finish_render();
}

/* NanoTimeKit asset names beside "style%d", in that order. Whether this is the
 * NTKFaceStyle enum is checked by the face style log and the screenshot. */
static int g_faces_seeded;
/* --- watch face switching -------------------------------------------------
 * The Carousel hosts the watch face in NCClockViewController, a subclass of
 * NanoTimeKit's NTKClockViewController. The whole PPT* face API lives on the
 * subclass side:
 *   PPTShowFaceSwitcherWithCompletion / PPTHideFaceSwitcherWithCompletion
 *   PPTCreateFaceOfStyle: / PPTSwitchToFaceAtIndex:withCompletion:
 *   PPTCurrentFaceStyle / PPTFaceStyleForPPTFaceName:
 *   faceLibraryViewController / libraryViewController
 * NTKClockViewController is what NTKFaceLibrary talks to, and the face style
 * names are utility, simple, chronograph, color, modular, photo, motion,
 * timelapse, solar, astronomy, mickey, xlarge, album, zeus-analog.
 *
 * +[NCClockViewController sharedClockViewController] is the reliable way to get
 * the instance; walking the view-controller tree finds CSLUITileNavigationController
 * instead, which has none of these selectors.
 */
static void *g_clock_face_vc = 0;

static void *get_shared_clock_vc(void)
{
    if (g_clock_face_vc) return g_clock_face_vc;
    void *cls = p_objc_getClass("NCClockViewController");
    if (!cls) {
        log1("[CAP] no NCClockViewController class");
        return 0;
    }
    if (!obj_responds(cls, "sharedClockViewController")) {
        log1("[CAP] NCClockViewController has no +sharedClockViewController");
        return 0;
    }
    void *vc = p_objc_msgSend(cls, p_sel_registerName("sharedClockViewController"));
    log_s("[CAP] sharedClockViewController=", obj_name(vc));
    if (!vc) return 0;
    g_clock_face_vc = vc;
    return vc;
}

/* The face library on a watch that was never paired with an iPhone is EMPTY
 * (the system runs in the PPTUseBlankFaceLibrary mode), so asking for the
 * style of a face name answers NSNotFound and creating a face with that
 * value crashes the Carousel. The Carousel application object itself owns the
 * test harness that knows how to populate the library and switch faces:
 *   -_determineFaceStyleForTest:withTestPrefix:
 *   -_useBlankFaceLibrary / -_restoreLibrary
 *   -_performSwitchToFaceTestWithName:testNamePrefix:testOptions:
 * The Carousel IS the UIApplication, so [UIApplication sharedApplication]
 * gives it. */
/* The face library on a watch that was never paired with an iPhone starts EMPTY
 * (the system then runs in the PPTUseBlankFaceLibrary mode and shows the
 * "This face left intentionally blank." face). Carousel's own test harness
 * knows how to populate it:
 *   -_useBlankFaceLibrary      switch the library into the blank mode
 *   -_restoreLibrary           reload the shipped face library
 * After -_restoreLibrary the library really does contain faces - NanoTimeKit
 * builds label atlases for latn_utility / latn_simple / latn_chrono.
 *
 * Faces are then selected by their INDEX in that library, not by a style
 * number:
 *   -PPTFaceIndexForPPTFaceName:  name -> library index
 *   -PPTSwitchToFaceAtIndex:withCompletion:
 * The Carousel IS the UIApplication, so [UIApplication sharedApplication]
 * gives it. */
/* List the methods of a runtime class that match a prefix, so the exact
 * selector names of the watch face library can be read out of the running
 * system instead of guessed from the binary. */
static void dump_class_methods(const char *clsname, const char *prefix)
{
    if (!p_objc_getClass || !p_class_copyMethodList || !p_method_getName || !p_sel_getName) return;
    void *cls = p_objc_getClass(clsname);
    if (!cls) { log_s("[CAP] no class ", clsname); return; }
    unsigned int n = 0;
    void *ms = p_class_copyMethodList(cls, &n);
    if (!ms) return;
    for (unsigned i = 0; i < n && i < 400; i++) {
        void *m = *(void **)((char *)ms + i * sizeof(void *));
        if (!m) continue;
        void *sel = p_method_getName(m);
        if (!sel) continue;
        const char *nm = p_sel_getName(sel);
        if (!nm) continue;
        const char *q = nm;
        while (*q == '_' || *q == '-') q++;
        if (prefix && *prefix) {
            const char *r = q;
            const char *t = prefix;
            while (*r && *t && *r == *t) { r++; t++; }
            if (*t) continue;
        }
        log_s("[CAP] M ", clsname);
        log_s("[CAP]   ", nm);
    }
}

static void *get_carousel_app(void)
{
    void *appCls = p_objc_getClass("UIApplication");
    if (!appCls) return 0;
    return p_objc_msgSend(appCls, p_sel_registerName("sharedApplication"));
}

/* Enable every watch face the system ships, so the watch behaves like a
 * paired Apple Watch: the face library holds all the faces and the user can
 * move between them.
 *
 * A watch that was never paired with an iPhone starts with an EMPTY face
 * library - the system then shows the blank face and has nothing to switch
 * to. NTKFaceLibrary knows which faces COULD be added:
 *   -reloadAddableFaceStyles      recompute the addable styles
 *   -numberOfAddableFaceStyles    how many
 *   -addableFaceStyleAtIndex:     the style at that index
 *   -potentialFaceForStyle:       the face object for a style
 *   -addLibraryFace:              put it into the library
 *   -numberOfLibraryFaces         how many faces the library holds now
 * The library instance is reachable from the clock controller.
 */
static void *get_face_library(void *vc)
{
    if (!vc) return 0;
    /* There is no public faceLibrary accessor; the library is an ivar of the
     * clock controller, so it is read through KVC. */
    static const char *keys[] = {
        "faceLibrary", "_faceLibrary", "library", "_library",
        "faceLibraries", "_faceLibraries"
    };
    for (unsigned i = 0; i < sizeof(keys) / sizeof(keys[0]); i++) {
        /* valueForKey: raises NSUnknownKeyException for an unknown key, which
         * would kill the Carousel, so only keys the class actually declares
         * are tried. */
        void *lib = 0;
        if (obj_responds(vc, keys[i])) {
            lib = p_objc_msgSend(vc, p_sel_registerName(keys[i]));
        }
        if (lib) {
            log_s("[CAP] face library via ", keys[i]);
            log_s("[CAP] faceLibrary=", obj_name(lib));
            return lib;
        }
    }
    log1("[CAP] clock vc has no faceLibrary accessor");
    return 0;
}

static void enable_all_faces(void *vc)
{
    void *lib = get_face_library(vc);
    if (!lib) return;
    if (obj_responds(lib, "reloadAddableFaceStyles")) {
        p_objc_msgSend(lib, p_sel_registerName("reloadAddableFaceStyles"));
        log1("[CAP] reloadAddableFaceStyles");
    }
    unsigned int n = 0;
    if (obj_responds(lib, "numberOfAddableFaceStyles")) {
        n = (unsigned int)p_objc_msgSend(lib, p_sel_registerName("numberOfAddableFaceStyles"));
        log2("[CAP] addable face styles=", n);
    }
    for (unsigned int i = 0; i < n && i < 24; i++) {
        unsigned int style = (unsigned int)p_objc_msgSend(lib,
            p_sel_registerName("addableFaceStyleAtIndex:"), i);
        log2("[CAP] addable style idx=", i);
        log2("[CAP]   style=", style);
        void *face = 0;
        if (obj_responds(lib, "potentialFaceForStyle:")) {
            face = p_objc_msgSend(lib, p_sel_registerName("potentialFaceForStyle:"), style);
        }
        if (!face) {
            log1("[CAP]   no potential face");
            continue;
        }
        if (obj_responds(lib, "containsFace:")) {
            unsigned int has = (unsigned int)p_objc_msgSend(lib, p_sel_registerName("containsFace:"), face);
            if (has) { log1("[CAP]   already in library"); continue; }
        }
        if (obj_responds(lib, "addLibraryFace:")) {
            p_objc_msgSend(lib, p_sel_registerName("addLibraryFace:"), face);
            log1("[CAP]   added to library");
        }
    }
    if (obj_responds(lib, "numberOfLibraryFaces")) {
        unsigned int total = (unsigned int)p_objc_msgSend(lib, p_sel_registerName("numberOfLibraryFaces"));
        log2("[CAP] library faces now=", total);
    }
}
/* Fill the empty face library with the faces the system ships. */
static void restore_face_library(void)
{
    void *app = get_carousel_app();
    if (!app) { log1("[CAP] no UIApplication"); return; }
    /* The library is empty on a watch that was never paired with an iPhone.
     * _useBlankFaceLibrary puts the library into its blank mode and
     * _restoreLibrary reloads the faces the system ships; together they are
     * what makes a real face (modular) show up instead of the
     * "This face left intentionally blank." face. */
    if (obj_responds(app, "_useBlankFaceLibrary")) {
        p_objc_msgSend(app, p_sel_registerName("_useBlankFaceLibrary"));
        log1("[CAP] _useBlankFaceLibrary");
    }
    if (obj_responds(app, "_restoreLibrary")) {
        p_objc_msgSend(app, p_sel_registerName("_restoreLibrary"));
        log1("[CAP] _restoreLibrary");
    }
}

/* Switch the watch face to a named face through the Carousel test harness.
 * The harness creates the face, puts it into the library and selects it, which
 * is exactly what the system does when the user picks a face. */
/* The watch faces watchOS 2.x ships, with the NTKFaceStyle value the system
 * uses for each. The list is not a guess: it is the FACE_STYLE_<n> keys of
 * NanoTimeKit.framework/en.lproj/ClockFaces.strings in the 2.2.2 image, and
 * the values match the style number the Carousel reports for the face that is
 * on screen ("face style before=0x00000004" is MODULAR).
 *
 *   style 0  UTILITY      style 7  TIMELAPSE
 *   style 1  SIMPLE       style 8  SOLAR
 *   style 2  CHRONOGRAPH  style 9  ASTRONOMY
 *   style 3  COLOR        style 10 MICKEY MOUSE
 *   style 4  MODULAR      style 12 X-LARGE
 *   style 5  PHOTO        style 13 PHOTO ALBUM
 *   style 6  MOTION       style 14 HERMES (zeus-analog)
 *
 * Style 11 is absent from the system: there is no such face.
 */
typedef struct { unsigned int style; const char *name; const char *label; } n31_face;

static const n31_face N31_FACES[] = {
    {  0, "utility",     "UTILITY"     },
    {  1, "simple",      "SIMPLE"      },
    {  2, "chronograph", "CHRONOGRAPH" },
    {  3, "color",       "COLOR"       },
    {  4, "modular",     "MODULAR"     },
    {  5, "photo",       "PHOTO"       },
    {  6, "motion",      "MOTION"      },
    {  7, "timelapse",   "TIMELAPSE"   },
    {  8, "solar",       "SOLAR"       },
    {  9, "astronomy",   "ASTRONOMY"   },
    { 10, "mickey",      "MICKEY MOUSE" },
    { 12, "xlarge",      "X-LARGE"     },
    { 13, "album",       "PHOTO ALBUM" },
    { 14, "zeus-analog", "HERMES"      },
};
#define N31_NFACES ((int)(sizeof(N31_FACES) / sizeof(N31_FACES[0])))

/* The face tour.
 *
 * Photographing the faces one boot at a time does not work: a boot only
 * reaches a rendered screen about three times in four (06-boot-health.py
 * explains the stall), so fourteen faces would need five or six boots, each
 * of which can stall, and the evidence would be scattered over a dozen tags.
 *
 * The shim therefore walks the face list itself: it switches to the next
 * face on the main queue, prints a machine readable marker on the serial
 * console, and holds the face while the host photographs it.
 *
 * The tour is enabled by CAP_HOOKS bit 0x20000000, so the ordinary build is
 * untouched and the tour build is a separate binary.
 *
 * Protocol with the host:
 *   "[FACE] showing <name>"  the face is now on screen, photograph it now
 *   the tour holds each face for N31_FACE_HOLD_US before moving on
 */
#define N31_FACE_TOUR_BIT 0x20000000
#define N31_FACE_HOLD_US 9000000   /* 9 s on each face */

static int g_face_tour = 0;        /* index into N31_FACES */
static int g_face_tour_started = 0;
static int g_face_tour_done = 0;
static int g_face_tour_step = 0;   /* how many faces have been shown */

/* Switch to a face by its NTKFaceStyle value.
 *
 * PPTCreateFaceOfStyle: builds the face object and PPTSwitchToFaceAtIndex:
 * selects it in the library. On a watch that was never paired with an iPhone
 * the library starts out empty, so the index is not a library position: it is
 * the style number the clock controller uses. The Carousel test harness
 * (_performSwitchToFaceTestWithName:...) is the other door in, and it is the
 * one that also puts the face into the library.
 */
/* ===================================================================== *
 *  The watch face library.
 *
 *  What the runtime introspection established (run ftour3 / ftour4):
 *
 *    - PPTFaceIndexForFaceStyle: is the system's own style -> library
 *      index mapping.  On an unpaired nano 7 it answers
 *          style 4  (MODULAR)  -> index 0
 *          style 12 (X-LARGE)  -> index 1
 *          every other style   -> 0xffffffff (NSNotFound)
 *      and _restoreLibrary does not add any more, so the library holds
 *      exactly the two faces the system ships for this device.  The other
 *      twelve styles of ClockFaces.strings are delivered by an iPhone.
 *
 *    - PPTCreateFaceOfStyle: and the Carousel's test harness
 *      _performSwitchToFaceTestWithName: both build a face that has to be
 *      rendered, and the render path dies in Apple's Jet framework:
 *          Assertion failed: (*shader), function xglCompileShader,
 *          file .../Jet/xgl_utils.mm, line 24
 *      which aborts the Carousel (SIGABRT).  Creating a face is therefore
 *      fatal on this emulator and is only tried in the "create" build,
 *      one style per boot.
 *
 *    - PPTSwitchToFaceAtIndex:withCompletion: does not take the library
 *      index: passing 1 (the index of X-LARGE) leaves the current style
 *      at 4 (MODULAR).  The tour therefore tries both spellings - the
 *      style number and the library index - and reports what the system
 *      confirms.
 * ===================================================================== */

static void *(*p_class_copyIvarList)(void *, unsigned int *);
static const char *(*p_ivar_getName)(void *);
static const char *(*p_ivar_getTypeEncoding)(void *);
static void *(*p_object_getIvar)(void *, void *);
static void *(*p_malloc)(size_t);

static int has_sub(const char *h, const char *n)
{
    if (!h || !n || !*n) return 0;
    for (; *h; h++) {
        const char *a = h, *b = n;
        while (*a && *b && *a == *b) { a++; b++; }
        if (!*b) return 1;
    }
    return 0;
}

static char g_numbuf[24];
static const char *u2s(unsigned int v)
{
    int i = 23;
    g_numbuf[23] = 0;
    if (!v) { g_numbuf[22] = '0'; return &g_numbuf[22]; }
    while (v && i > 0) { g_numbuf[--i] = (char)('0' + (v % 10u)); v /= 10u; }
    return &g_numbuf[i];
}

/* Find the controller that owns the clock face: the face API lives on a
 * view controller deeper in the hierarchy than the launcher. */
static void *find_face_vc(void *vc, int depth)
{
    if (!vc || depth > 6 || !p_objc_msgSend) return 0;
    if (obj_responds(vc, "PPTCreateFaceOfStyle:")) return vc;
    if (!obj_responds(vc, "childViewControllers")) return 0;
    void *kids = p_objc_msgSend(vc, p_sel_registerName("childViewControllers"));
    unsigned n = kids ? (unsigned)p_objc_msgSend(kids, p_sel_registerName("count")) : 0;
    if (n > 8) n = 8;
    for (unsigned i = 0; i < n; i++) {
        void *k = p_objc_msgSend(kids, p_sel_registerName("objectAtIndex:"), i);
        void *hit = find_face_vc(k, depth + 1);
        if (hit) return hit;
    }
    return 0;
}

/* The canonical name of a face style, from ClockFaces.strings. */
static const char *face_style_name(unsigned int style)
{
    for (int i = 0; i < N31_NFACES; i++) {
        if (N31_FACES[i].style == style) return N31_FACES[i].name;
    }
    return "unknown";
}

/* The style the clock controller currently shows. */
static unsigned int current_face_style(void)
{
    void *vc = get_shared_clock_vc();
    if (!vc || !obj_responds(vc, "PPTCurrentFaceStyle")) return 0xffffffffu;
    return (unsigned int)p_objc_msgSend(vc, p_sel_registerName("PPTCurrentFaceStyle"));
}

/* The library index the system maps a style to, or -1. */
static long face_index_for_style(unsigned int style)
{
    void *vc = get_shared_clock_vc();
    if (!vc || !obj_responds(vc, "PPTFaceIndexForFaceStyle:")) return -1;
    long v = (long)p_objc_msgSend(vc, p_sel_registerName("PPTFaceIndexForFaceStyle:"), style);
    if (v < 0 || v > 64) return -1;
    return v;
}

/* Report every object instance variable of obj and the contents of the
 * arrays among them.  Only ivars whose type encoding says "object" are
 * touched: reading a C struct ivar as an object would crash. */
static void dump_ivars_of(void *obj, const char *label)
{
    if (!obj || !p_object_getClass || !p_class_copyIvarList || !p_ivar_getName) return;
    void *cls = p_object_getClass(obj);
    if (!cls) return;
    unsigned int n = 0;
    void *ivars = p_class_copyIvarList(cls, &n);
    if (!ivars) return;
    log1("[LIB] ivars of");
    log_s("[LIB] ", label);
    for (unsigned int i = 0; i < n; i++) {
        void *iv = *(void **)((char *)ivars + i * sizeof(void *));
        if (!iv) continue;
        const char *enc = p_ivar_getTypeEncoding ? p_ivar_getTypeEncoding(iv) : 0;
        if (!enc || (enc[0] != '@' && enc[0] != '#')) continue;
        const char *nm = p_ivar_getName(iv);
        void *val = p_object_getIvar ? p_object_getIvar(obj, iv) : 0;
        const char *cn = obj_name(val);
        log_s("[LIB] ", nm ? nm : "?");
        log1("[LIB] =");
        log_s("[LIB] ", cn ? cn : "(nil)");
        if (!val || !cn || !has_sub(cn, "Array") || !p_objc_msgSend) continue;
        unsigned int cnt = (unsigned int)p_objc_msgSend(val, p_sel_registerName("count"));
        log2("[LIB]   count=", cnt);
        for (unsigned int k = 0; k < cnt && k < 24; k++) {
            void *e = p_objc_msgSend(val, p_sel_registerName("objectAtIndex:"), k);
            const char *en = obj_name(e);
            log1("[LIB]     [");
            log_s("[LIB]     ", u2s(k));
            log1("[LIB]     ] ");
            log_s("[LIB] ", en ? en : "(nil)");
        }
    }
}

/* Report every method of a class whose selector contains a needle. */
static void dump_methods_matching(void *cls, const char *needle)
{
    if (!cls || !p_class_copyMethodList || !p_method_getName || !p_sel_getName) return;
    /* The face API lives on the superclass (NanoTimeKit's
     * NTKClockViewController), and class_copyMethodList only reports the
     * class's own methods, so the chain has to be walked. */
    if (p_class_getSuperclass) {
        void *sup = p_class_getSuperclass(cls);
        if (sup) dump_methods_matching(sup, needle);
    }
    unsigned int n = 0;
    void *ms = p_class_copyMethodList(cls, &n);
    if (!ms) return;
    const char *cn = p_class_getName ? p_class_getName(cls) : "?";
    for (unsigned int i = 0; i < n; i++) {
        void *m = *(void **)((char *)ms + i * sizeof(void *));
        if (!m) continue;
        void *sel = p_method_getName(m);
        if (!sel) continue;
        const char *nm = p_sel_getName(sel);
        if (!nm) continue;
        if (!has_sub(nm, needle)) continue;
        log1("[API] ");
        log_s("[API] ", cn);
        log1("[API] ");
        log_s("[API] ", nm);
    }
}

/* Every class in the runtime whose name mentions a face.  This is the
 * framework's own inventory of the watch faces watchOS 2.x implements. */
static void dump_face_classes(void)
{
    if (!p_objc_getClassList || !p_class_getName || !p_malloc) return;
    int n = p_objc_getClassList(0, 0);
    if (n <= 0) return;
    void **cls = (void **)p_malloc((size_t)n * sizeof(void *));
    if (!cls) return;
    int got = p_objc_getClassList(cls, n);
    for (int i = 0; i < got; i++) {
        const char *nm = p_class_getName(cls[i]);
        if (!nm) continue;
        if (!has_sub(nm, "Face") && !has_sub(nm, "face")) continue;
        log1("[CLASS] ");
        log_s("[CLASS] ", nm);
    }
}

/* The style -> library index table of every style the system knows. */
static void dump_face_map(const char *tag)
{
    for (unsigned int s = 0; s < 16; s++) {
        long v = face_index_for_style(s);
        if (v < 0) continue;
        log1("[MAP] ");
        log_s("[MAP] ", tag);
        log1("[MAP] style ");
        log_s("[MAP] ", u2s(s));
        log1("[MAP] ");
        log_s("[MAP] ", face_style_name(s));
        log1("[MAP] index ");
        log_s("[MAP] ", u2s((unsigned int)v));
    }
}

/* Ask the guest which class implements each style.
 *
 * The class-to-style table in this file was a guess from class names.
 * The guest knows: PPTCreateFaceOfStyle: returns a face object, and the
 * object's class is the implementation of that style.  Creating a face is
 * harmless as long as nothing is put on screen - the Jet shader assert
 * comes from the view controller, not from the object.
 *
 * 2026-12-10: added to settle the 3rd external review's Q5 question
 * (is NTKFace the concrete class of SIMPLE, or only a base class).
 */
/* A flag file inside the guest arms the optional probes.
 *
 * The class map probe calls PPTCreateFaceOfStyle:, which builds a face.
 * On this emulator building a face makes Jet compile a shader the GL
 * stub cannot produce, the null shader aborts the Carousel, and the
 * whole boot dies with it.  The probe is therefore off unless the guest
 * asks for it by name (see 03-install-shim.sh).
 */
static int guest_flag(const char *p1, const char *p2)
{
    int fd = p_open(p1, O_RDONLY, 0);
    if (fd >= 0) { p_close(fd); return 1; }
    fd = p_open(p2, O_RDONLY, 0);
    if (fd >= 0) { p_close(fd); return 1; }
    return 0;
}

/* The name -> index mapping is a second door into the library: a
 * face can be in the library under a name that its style does not
 * expose.  The reverse mapping - style for a face name - is the
 * third door, and it is the one that settles the class-to-style
 * table without guessing from class names:
 *   PPTFaceStyleForPPTFaceName:("simple") -> 1
 * tells us which style the system itself calls "simple",
 * and PPTFaceIndexForPPTFaceName: tells us its library index.
 * The class that implements a style is then whatever
 * PPTCreateFaceOfStyle: returns for that style.
 * (2026-12-10: the 3rd external review pointed out that NTKFace
 * is both a plausible base class and a plausible concrete face;
 * only the guest can settle that, so we ask it.) */
static void face_name_maps(void)
{
    void *vc2 = get_shared_clock_vc();
    if (vc2 && obj_responds(vc2, "PPTFaceIndexForPPTFaceName:")) {
        for (int i = 0; i < N31_NFACES; i++) {
            long v = (long)p_objc_msgSend(vc2,
                p_sel_registerName("PPTFaceIndexForPPTFaceName:"),
                nsstr(N31_FACES[i].name));
            if (v < 0 || v > 64) continue;
            log1("[NAME] ");
            log_s("[NAME] ", N31_FACES[i].name);
            log1("[NAME] index ");
            log_s("[NAME] ", u2s((unsigned int)v));
        }
    }
    if (vc2 && obj_responds(vc2, "PPTFaceStyleForPPTFaceName:")) {
        for (int i = 0; i < N31_NFACES; i++) {
            long v = (long)p_objc_msgSend(vc2,
                p_sel_registerName("PPTFaceStyleForPPTFaceName:"),
                nsstr(N31_FACES[i].name));
            if (v < 0 || v > 64) continue;
            log1("[STYLEOF] ");
            log_s("[STYLEOF] ", N31_FACES[i].name);
            log1("[STYLEOF] style ");
            log_s("[STYLEOF] ", u2s((unsigned int)v));
        }
    }
}

static void face_class_map(void)
{
    void *vc = get_shared_clock_vc();
    log1("[CLASSMAP] vc ");
    log_s("[CLASSMAP] ", vc ? (obj_name(vc) ? obj_name(vc) : "?") : "(nil)");
    if (!vc) { log1("[CLASSMAP] no clock vc"); return; }
    log1("[CLASSMAP] responds create ");
    log_s("[CLASSMAP] ", obj_responds(vc, "PPTCreateFaceOfStyle:") ? "yes" : "no");
    if (!obj_responds(vc, "PPTCreateFaceOfStyle:")) {
        log1("[CLASSMAP] no PPTCreateFaceOfStyle:");
        return;
    }
    /* 2026-12-10: the type encoding is v12@0:4i8 - the method returns void,
     * so there is no object to read and the concrete class of a style
     * cannot be obtained from this selector at all.  The probe is kept
     * only to record that the selector exists. */
    log1("[CLASSMAP] PPTCreateFaceOfStyle: returns void (v12@0:4i8)");
    log1("[CLASSMAP] no class can be read from it - probe disabled");
}
/* One introspection pass: report the face API, the classes and the state
 * of the library. */
/* Read the real Objective-C signature of the private face API.
 *
 * The 5th external review (2026-12-10) found the hole in our evidence:
 * we call PPTCreateFaceOfStyle: with three guessed argument types and
 * read a nil return as "this style is unsupported".  respondsToSelector:
 * only says the object answers the selector; it says nothing about the
 * argument, the return type or the number of arguments.  This probe asks
 * the runtime for the type encoding and NEVER calls the method, so it
 * cannot build a face and cannot make the Carousel abort.
 *
 * It also walks the class chain, which answers the other half of Q5:
 * is NTKFace a base class, and which class implements which style.
 */
static void face_typesig_one(void *cls, const char *selname, unsigned int depth)
{
    void *sel = p_sel_registerName(selname);
    void *m = p_class_getInstanceMethod(cls, sel);
    log_s("[TSIG] ", selname);
    log1("[TSIG] | class=");
    log_s("[TSIG] ", p_class_getName ? p_class_getName(cls) : "?");
    log1("[TSIG] | depth=");
    log_s("[TSIG] ", u2s(depth));
    if (!m) { log1("[TSIG] | no-instance-method"); return; }
    const char *enc = p_method_getTypeEncoding ? p_method_getTypeEncoding(m) : 0;
    log1("[TSIG] | enc=");
    log_s("[TSIG] ", enc ? enc : "(none)");
    unsigned int n = p_method_getNumberOfArguments ? p_method_getNumberOfArguments(m) : 0;
    log1("[TSIG] | nargs=");
    log_s("[TSIG] ", u2s(n));
    for (unsigned int i = 0; i < n && i < 8; i++) {
        char *t = p_method_copyArgumentType ? p_method_copyArgumentType(m, i) : 0;
        log1("[TSIG] | arg");
        log_s("[TSIG] ", u2s(i));
        log1("[TSIG] =");
        log_s("[TSIG] ", t ? t : "?");
        if (t && p_free) p_free(t);
    }
    char *rt = p_method_copyReturnType ? p_method_copyReturnType(m) : 0;
    log1("[TSIG] | ret=");
    log_s("[TSIG] ", rt ? rt : "?");
    if (rt && p_free) p_free(rt);
    void *imp = p_method_getImplementation ? p_method_getImplementation(m) : 0;
    log1("[TSIG] | imp=");
    log_s("[TSIG] ", u2s((unsigned int)(unsigned long)imp));
}

static void face_typesig(void)
{
    static const char *sels[] = {
        "PPTCreateFaceOfStyle:",
        "PPTFaceStyleForPPTFaceName:",
        "PPTFaceIndexForPPTFaceName:",
        "PPTFaceIndexForFaceStyle:",
        "PPTCurrentFaceStyle",
        "PPTSelectFaceAtIndex:",
        "PPTSwitchToFaceAtIndex:",
        "_selectFaceFromLibrary:",
        "_newFaceControllerForFace:withConfiguration:",
        "_newFaceControllerForFace:",
        0
    };
    void *vc = get_shared_clock_vc();
    void *cls = vc ? p_object_getClass(vc) : 0;
    if (!cls) cls = p_objc_getClass ? p_objc_getClass("NCClockViewController") : 0;
    log1("[TSIG] probe begin");
    if (!cls) { log1("[TSIG] no clock vc class"); return; }
    log1("[TSIG] class chain:");
    void *cc = cls;
    unsigned int depth = 0;
    while (cc && depth < 8) {
        log1("[TSIG]   ");
        log_s("[TSIG] ", p_class_getName ? p_class_getName(cc) : "?");
        cc = p_class_getSuperclass ? p_class_getSuperclass(cc) : 0;
        depth++;
    }
    for (int i = 0; sels[i]; i++) {
        void *c2 = cls;
        unsigned int d2 = 0;
        int found = 0;
        while (c2 && d2 < 8) {
            void *sel = p_sel_registerName(sels[i]);
            if (sel && p_class_getInstanceMethod(c2, sel)) {
                face_typesig_one(c2, sels[i], d2);
                found = 1;
                break;
            }
            c2 = p_class_getSuperclass ? p_class_getSuperclass(c2) : 0;
            d2++;
        }
        if (!found) {
            log_s("[TSIG] ", sels[i]);
            log1("[TSIG] NOT FOUND in the class chain");
        }
    }
    log1("[TSIG] probe end");
}

static void face_introspect(void)
{
    void *app = get_carousel_app();
    void *vc = get_shared_clock_vc();
    log1("[FACE] introspect begin");
    dump_face_classes();
    if (app) {
        dump_methods_matching(p_object_getClass(app), "ace");
        dump_methods_matching(p_object_getClass(app), "PPT");
        dump_ivars_of(app, "app");
    }
    if (vc) {
        dump_methods_matching(p_object_getClass(vc), "PPT");
        dump_ivars_of(vc, "clockvc");
    }
    dump_face_map("before-restore");
    /* Which class implements which style?  The guest knows - but asking
     * costs a face, and on this emulator that is fatal (see
     * face_class_map below and the q5b evidence).  The probes only run
     * when the guest asks for them by name, so a normal tour boot must
     * not call PPTCreateFaceOfStyle: at all:
     *   /var/mobile/n31_stylename   the safe name -> style lookup
     *   /var/mobile/n31_typesig     the real type encoding: read only
     *                              (never calls the method)
     *   /var/mobile/n31_classmap     builds a face: fatal on this guest
     */
    if (guest_flag("/var/mobile/n31_stylename",
                   "/private/var/mobile/n31_stylename")) {
        log1("[FACE] stylename probe armed");
        face_name_maps();
    }
    if (guest_flag("/var/mobile/n31_classmap",
                   "/private/var/mobile/n31_classmap")) {
        log1("[FACE] classmap probe armed");
        face_class_map();
    }
    if (guest_flag("/var/mobile/n31_typesig",
                   "/private/var/mobile/n31_typesig")) {
        log1("[FACE] typesig probe armed");
        face_typesig();
    }
    if (app && obj_responds(app, "_restoreLibrary")) {
        p_objc_msgSend(app, p_sel_registerName("_restoreLibrary"));
        log1("[FACE] _restoreLibrary");
        dump_face_map("after-restore");
    }
    log1("[FACE] introspect end");
}

/* Ask the guest's OpenGL stack what it can do.
 *
 * Building a watch face makes Apple's Jet framework compile a shader with
 * glCreateShader.  On this system glCreateShader returns 0 when no OpenGL
 * context is current, Jet asserts on the empty shader and the Carousel
 * dies.  watchOS 2.2.2 has no EAGL C entry points at all - the context is
 * the Objective-C class EAGLContext - so the probe makes one here, on the
 * thread that is about to build the face, and then asks GL whether it can
 * compile a trivial shader. */
static void gl_probe(void *ctx)
{
    (void)ctx;
    if (!g_gles) {
        g_gles = dlopen("/System/Library/Frameworks/OpenGLES.framework/OpenGLES", 2);
        if (!g_gles) g_gles = dlopen("/System/Library/Frameworks/OpenGLES.framework/GLEngine.bundle/GLEngine", 2);
        if (!g_gles) g_gles = dlopen("/System/Library/Frameworks/OpenGLES.framework", 2);
        log_s("[GL] dlopen OpenGLES -> ", g_gles ? "ok" : "null");
        if (!g_gles) return;
    }
    if (!p_glGetString) {
        p_glGetString = (const char *(*)(unsigned int))dlsym(g_gles, "glGetString");
        p_glCreateShader = (unsigned int (*)(unsigned int))dlsym(g_gles, "glCreateShader");
        p_glShaderSource = (void (*)(unsigned int, int, const char *const *, const int *))dlsym(g_gles, "glShaderSource");
        p_glCompileShader = (void (*)(unsigned int))dlsym(g_gles, "glCompileShader");
        p_glGetShaderiv = (void (*)(unsigned int, unsigned int, int *))dlsym(g_gles, "glGetShaderiv");
        p_glGetShaderInfoLog = (void (*)(unsigned int, int, int *, char *))dlsym(g_gles, "glGetShaderInfoLog");
        p_glGetError = (unsigned int (*)(void))dlsym(g_gles, "glGetError");
        log_s("[GL] glCreateShader -> ", p_glCreateShader ? "found" : "missing");
    }

    /* The context: an Objective-C object on this platform. */
    void *ecls = p_objc_getClass ? p_objc_getClass("EAGLContext") : 0;
    log_s("[GL] EAGLContext class -> ", ecls ? "yes" : "no");
    if (ecls) {
        void *cur = 0;
        if (obj_responds(ecls, "currentContext"))
            cur = p_objc_msgSend(ecls, p_sel_registerName("currentContext"));
        log_s("[GL] current ctx -> ", cur ? "yes" : "none");
        if (!cur) {
            void *inst = 0;
            if (obj_responds(ecls, "alloc"))
                inst = p_objc_msgSend(ecls, p_sel_registerName("alloc"));
            if (inst) {
                if (obj_responds(inst, "initWithAPI:")) {
                    inst = p_objc_msgSend(inst, p_sel_registerName("initWithAPI:"), 2);
                } else if (obj_responds(inst, "init")) {
                    inst = p_objc_msgSend(inst, p_sel_registerName("init"));
                }
                /* The label says init, not alloc: inst has been overwritten
                 * by the initWithAPI: return value, so this line reports whether the
                 * initialiser succeeded.  alloc itself is known to succeed: this
                 * line is inside the if (inst) block. */
                log_s("[GL] EAGLContext init -> ", inst ? "ok" : "null");
                if (inst) {
                    if (obj_responds(ecls, "setCurrentContext:"))
                        p_objc_msgSend(ecls, p_sel_registerName("setCurrentContext:"), inst);
                    void *cur2 = 0;
                    if (obj_responds(ecls, "currentContext"))
                        cur2 = p_objc_msgSend(ecls, p_sel_registerName("currentContext"));
                    log_s("[GL] current ctx now -> ", cur2 ? "yes" : "none");
                }
            }
        }
    }

    if (p_glGetString) {
        const char *s;
        s = p_glGetString(GL_VERSION);
        log_s("[GL] GL_VERSION ", s ? s : "(null)");
        s = p_glGetString(GL_RENDERER);
        log_s("[GL] GL_RENDERER ", s ? s : "(null)");
        s = p_glGetString(GL_VENDOR);
        log_s("[GL] GL_VENDOR ", s ? s : "(null)");
    }
    if (!p_glCreateShader) return;
    unsigned int sh = p_glCreateShader(GL_VERTEX_SHADER);
    log2("[GL] glCreateShader ", sh);
    if (p_glGetError) log2("[GL] glGetError ", p_glGetError());
    if (!sh || !p_glShaderSource || !p_glCompileShader) return;
    static const char *vsrc = "void main(){gl_Position=vec4(0.0,0.0,0.0,1.0);}";
    const char *arr[1];
    arr[0] = vsrc;
    p_glShaderSource(sh, 1, arr, 0);
    p_glCompileShader(sh);
    int status = -1;
    if (p_glGetShaderiv) p_glGetShaderiv(sh, GL_COMPILE_STATUS, &status);
    log2("[GL] compile status ", (unsigned int)status);
    if (p_glGetError) log2("[GL] glGetError ", p_glGetError());
    if (p_glGetShaderInfoLog) {
        char buf[200];
        int len = 0;
        buf[0] = 0;
        p_glGetShaderInfoLog(sh, 190, &len, buf);
        buf[190] = 0;
        log_s("[GL] shader log ", buf);
    }
}

/* A second, wider look at the guest: which classes implement the faces,
 * and what the clock controller can do without the library. */
static const char *g_class_frags[] = {
    "Clock", "Style", "NTK", "Astronomy", "Solar", "Chrono", "Modular",
    "Utility", "Simple", "Color", "Photo", "Motion", "Album", "Hermes",
    "Zeus", "Cynda", "Time", "Watch", "PPT", "Cyndar", "Luna", "Menelaus",
};

static int name_is_prefix(const char *nm, const char *pre)
{
    while (*pre) {
        if (*nm != *pre) return 0;
        nm++; pre++;
    }
    return 1;
}

static void dump_classes_matching(void)
{
    if (!p_objc_getClassList || !p_class_getName || !p_malloc) return;
    int n = p_objc_getClassList(0, 0);
    if (n <= 0) return;
    void **cls = (void **)p_malloc((size_t)n * sizeof(void *));
    if (!cls) return;
    int got = p_objc_getClassList(cls, n);
    for (int i = 0; i < got; i++) {
        const char *nm = p_class_getName(cls[i]);
        if (!nm) continue;
        int hit = name_is_prefix(nm, "NC") || name_is_prefix(nm, "NTK");
        for (unsigned int k = 0; !hit && k < sizeof(g_class_frags) / sizeof(g_class_frags[0]); k++) {
            if (has_sub(nm, g_class_frags[k])) hit = 1;
        }
        if (!hit) continue;
        log1("[C2] ");
        log_s("[C2] ", nm);
    }
}

static void dump_methods_all(void *cls)
{
    if (!cls || !p_class_copyMethodList || !p_method_getName || !p_sel_getName) return;
    if (p_class_getSuperclass) {
        void *sup = p_class_getSuperclass(cls);
        if (sup) dump_methods_all(sup);
    }
    unsigned int n = 0;
    void *ms = p_class_copyMethodList(cls, &n);
    if (!ms) return;
    const char *cn = p_class_getName ? p_class_getName(cls) : "?";
    for (unsigned int i = 0; i < n; i++) {
        void *m = *(void **)((char *)ms + i * sizeof(void *));
        if (!m) continue;
        void *sel = p_method_getName(m);
        const char *nm = sel ? p_sel_getName(sel) : 0;
        if (!nm) continue;
        log1("[M2] ");
        log_s("[M2] ", cn);
        log1("[M2] ");
        log_s("[M2] ", nm);
    }
}

static void face_introspect2(void)
{
    log1("[FACE] introspect2 begin");
    void *vc = get_shared_clock_vc();
    void *app = get_carousel_app();
    if (app && obj_responds(app, "isPPTAvailable")) {
        unsigned int v = (unsigned int)p_objc_msgSend(app, p_sel_registerName("isPPTAvailable"));
        log2("[PPT] isPPTAvailable ", v);
    }
    if (vc) {
        log_s("[M2] clockvc class ", cls_name(p_object_getClass(vc)));
        dump_methods_all(p_object_getClass(vc));
    }
    if (app) {
        log_s("[M2] app class ", cls_name(p_object_getClass(app)));
        dump_methods_all(p_object_getClass(app));
    }
    dump_classes_matching();
    log1("[FACE] introspect2 end");
}

/* The face lab.
 *
 * The device's face library holds two faces, but the code for every face
 * is on the watch: NTKUtilitarianFace, NTKChronographFace, NTKColorAnalogFace,
 * NTKDigitalModularFace, NTKAlbumPhotoFace, NTKTimelapseFace, NTKSolarFace,
 * NTKAstronomyFace, NTKCharacterFace, NTKVideoFace, NTKUserPhotoFace,
 * NTKExtraLargeFace and NTKZeusAnalogFace all exist as classes.
 *
 * PPTCreateFaceOfStyle: hands back nil, so the question is which other
 * door into a face is open: the class initialiser, the library, or the
 * controller factory _newFaceControllerForFace:withConfiguration:.  This
 * probe looks at all three. */
static const char *g_face_classes[] = {
    "NTKFace", "NTKUtilitarianFace", "NTKUtilitarianNumbersFace",
    "NTKUtilitarianPillsFace", "NTKDigitalModularFace", "NTKChronographFace",
    "NTKColorAnalogFace", "NTKAlbumPhotoFace", "NTKTimelapseFace",
    "NTKSolarFace", "NTKAstronomyFace", "NTKCharacterFace", "NTKVideoFace",
    "NTKUserPhotoFace", "NTKExtraLargeFace", "NTKZeusAnalogFace",
    "PPTNTKBlankFace", "NTKFaceLibrary", "NTKFaceLibraryViewController",
};
#define N31_NLAB_CLASSES ((int)(sizeof(g_face_classes) / sizeof(g_face_classes[0])))

static void dump_class_methods_short(void *cls)
{
    if (!cls || !p_class_copyMethodList || !p_method_getName || !p_sel_getName) return;
    unsigned int n = 0;
    void *ms = p_class_copyMethodList(cls, &n);
    if (!ms) return;
    const char *cn = p_class_getName ? p_class_getName(cls) : "?";
    for (unsigned int i = 0; i < n; i++) {
        void *m = *(void **)((char *)ms + i * sizeof(void *));
        if (!m) continue;
        void *sel = p_method_getName(m);
        const char *nm = sel ? p_sel_getName(sel) : 0;
        if (!nm) continue;
        log1("[LAB] ");
        log_s("[LAB] ", cn);
        log1("[LAB] ");
        log_s("[LAB] ", nm);
    }
}

static void face_lab(void)
{
    log1("[LAB] begin");
    void *vc = get_shared_clock_vc();
    if (vc && !guest_flag("/var/mobile/n31_classmap",
                          "/private/var/mobile/n31_classmap"))
        log1("[LAB] face creation probe skipped (not armed)");

    /* 1. what do the face classes look like? */
    for (int i = 0; i < N31_NLAB_CLASSES; i++) {
        void *cls = p_objc_getClass ? p_objc_getClass(g_face_classes[i]) : 0;
        if (!cls) {
            log_s("[LAB] no class ", g_face_classes[i]);
            continue;
        }
        log_s("[LAB] class ", g_face_classes[i]);
        dump_class_methods_short(cls);
    }

    /* 2. PPTCreateFaceOfStyle: with the three plausible argument types.
     *
     * This call builds a face, and on this emulator building a face is
     * fatal (the tv boot died 13 lines after "[LAB] created (nil)").
     * It therefore runs only when the guest asks for it with
     * /var/mobile/n31_classmap - the same flag as the class map probe.
     */
    if (vc && guest_flag("/var/mobile/n31_classmap",
                         "/private/var/mobile/n31_classmap")) {
        /* 2026-12-10: disabled.  PPTCreateFaceOfStyle: is v12@0:4i8 - a
         * void return and an int argument.  Reading the result as an
         * object pointer is undefined behaviour, and passing an NSNumber
         * or an NSString where an int is expected is an ABI mismatch, so
         * the three "guessed argument types" in the older logs are not
         * evidence of anything. */
        log1("[LAB] PPTCreateFaceOfStyle: returns void - probe disabled");
    }

    /* 3. the library object: can a face be added to it? */
    if (vc) {
        void *libcls = p_objc_getClass("NTKFaceLibrary");
        if (libcls) {
            if (obj_responds(libcls, "sharedLibrary")) {
                void *lib = p_objc_msgSend(libcls, p_sel_registerName("sharedLibrary"));
                log_s("[LAB] NTKFaceLibrary sharedLibrary ", lib ? "yes" : "nil");
                if (lib) dump_class_methods_short(p_object_getClass(lib));
            } else {
                log1("[LAB] NTKFaceLibrary has no sharedLibrary");
            }
        }
    }
    log1("[LAB] end");
}

/* Render one face of any style.
 *
 * The device's face library holds two faces, but the code for every face
 * is on the watch: NTKUtilitarianFace, NTKChronographFace, NTKColorAnalogFace,
 * NTKDigitalModularFace, NTKAlbumPhotoFace, NTKTimelapseFace, NTKSolarFace,
 * NTKAstronomyFace, NTKCharacterFace, NTKVideoFace, NTKUserPhotoFace,
 * NTKExtraLargeFace and NTKZeusAnalogFace are all real classes, and
 * NTKClockViewController knows how to turn a face object into a view
 * controller (_newFaceControllerForFace:withConfiguration:).
 *
 * So the face is built directly, handed to the clock controller and the
 * resulting view controller is pushed on screen.  The style to render comes
 * from /var/mobile/n31_face_style inside the guest. */
#define N31_FACE_RENDER_BIT 0x00000080

static void lab2(void);

static void face_switch_done(void *ctx);

static unsigned int read_target_style(void);

typedef struct { unsigned int style; const char *cls; const char *name; } n31_face_cls;
static const n31_face_cls N31_FACE_CLASSES[] = {
    {  0, "NTKUtilitarianFace",      "utility"     },
    {  0, "NTKUtilitarianNumbersFace","utility-nums" },
    {  0, "NTKUtilitarianPillsFace", "utility-pills" },
    {  1, "NTKFace",                 "simple"      },
    {  2, "NTKChronographFace",      "chronograph" },
    {  3, "NTKColorAnalogFace",      "color"       },
    {  4, "NTKDigitalModularFace",   "modular"     },
    {  5, "NTKUserPhotoFace",        "photo"       },
    {  6, "NTKVideoFace",            "motion"      },
    {  7, "NTKTimelapseFace",        "timelapse"   },
    {  8, "NTKSolarFace",            "solar"       },
    {  9, "NTKAstronomyFace",        "astronomy"   },
    { 10, "NTKCharacterFace",        "mickey"      },
    { 12, "NTKExtraLargeFace",       "xlarge"      },
    { 13, "NTKAlbumPhotoFace",       "album"       },
    { 14, "NTKZeusAnalogFace",       "hermes"      },
};
#define N31_NFACE_CLASSES ((int)(sizeof(N31_FACE_CLASSES) / sizeof(N31_FACE_CLASSES[0])))

static const char *safe_class_name(void *obj)
{
    if (!obj) return "(nil)";
    const char *n = cls_name(p_object_getClass(obj));
    return n ? n : "?";
}

static void face_render(void)
{
    unsigned int style = read_target_style();
    log2("[FR] target style ", style);
    if (style == 200) { lab2(); return; }
    /* Adopt mode: target = 300 + style.  The face object is built and handed to the
     * clock controller as a library face, WITHOUT building a face view
     * controller.  The tour path (library switch) does not hit Jet's shader
     * compile, while pushing a fresh view controller does - so this mode tells
     * the two apart.  */
    int adopt = 0;
    if (style >= 300) { adopt = 1; style -= 300; }
    void *vc = get_shared_clock_vc();
    if (!vc) { log1("[FR] no clock vc"); return; }

    /* Mode B: switch to a face that is already in the library.  The target
     * file holds 100 + index in that case, so the library's own faces can be
     * photographed without building anything. */
    if (style >= 100) {
        unsigned int idx = style - 100;
        /* The switch only has an effect once the clock itself is on screen:
         * the library switch belongs to the clock view controller. */
        for (int i = 0; i < 90 && !g_clock_guest_up; i++) {
            if (p_sleep) p_sleep(1);
        }
        log2("[FR] clock guest up ", (unsigned)g_clock_guest_up);
        log2("[FR] library index ", idx);
        /* 2026-12-10 round 7: a bare function pointer is NOT a Block (a Block
         * is an object: isa + flags + reserved + invoke + descriptor).  Pass
         * nil instead.  See review package 11.14.5. */
        void *comp = 0;
        if (obj_responds(vc, "PPTSwitchToFaceAtIndex:withCompletion:")) {
            p_objc_msgSend(vc, p_sel_registerName("PPTSwitchToFaceAtIndex:withCompletion:"),
                           idx, comp);
            log1("[FR] asked for library index");
        } else {
            log1("[FR] no PPTSwitchToFaceAtIndex:");
        }
        for (int i = 0; i < 24; i++) {
            if (p_usleep) p_usleep(500000);
            log2("[FR] style now ", current_face_style());
        }
        log_s("[FR] ready ", face_style_name(100u + idx));
        return;
    }


    /* the face object for this style */
    void *chosen = 0;
    const char *chosen_name = 0;
    for (int i = 0; i < N31_NFACE_CLASSES && !chosen; i++) {
        if (N31_FACE_CLASSES[i].style != style) continue;
        void *cls = p_objc_getClass(N31_FACE_CLASSES[i].cls);
        if (!cls) { log_s("[FR] no class ", N31_FACE_CLASSES[i].cls); continue; }
        void *f = p_objc_msgSend(cls, p_sel_registerName("alloc"));
        if (!f) { log_s("[FR] alloc failed ", N31_FACE_CLASSES[i].cls); continue; }
        f = p_objc_msgSend(f, p_sel_registerName("init"));
        if (!f) { log_s("[FR] init failed ", N31_FACE_CLASSES[i].cls); continue; }
        unsigned int fs = 0xffffffffu;
        if (obj_responds(f, "faceStyle"))
            fs = (unsigned int)p_objc_msgSend(f, p_sel_registerName("faceStyle"));
        log_s("[FR] built ", N31_FACE_CLASSES[i].cls);
        log2("[FR] faceStyle ", fs);
        /* faceStyle reads 0 on a freshly built face - the library assigns
         * the style when it adopts the face - so the class table decides. */
        if (!chosen) { chosen = f; chosen_name = N31_FACE_CLASSES[i].cls; }
    }
    if (!chosen) { log2("[FR] no face for style ", style); return; }
    log_s("[FR] using ", chosen_name);

    if (adopt) {
        /* No new view controller: the clock controller adopts the face. */
        if (obj_responds(vc, "_selectFaceFromLibrary:")) {
            p_objc_msgSend(vc, p_sel_registerName("_selectFaceFromLibrary:"), chosen);
            log1("[FR] adopt asked");
            for (int i = 0; i < 24; i++) {
                if (p_usleep) p_usleep(500000);
                log2("[FR] style now ", current_face_style());
            }
            log_s("[FR] ready ", face_style_name(style));
        } else {
            log1("[FR] no _selectFaceFromLibrary:");
        }
        return;
    }

    /* the view controller for that face */
    void *fvc = 0;
    if (obj_responds(vc, "_newFaceControllerForFace:withConfiguration:")) {
        fvc = p_objc_msgSend(vc,
            p_sel_registerName("_newFaceControllerForFace:withConfiguration:"),
            chosen, 0);
    }
    log_s("[FR] face vc ", safe_class_name(fvc));
    if (!fvc) {
        /* Mode A: hand the face to the clock controller directly.  It keeps
         * the face library, so this is the door that does not need a view
         * controller to be built first. */
        if (obj_responds(vc, "_selectFaceFromLibrary:")) {
            p_objc_msgSend(vc, p_sel_registerName("_selectFaceFromLibrary:"), chosen);
            log1("[FR] asked the clock vc to select the face");
            for (int i = 0; i < 24; i++) {
                if (p_usleep) p_usleep(500000);
                log2("[FR] style now ", current_face_style());
            }
            log_s("[FR] ready ", face_style_name(style));
        }
        return;
    }

    /* put it on screen: the clock controller's navigation controller */
    void *nav = p_objc_msgSend(vc, p_sel_registerName("parentViewController"));
    log_s("[FR] nav ", safe_class_name(nav));
    if (nav && obj_responds(nav, "pushViewController:animated:")) {
        p_objc_msgSend(nav, p_sel_registerName("pushViewController:animated:"), fvc, 0);
        log1("[FR] pushed face vc");
        setup_app_grid_and_render(0);
        log_s("[FR] ready ", face_style_name(style));
        return;
    }
    /* fallback: child view controller of the clock */
    if (obj_responds(vc, "addChildViewController:")) {
        p_objc_msgSend(vc, p_sel_registerName("addChildViewController:"), fvc);
        log1("[FR] added child vc");
        setup_app_grid_and_render(0);
        log_s("[FR] ready ", face_style_name(style));
    }
}

/* The second lab: where does the face library live, and can the face view
 * controller be built without the clock controller's factory? */
static void lab2(void)
{
    log1("[LAB2] begin");
    void *vc = get_shared_clock_vc();

    /* the library object */
    void *libcls = p_objc_getClass("NTKFaceLibrary");
    if (libcls) {
        void *meta = p_object_getClass(libcls);
        log1("[LAB2] NTKFaceLibrary class methods:");
        dump_class_methods_short(meta);
        static const char *cands[] = {"sharedLibrary", "defaultLibrary",
                                      "currentLibrary", "sharedInstance", "faceLibrary"};
        for (unsigned int i = 0; i < sizeof(cands) / sizeof(cands[0]); i++) {
            if (!obj_responds(libcls, cands[i])) continue;
            void *lib = p_objc_msgSend(libcls, p_sel_registerName(cands[i]));
            log_s("[LAB2] library via ", cands[i]);
            log_s("[LAB2] library class ", safe_class_name(lib));
            if (lib) {
                log2("[LAB2] numberOfLibraryFaces ",
                     (unsigned int)p_objc_msgSend(lib, p_sel_registerName("numberOfLibraryFaces")));
                unsigned int n = (unsigned int)p_objc_msgSend(lib, p_sel_registerName("numberOfAddableFaceStyles"));
                log2("[LAB2] addable styles ", n);
                for (unsigned int k = 0; k < n && k < 20; k++) {
                    unsigned int st = (unsigned int)p_objc_msgSend(lib,
                        p_sel_registerName("addableFaceStyleAtIndex:"), k);
                    log2("[LAB2] addable style ", st);
                }
            }
        }
    } else {
        log1("[LAB2] no NTKFaceLibrary class");
    }

    /* library accessors on the clock controller */
    if (vc) {
        static const char *acc[] = {"faceLibrary", "_faceLibrary", "library",
                                    "faceLibraryController", "watchFaceLibrary",
                                    "faceLibraryViewController"};
        for (unsigned int i = 0; i < sizeof(acc) / sizeof(acc[0]); i++) {
            if (!obj_responds(vc, acc[i])) continue;
            void *lib = p_objc_msgSend(vc, p_sel_registerName(acc[i]));
            log_s("[LAB2] clock vc ", acc[i]);
            log_s("[LAB2] -> class ", safe_class_name(lib));
        }
    }

    /* the face view controller class */
    void *fvccls = p_objc_getClass("NTKFaceViewController");
    if (fvccls) {
        log1("[LAB2] NTKFaceViewController methods:");
        dump_class_methods_short(fvccls);
    } else {
        log1("[LAB2] no NTKFaceViewController class");
    }

    /* build a face and try to make the view controller ourselves */
    void *cls = p_objc_getClass("NTKExtraLargeFace");
    if (cls && fvccls) {
        void *face = p_objc_msgSend(cls, p_sel_registerName("alloc"));
        face = p_objc_msgSend(face, p_sel_registerName("init"));
        log_s("[LAB2] built face ", safe_class_name(face));
        if (face && obj_responds(fvccls, "initWithFace:configuration:")) {
            void *fvc = p_objc_msgSend(fvccls, p_sel_registerName("initWithFace:configuration:"),
                                       face, 0);
            log_s("[LAB2] direct face vc ", safe_class_name(fvc));
        } else {
            log1("[LAB2] no initWithFace:configuration:");
        }
    }
    log1("[LAB2] end");
}
/* Bring the clock face to the front.
 *
 * On watchOS 2 the app grid and the clock face share the Carousel's
 * window, and the clock is not simply a view controller that can be
 * pushed: the Carousel has its own entry points for it -
 * "ShowClockFace", "ReturnToClockFace" and "_bringUpClockAndPerformBlock:"
 * on the main view controller.  Without this the face is switched in the
 * clock controller while the app grid stays on the panel, and the
 * photograph shows the launcher instead of the face. */
static void face_bring_up_clock(void)
{
    void *mvc = g_mvc;
    if (!mvc || !p_objc_msgSend) return;
    if (obj_responds(mvc, "ShowClockFace")) {
        p_objc_msgSend(mvc, p_sel_registerName("ShowClockFace"), 0);
        log1("[CAP] ShowClockFace");
        return;
    }
    if (obj_responds(mvc, "ReturnToClockFace")) {
        p_objc_msgSend(mvc, p_sel_registerName("ReturnToClockFace"), 0);
        log1("[CAP] ReturnToClockFace");
        return;
    }
    log1("[CAP] no ShowClockFace/ReturnToClockFace");
}

/* The completion block of PPTSwitchToFaceAtIndex:withCompletion:. */
static void face_switch_done(void *ctx)
{
    (void)ctx;
    log2("[FACE] switch completion ", current_face_style());
}

/* Try every safe way the system offers to show a face style, and report
 * what the clock controller confirms afterwards.  Nothing here builds a
 * face: creating one aborts the Carousel in Apple's Jet framework. */
static unsigned int try_face_style(unsigned int style)
{
    void *vc = get_shared_clock_vc();
    void *app = get_carousel_app();
    unsigned int before = current_face_style();
    unsigned int after = before;
    long idx = face_index_for_style(style);

    /* a) the face that is already in the library is built and selected.
     * This is what the plain build does for MODULAR, and it is what makes
     * the clock show a face at all.  Building a face that the device does
     * not have is fatal (Jet's shader assert), so it is only done for the
     * styles the library knows. */
    /* 2026-12-10: PPTCreateFaceOfStyle: is declared v12@0:4i8 - it returns
     * void.  The old code read the result as an object pointer, which is
     * undefined behaviour: the "[FACE] built (nil)" lines in the older
     * logs are whatever happened to be in x0 after the call, not a nil
     * return.  The call is therefore not made here at all. */
    if (idx >= 0 && vc) log2("[FACE] style has library index ", (unsigned int)idx);

    /* b) the index the system maps the style to */
    if (idx >= 0 && vc && obj_responds(vc, "PPTSwitchToFaceAtIndex:withCompletion:")) {
        p_objc_msgSend(vc, p_sel_registerName("PPTSwitchToFaceAtIndex:withCompletion:"),
                       (unsigned int)idx, 0);
        after = current_face_style();
        log2("[FACE] try index ", (unsigned int)idx);
        log2("[FACE]   style=", after);
        if (after == style) return after;
    }

    /* b) the style number itself */
    if (vc && obj_responds(vc, "PPTSwitchToFaceAtIndex:withCompletion:")) {
        p_objc_msgSend(vc, p_sel_registerName("PPTSwitchToFaceAtIndex:withCompletion:"),
                       style, 0);
        after = current_face_style();
        log1("[FACE] try style");
        log2("[FACE]   style=", after);
        if (after == style) return after;
    }

    /* c) the Carousel's own entry point */
    if (app && obj_responds(app, "switchToFace:")) {
        p_objc_msgSend(app, p_sel_registerName("switchToFace:"), style);
        after = current_face_style();
        log1("[FACE] try switchToFace");
        log2("[FACE]   style=", after);
        if (after == style) return after;
    }

    /* d) the Carousel's own switching blocks.  The test harness builds a
     * face and zooms out and in to it; the block it returns does the
     * actual switch.  The returned block is called through its invoke pointer. */
    if (app && idx >= 0 && obj_responds(app, "_clockSwitchingBlockWithFaceIndex:testName:testOptions:")) {
        void *blk = p_objc_msgSend(app,
            p_sel_registerName("_clockSwitchingBlockWithFaceIndex:testName:testOptions:"),
            (unsigned int)idx, nsstr(""), 0);
        log1("[FACE] got a switching block");
        if (blk) {
            /* A block is an object {isa, flags, reserved, invoke, descriptor}: call its invoke
             * with the block itself as the first argument (it used to be called
             * as a bare function pointer). */
            struct { void *isa; int flags; int reserved; void (*invoke)(void *); } *bl = blk;
            if (bl->invoke) bl->invoke(blk);
            after = current_face_style();
            log2("[FACE]   style=", after);
            if (after == style) return after;
        }
    }

    /* e) 2026-12-10 round 7 correction.  This branch used to pass a bare
     * function pointer as the completion.  That is an ABI error: a Block is
     * an object (isa + flags + reserved + invoke + descriptor), not a
     * function pointer.  It is now nil.
     *
     * Note this whole method is dead in practice anyway: the offline
     * disassembly shows PPTSwitchToFaceAtIndex:withCompletion: forwards to
     * self->_libraryViewController, which is nil until the face switcher has
     * been presented (review package 11.14.5).  The working path is mode 4
     * "makeface": defaultFaceOfStyle: -> addLibraryFace: ->
     * _selectFaceFromLibrary:. */
    if (vc && obj_responds(vc, "PPTSwitchToFaceAtIndex:withCompletion:")) {
        p_objc_msgSend(vc, p_sel_registerName("PPTSwitchToFaceAtIndex:withCompletion:"),
                       style, 0);
        after = current_face_style();
        log1("[FACE] try style+completion");
        log2("[FACE]   style=", after);
        if (after == style) return after;
    }

    return after;
}

/* --------------------------------------------------------------------- *
 *  The "create" build: build one face that is not in the library.
 *
 *  This is the only way to reach the twelve styles the iPhone would
 *  install, and it is fatal on this emulator: building the face makes
 *  Apple's Jet framework compile an OpenGL shader that the emulator's
 *  GL stub cannot produce, and the null shader aborts the Carousel.
 *
 *  The style to build comes from a file inside the guest, so one shim
 *  binary can test every style:
 *
 *      /var/mobile/n31_face_style      (a single decimal number)
 *
 *  Written by rebuild/03-install-shim.sh, read by the shim.
 * --------------------------------------------------------------------- */
#define N31_FACE_CREATE_BIT 0x40000000

static unsigned int read_target_style(void)
{
    const char *paths[2];
    paths[0] = "/var/mobile/n31_face_style";
    paths[1] = "/private/var/mobile/n31_face_style";
    for (int i = 0; i < 2; i++) {
        int fd = p_open(paths[i], O_RDONLY, 0);
        if (fd < 0) continue;
        char buf[32];
        long n = p_read(fd, buf, (size_t)(sizeof(buf) - 1));
        p_close(fd);
        if (n <= 0) continue;
        buf[n] = 0;
        unsigned int v = 0;
        int digits = 0;
        for (int k = 0; buf[k]; k++) {
            if (buf[k] < '0' || buf[k] > '9') break;
            v = v * 10u + (unsigned int)(buf[k] - '0');
            digits++;
        }
        if (!digits) continue;
        log2("[FACE] target style ", v);
        return v;
    }
    log1("[FACE] no target style file");
    return 0xffffffffu;
}

static void face_create_and_switch(void)
{
    unsigned int style = read_target_style();
    if (style == 0xffffffffu) return;
    void *vc = get_shared_clock_vc();
    if (!vc) return;
    /* What does the guest's GL stack say about shader compilation right
     * before the call that aborts the Carousel? */
    gl_probe(0);
    if (!obj_responds(vc, "PPTCreateFaceOfStyle:")) {
        log1("[FACE] no PPTCreateFaceOfStyle:");
        return;
    }
    /* 2026-12-10: PPTCreateFaceOfStyle: returns void (v12@0:4i8).  The old
     * code read the result as an object pointer, which is undefined, so
     * this path no longer calls it. */
    log1("[FACE] PPTCreateFaceOfStyle: returns void - create probe disabled");
    (void)style;
}

/* Show the next face of the tour on the main queue. */
static void face_tour_show_next(void *ctx)
{
    (void)ctx;
    if (g_face_tour_done) return;
    if (g_face_tour >= N31_NFACES) {
        g_face_tour_done = 1;
        log1("[FACE] tour complete");
        /* The system's own face switcher: it presents the faces the
         * device has, and it may materialise more of them. */
        void *vc = get_shared_clock_vc();
        if (vc && obj_responds(vc, "PPTShowFaceSwitcherWithCompletion:")) {
            p_objc_msgSend(vc, p_sel_registerName("PPTShowFaceSwitcherWithCompletion:"), 0);
            log1("[FACE] showed the face switcher");
            dump_face_map("after-switcher");
        }
        return;
    }
    unsigned int style = N31_FACES[g_face_tour].style;
    if (g_face_tour == 0) { gl_probe(0); face_lab(); }
    face_bring_up_clock();
    if (g_face_tour == 0) {
        /* the library the system ships, before anything is touched */
        restore_face_library();
    }
    unsigned int before = current_face_style();
    unsigned int after = try_face_style(style);
    if (after != 0xffffffffu && (after == style || after != before)) {
        log_s("[FACE] ready ", face_style_name(after));
    } else {
        log_s("[FACE] failed ", N31_FACES[g_face_tour].name);
    }
    g_face_tour++;
    g_face_tour_step++;
}

/* The tour thread. It advances one face per round and leaves each face on
 * screen long enough to be photographed. */
static void *face_tour_fn(void *arg)
{
    (void)arg;
    if (p_sleep) p_sleep(3);
    for (int i = 0; i < 200; i++) {
        if (g_face_tour_done) break;
        if (p_dispatch_async_f && p_main_q) {
            p_dispatch_async_f(p_main_q, 0, face_tour_show_next);
        }
        if (p_usleep) p_usleep(N31_FACE_HOLD_US);
        else if (p_sleep) p_sleep(8);
    }
    log1("[FACE] tour thread finished");
    return 0;
}

/* ===================================================================== *
 *  2026-12-10: read-only probe modes, selected by a guest file.
 *
 *  The 6th round of experiments needs three things the older probes could
 *  not do, and all three must not build a face and must not change the
 *  library:
 *
 *    /var/mobile/n31_probe = "stylename"
 *        the name -> style / name -> index lookup, with the library state
 *        recorded before and after, so one boot answers "does read-only
 *        introspection create a face or change the library?"
 *    /var/mobile/n31_probe = "viewtree"
 *        the view hierarchy of the clock controller, with real frames: the
 *        only way to say which view is the large modular complication
 *        without guessing a rectangle.
 *    /var/mobile/n31_probe = "seq"
 *        one boot that switches between the library's own faces and then
 *        adopts freshly built face objects, recording object identity,
 *        class, style, configuration, the view tree and the GL state at
 *        every step.
 *
 *  Modes 1-3 never call PPTCreateFaceOfStyle: (it returns void, see
 *  face_typesig), never call _restoreLibrary and never enable addable faces.
 *
 *  Mode 4 ("makeface", 2026-12-10 round 7) is the one mode that does build a
 *  face, because the offline disassembly of the dyld shared cache proved
 *  that the only factory that can reach the other 13 styles is
 *  +[NTKFace defaultFaceOfStyle:].  It builds exactly one face of one style,
 *  adds it to the library and selects it through the clock controller.  It
 *  still never calls PPTCreateFaceOfStyle: (that one only makes a snapshot
 *  face and never touches the library).
 * ===================================================================== */

/* The style the makeface probe builds.  Overridden by the content of
 * /var/mobile/n31_probe ("makeface=<n>").  Default 3 (ColorAnalog) so the
 * result is visibly different from library index 0 (MODULAR, style 4) and
 * index 1 (X-LARGE, style 12). */
static unsigned int g_mf_style = 3;

static int n31_probe_mode(void)
{
    const char *paths[2];
    paths[0] = "/var/mobile/n31_probe";
    paths[1] = "/private/var/mobile/n31_probe";
    for (int i = 0; i < 2; i++) {
        int fd = p_open(paths[i], O_RDONLY, 0);
        if (fd < 0) continue;
        char buf[32];
        long n = p_read(fd, buf, (size_t)(sizeof(buf) - 1));
        p_close(fd);
        if (n <= 0) continue;
        buf[n] = 0;
        for (int k = 0; buf[k]; k++)
            if (buf[k] >= 'A' && buf[k] <= 'Z') buf[k] = (char)(buf[k] + 32);
        log_s("[MODE] probe file says ", buf);
        if (has_sub(buf, "stylename")) return 1;
        if (has_sub(buf, "seq")) return 2;
        if (has_sub(buf, "viewtree")) return 3;
        if (has_sub(buf, "makeface")) {
            const char *eq = 0;
            for (int k = 0; buf[k]; k++)
                if (buf[k] == '=' || buf[k] == ':') { eq = &buf[k + 1]; break; }
            if (eq) {
                unsigned int v = 0;
                for (int k = 0; eq[k] >= '0' && eq[k] <= '9'; k++)
                    v = v * 10u + (unsigned int)(eq[k] - '0');
                if (v <= 20u) g_mf_style = v;
            }
            log2("[MODE] makeface style ", g_mf_style);
            return 4;
        }
        log1("[MODE] unknown probe mode");
        return 0;
    }
    return 0;
}

/* A decimal log line: log2 prints hex, and geometry is easier to read in
 * decimal. */
static void log_d(const char *a, int v)
{
    char tmp[16];
    int neg = 0, i = 0, n;
    unsigned int u;
    if (v < 0) { neg = 1; u = (unsigned int)(-v); } else u = (unsigned int)v;
    if (!u) tmp[i++] = '0';
    while (u) { tmp[i++] = (char)('0' + (u % 10u)); u /= 10u; }
    n = appc(lbuf, LOG_PRE, a);
    if (neg) lbuf[n++] = '-';
    while (i > 0) lbuf[n++] = tmp[--i];
    lbuf[n++] = '\n';
    emit(n);
}

static const char *n31_cstr(void *s)
{
    if (!s || !p_objc_msgSend) return "(nil)";
    if (!obj_responds(s, "UTF8String")) return "(no-utf8)";
    {
        const char *c = ((const char *(*)(void *, void *))p_objc_msgSend)(s,
                         p_sel_registerName("UTF8String"));
        return c ? c : "(null)";
    }
}

/* The library instance.  There is no accessor for it on the clock
 * controller (get_face_library proves that on every boot), so it is found
 * by walking the object ivars of the whole class chain and asking each one
 * whether it is an NTKFaceLibrary.  Read only. */
static void *find_library_object(void *vc)
{
    if (!vc || !p_class_copyIvarList || !p_ivar_getName || !p_object_getIvar) return 0;
    void *libcls = p_objc_getClass ? p_objc_getClass("NTKFaceLibrary") : 0;
    void *cls = p_object_getClass(vc);
    unsigned int depth = 0;
    while (cls && depth < 8) {
        unsigned int n = 0;
        void *ivars = p_class_copyIvarList(cls, &n);
        if (ivars) {
            for (unsigned int i = 0; i < n; i++) {
                void *iv = *(void **)((char *)ivars + i * sizeof(void *));
                if (!iv) continue;
                const char *enc = p_ivar_getTypeEncoding ? p_ivar_getTypeEncoding(iv) : 0;
                if (!enc || (enc[0] != '@' && enc[0] != '#')) continue;
                void *val = p_object_getIvar(vc, iv);
                if (!val) continue;
                unsigned long raw = (unsigned long)val;
                if (raw < 0x1000ul || raw > 0x50000000ul) continue;
                const char *nm = p_ivar_getName(iv);
                const char *cn = obj_name(val);
                log_s("[LIBF] ivar ", nm ? nm : "?");
                log_s("[LIBF]   = ", cn ? cn : "?");
                if (libcls && obj_responds(val, "isKindOfClass:") &&
                    (unsigned int)p_objc_msgSend(val, p_sel_registerName("isKindOfClass:"), libcls))
                    return val;
            }
            if (p_free) p_free(ivars);
        }
        cls = p_class_getSuperclass ? p_class_getSuperclass(cls) : 0;
        depth++;
    }
    log1("[LIBF] no NTKFaceLibrary ivar on the clock vc class chain");
    return 0;
}

/* The state of the face library, read only. */
static void lib_state(const char *tag)
{
    void *vc = get_shared_clock_vc();
    log1("[LS] ----");
    log_s("[LS] tag ", tag);
    log_s("[LS] clock vc ", obj_name(vc));
    log2("[LS] current style ", current_face_style());
    void *lib = find_library_object(vc);
    log_s("[LS] library ", obj_name(lib));
    if (!lib) return;
    unsigned int n = 0;
    if (obj_responds(lib, "numberOfLibraryFaces")) {
        n = (unsigned int)p_objc_msgSend(lib, p_sel_registerName("numberOfLibraryFaces"));
        log2("[LS] numberOfLibraryFaces ", n);
    }
    if (obj_responds(lib, "selectedFaceIndex"))
        log2("[LS] selectedFaceIndex ",
             (unsigned int)p_objc_msgSend(lib, p_sel_registerName("selectedFaceIndex")));
    if (obj_responds(lib, "numberOfAddableFaceStyles")) {
        unsigned int a = (unsigned int)p_objc_msgSend(lib, p_sel_registerName("numberOfAddableFaceStyles"));
        log2("[LS] numberOfAddableFaceStyles ", a);
        for (unsigned int i = 0; i < a && i < 24; i++)
            log2("[LS]   addable style ",
                 (unsigned int)p_objc_msgSend(lib, p_sel_registerName("addableFaceStyleAtIndex:"), i));
    }
    for (unsigned int i = 0; i < n && i < 16; i++) {
        void *f = obj_responds(lib, "libraryFaceAtIndex:")
                ? p_objc_msgSend(lib, p_sel_registerName("libraryFaceAtIndex:"), i) : 0;
        log_s("[LS] face ", u2s(i));
        log_s("[LS]   ptr ", u2s((unsigned int)(unsigned long)f));
        log_s("[LS]   class ", obj_name(f));
        if (!f) continue;
        if (obj_responds(f, "faceStyle"))
            log2("[LS]   faceStyle ", (unsigned int)p_objc_msgSend(f, p_sel_registerName("faceStyle")));
        if (obj_responds(f, "faceIdentifier"))
            log_s("[LS]   ident ", n31_cstr(p_objc_msgSend(f, p_sel_registerName("faceIdentifier"))));
        if (obj_responds(f, "configuration"))
            log_s("[LS]   config ", obj_name(p_objc_msgSend(f, p_sel_registerName("configuration"))));
        if (obj_responds(lib, "indexOfLibraryFace:"))
            log2("[LS]   indexOf ",
                 (unsigned int)p_objc_msgSend(lib, p_sel_registerName("indexOfLibraryFace:"), f));
    }
    if (obj_responds(lib, "selectedLibraryFace")) {
        void *sf = p_objc_msgSend(lib, p_sel_registerName("selectedLibraryFace"));
        log_s("[LS] selectedLibraryFace ", obj_name(sf));
        log_s("[LS]   ptr ", u2s((unsigned int)(unsigned long)sf));
    }
}

/* The view hierarchy under the clock controller, with real frames. */
static void view_tree_node(void *v, unsigned int depth, int *count)
{
    if (!v || depth > 8 || *count >= 160) return;
    (*count)++;
    {
        cg_rect f = ((cg_rect (*)(void *, void *))p_objc_msgSend)(v, p_sel_registerName("frame"));
        log_s("[VT] depth ", u2s(depth));
        log_s("[VT]   class ", obj_name(v));
        log_d("[VT]   x10 ", (int)(f.x * 10.0f));
        log_d("[VT]   y10 ", (int)(f.y * 10.0f));
        log_d("[VT]   w10 ", (int)(f.w * 10.0f));
        log_d("[VT]   h10 ", (int)(f.h * 10.0f));
    }
    if (obj_responds(v, "isHidden"))
        log2("[VT]   hidden ", (unsigned int)p_objc_msgSend(v, p_sel_registerName("isHidden")));
    if (obj_responds(v, "alpha")) {
        double a = ((double (*)(void *, void *))p_objc_msgSend)(v, p_sel_registerName("alpha"));
        log_d("[VT]   alpha100 ", (int)(a * 100.0));
    }
    if (obj_responds(v, "text")) {
        void *t = p_objc_msgSend(v, p_sel_registerName("text"));
        if (t) log_s("[VT]   text ", n31_cstr(t));
    }
    if (!obj_responds(v, "subviews")) return;
    {
        void *subs = p_objc_msgSend(v, p_sel_registerName("subviews"));
        unsigned int sc = subs ? (unsigned int)p_objc_msgSend(subs, p_sel_registerName("count")) : 0;
        for (unsigned int i = 0; i < sc && i < 40; i++)
            view_tree_node(p_objc_msgSend(subs, p_sel_registerName("objectAtIndex:"), i),
                           depth + 1, count);
    }
}

static void view_tree(const char *tag)
{
    void *vc = get_shared_clock_vc();
    log1("[VT] ----");
    log_s("[VT] tag ", tag);
    log_s("[VT] clock vc ", obj_name(vc));
    if (!vc || !obj_responds(vc, "view")) { log1("[VT] no view"); return; }
    {
        void *view = p_objc_msgSend(vc, p_sel_registerName("view"));
        log_s("[VT] root ", obj_name(view));
        int count = 0;
        view_tree_node(view, 0, &count);
        log2("[VT] nodes ", (unsigned int)count);
    }
}

/* ---- mode 4: the original factory path, one style per boot ----
 *
 *  Found by offline disassembly of dyld_shared_cache_armv7k (review package
 *  11.14, REBUILD 21):
 *
 *    +[NTKFace defaultFaceOfStyle:]
 *      = [[[NTKFace _faceClassForStyle:style] alloc] init]
 *        -> applyDefaultConfiguration -> face->_faceStyle = style
 *    -[NTKFaceLibrary addLibraryFace:]
 *      = [_libraryFaces addObject:face] -> [self _handleLibraryFaceAdded:face]
 *    -[NTKClockViewController _selectFaceFromLibrary:]
 *      = if (![face isEqual:[lib selectedFace]])
 *            [lib setSelectedFace:face]; [self _makeSelectedLibraryFaceVisible];
 *
 *  setSelectedFace: is setSelectedFaceIndex:[indexOfLibraryFace:], and
 *  setSelectedFaceIndex: returns early when numberOfLibraryFaces <= idx, so
 *  the face MUST already be in the library.  This probe therefore adds it
 *  first and only then selects it.
 *
 *  One boot, one style, three observable stages. */
static int g_mf_step = 0;
static int g_mf_done = 0;

static void mf_report(const char *tag)
{
    for (int i = 0; i < 24; i++) if (p_usleep) p_usleep(500000);
    lib_state(tag);
    view_tree(tag);
    log_s("[MF] ready ", tag);
}

static void *make_default_face(unsigned int style)
{
    void *cls = p_objc_getClass ? p_objc_getClass("NTKFace") : 0;
    if (!cls) { log1("[MF] no NTKFace class"); return 0; }
    if (!obj_responds(cls, "defaultFaceOfStyle:")) {
        log1("[MF] +defaultFaceOfStyle: not found on NTKFace");
        return 0;
    }
    log2("[MF] defaultFaceOfStyle style ", style);
    void *f = p_objc_msgSend(cls, p_sel_registerName("defaultFaceOfStyle:"), (int)style);
    log_s("[MF]   face ", obj_name(f));
    log_s("[MF]   ptr ", u2s((unsigned int)(unsigned long)f));
    if (f && obj_responds(f, "faceStyle"))
        log2("[MF]   faceStyle ", (unsigned int)p_objc_msgSend(f, p_sel_registerName("faceStyle")));
    return f;
}

static void face_make_step(void *ctx)
{
    (void)ctx;
    if (g_mf_done) return;
    switch (g_mf_step) {
    case 0:
        face_bring_up_clock();
        for (int i = 0; i < 12; i++) if (p_usleep) p_usleep(500000);
        lib_state("m0-initial");
        view_tree("m0-initial");
        log_s("[MF] ready ", "m0-initial");
        break;
    case 1: {
        void *f = make_default_face(g_mf_style);
        void *vc = get_shared_clock_vc();
        void *lib = find_library_object(vc);
        if (!f || !lib) { log1("[MF] no face or no library, stopping"); g_mf_done = 1; break; }
        if (!obj_responds(lib, "addLibraryFace:")) {
            log1("[MF] no addLibraryFace:, stopping");
            g_mf_done = 1;
            break;
        }
        log1("[MF] addLibraryFace:");
        p_objc_msgSend(lib, p_sel_registerName("addLibraryFace:"), f);
        mf_report("m1-added");
        break;
    }
    case 2: {
        void *vc = get_shared_clock_vc();
        void *lib = find_library_object(vc);
        if (!vc || !lib) { log1("[MF] no vc/library, stopping"); g_mf_done = 1; break; }
        unsigned int n = obj_responds(lib, "numberOfLibraryFaces")
                ? (unsigned int)p_objc_msgSend(lib, p_sel_registerName("numberOfLibraryFaces")) : 0;
        if (!n) { log1("[MF] empty library, stopping"); g_mf_done = 1; break; }
        void *f = p_objc_msgSend(lib, p_sel_registerName("libraryFaceAtIndex:"), n - 1);
        log_s("[MF] selecting ", obj_name(f));
        log_s("[MF]   ptr ", u2s((unsigned int)(unsigned long)f));
        if (!f || !obj_responds(vc, "_selectFaceFromLibrary:")) {
            log1("[MF] no face or no _selectFaceFromLibrary:, stopping");
            g_mf_done = 1;
            break;
        }
        p_objc_msgSend(vc, p_sel_registerName("_selectFaceFromLibrary:"), f);
        log1("[MF] _selectFaceFromLibrary: asked");
        mf_report("m2-selected");
        break;
    }
    default:
        gl_probe(0);
        log1("[MF] makeface complete");
        g_mf_done = 1;
        break;
    }
    g_mf_step++;
}

static void *face_make_fn(void *arg)
{
    (void)arg;
    if (p_sleep) p_sleep(5);
    for (int i = 0; i < 40 && !g_mf_done; i++) {
        if (p_dispatch_async_f && p_main_q)
            p_dispatch_async_f(p_main_q, 0, face_make_step);
        if (p_usleep) p_usleep(22000000);
        else if (p_sleep) p_sleep(22);
    }
    log1("[MF] thread finished");
    return 0;
}

/* ---- the one-boot sequence: library switch, then adopt ---- */
static int g_seq_step = 0;
static int g_seq_done = 0;

static void seq_report(const char *tag)
{
    for (int i = 0; i < 24; i++) if (p_usleep) p_usleep(500000);
    lib_state(tag);
    view_tree(tag);
    log_s("[SEQ] ready ", tag);
}

static void seq_switch_index(unsigned int idx, const char *tag)
{
    void *vc = get_shared_clock_vc();
    if (!vc) { log1("[SEQ] no clock vc"); return; }
    if (!obj_responds(vc, "PPTSwitchToFaceAtIndex:withCompletion:")) {
        log1("[SEQ] no PPTSwitchToFaceAtIndex:withCompletion:");
        return;
    }
    log2("[SEQ] switch to library index ", idx);
    /* 2026-12-10 round 7: nil completion, not a bare function pointer
     * (a Block is an object, see review package 11.14.5). */
    p_objc_msgSend(vc, p_sel_registerName("PPTSwitchToFaceAtIndex:withCompletion:"),
                   idx, 0);
    seq_report(tag);
}

static void seq_adopt(const char *clsname, const char *tag)
{
    void *vc = get_shared_clock_vc();
    void *cls = p_objc_getClass(clsname);
    if (!vc || !cls) { log1("[SEQ] adopt: no vc or no class"); return; }
    void *f = p_objc_msgSend(cls, p_sel_registerName("alloc"));
    f = f ? p_objc_msgSend(f, p_sel_registerName("init")) : 0;
    log_s("[SEQ] built ", obj_name(f));
    log_s("[SEQ]   ptr ", u2s((unsigned int)(unsigned long)f));
    if (f && obj_responds(f, "faceStyle"))
        log2("[SEQ]   faceStyle ", (unsigned int)p_objc_msgSend(f, p_sel_registerName("faceStyle")));
    if (!f) return;
    if (!obj_responds(vc, "_selectFaceFromLibrary:")) {
        log1("[SEQ] no _selectFaceFromLibrary:");
        return;
    }
    p_objc_msgSend(vc, p_sel_registerName("_selectFaceFromLibrary:"), f);
    log1("[SEQ] adopt asked");
    seq_report(tag);
}

static void face_seq_step(void *ctx)
{
    (void)ctx;
    if (g_seq_done) return;
    switch (g_seq_step) {
    case 0:
        face_bring_up_clock();
        for (int i = 0; i < 12; i++) if (p_usleep) p_usleep(500000);
        lib_state("s0-initial");
        view_tree("s0-initial");
        log_s("[SEQ] ready ", "s0-initial");
        break;
    case 1: seq_switch_index(0, "s1-library-index0"); break;
    case 2: seq_switch_index(1, "s2-library-index1"); break;
    case 3: seq_switch_index(0, "s3-library-index0-again"); break;
    case 4: seq_adopt("NTKDigitalModularFace", "s4-adopt-modular"); break;
    case 5: seq_adopt("NTKExtraLargeFace", "s5-adopt-xlarge"); break;
    default:
        gl_probe(0);
        log1("[SEQ] sequence complete");
        g_seq_done = 1;
        break;
    }
    g_seq_step++;
}

static void *face_seq_fn(void *arg)
{
    (void)arg;
    if (p_sleep) p_sleep(5);
    for (int i = 0; i < 40 && !g_seq_done; i++) {
        if (p_dispatch_async_f && p_main_q)
            p_dispatch_async_f(p_main_q, 0, face_seq_step);
        if (p_usleep) p_usleep(22000000);
        else if (p_sleep) p_sleep(22);
    }
    log1("[SEQ] thread finished");
    return 0;
}
static void seed_watch_faces(void *cvc)
{
    /* The clock face lives in NCClockViewController (a subclass of
     * NanoTimeKit's NTKClockViewController), not in the tile navigation
     * controller that the view-controller tree walk used to find. */
    void *face = get_shared_clock_vc();
    if (!face) {
        face = find_face_vc(cvc, 0);
        if (!face && g_mvc) face = find_face_vc(g_mvc, 0);
    }
    log_s("[CAP] face vc=", obj_name(face ? face : cvc));
    if (g_faces_seeded) return;
    g_faces_seeded = 1;
    int mode = n31_probe_mode();
    if (mode) {
        /* One question per boot.  These modes are read only: they do not
         * enable addable faces, do not restore the library, do not start
         * the tour and never build a face. */
        log2("[MODE] probe mode ", (unsigned int)mode);
        if (mode == 1) {
            lib_state("before-stylename");
            face_name_maps();
            lib_state("after-stylename");
            log1("[MODE] stylename done");
        } else if (mode == 2) {
            if (p_pthread_create) {
                unsigned long tid[4] = {0, 0, 0, 0};
                p_pthread_create(tid, 0, face_seq_fn, 0);
                log1("[SEQ] started sequence thread");
            }
        } else if (mode == 4) {
            if (p_pthread_create) {
                unsigned long tid[4] = {0, 0, 0, 0};
                p_pthread_create(tid, 0, face_make_fn, 0);
                log1("[MF] started makeface thread");
            }
        } else {
            lib_state("viewtree");
            view_tree("viewtree");
            log1("[MODE] viewtree done");
        }
        return;
    }
    enable_all_faces(face);
    if (face && obj_responds(face, "PPTCurrentFaceStyle")) {
        unsigned cur = (unsigned int)p_objc_msgSend(face, p_sel_registerName("PPTCurrentFaceStyle"));
        log2("[CAP] face style before=", cur);
    }
    /* The Carousel test harness creates the face, puts it in the library
     * and selects it. The tour walks every face the system ships; the host
     * photographs each one as the tour announces it.
     *
     * The tour is armed by the presence of /tmp/n31_facetour in the guest:
     * the emulator already uses that channel for /tmp/n31_surfid.bin, so no
     * new plumbing is needed. */
    if (CAP_HOOKS & N31_FACE_RENDER_BIT) {
        face_render();
    } else if (CAP_HOOKS & N31_FACE_CREATE_BIT) {
        face_create_and_switch();
    } else if (CAP_HOOKS & N31_FACE_TOUR_BIT) {
        if (!g_face_tour_started) {
            g_face_tour_started = 1;
            g_face_tour = 0;
            log1("[FACE] tour armed");
            if (p_pthread_create) {
                unsigned long tid[4] = {0, 0, 0, 0};
                p_pthread_create(tid, 0, face_tour_fn, 0);
                log1("[FACE] started tour thread");
            face_introspect();
            }
        }
    }
    /* else: no face-specific mode was selected. This used to call
     * switch_watch_face("modular"), which has no definition in this tree
     * (F-008); the pinned binary predates the call, so this is the same
     * behaviour it has. */
    if (face && obj_responds(face, "PPTCurrentFaceStyle")) {
        unsigned cur = (unsigned int)p_objc_msgSend(face, p_sel_registerName("PPTCurrentFaceStyle"));
        log2("[CAP] face style after=", cur);
    }
}

static void enter_clock_mode(void)
{
    if (!g_mvc || !p_objc_msgSend) return;
    g_in_clock_mode = 1;
    void *lvc = p_objc_msgSend(g_mvc, p_sel_registerName("launcherViewController"));
    void *lpar = lvc ? p_objc_msgSend(lvc, p_sel_registerName("parentViewController")) : 0;
    void *cvc = g_clock_vc;
    if (!cvc && (unsigned int)p_objc_msgSend(g_mvc, p_sel_registerName("respondsToSelector:"), p_sel_registerName("clockViewController"))) {
        cvc = p_objc_msgSend(g_mvc, p_sel_registerName("clockViewController"));
    }
    log2("[CAP] enter_clock cvc=", (unsigned int)cvc);
    seed_watch_faces(cvc);
    if (lpar && cvc) {
        void *top = p_objc_msgSend(lpar, p_sel_registerName("topViewController"));
        if (top != cvc) {
            p_objc_msgSend(lpar, p_sel_registerName("pushViewController:animated:"), cvc, 0);
        }
    } else if (lvc) {
        p_objc_msgSend(lvc, p_sel_registerName("setViewMode:animated:"), 3, 0);
    }
    face_bring_up_clock();
    void *top2 = lpar ? p_objc_msgSend(lpar, p_sel_registerName("topViewController")) : 0;
    log_s("[CAP] enter_clock top=", (top2 && p_object_getClassName) ? p_object_getClassName(top2) : "(nil)");
    setup_app_grid_and_render(0);
}

static void enter_app_grid_mode(void)
{
    if (!g_mvc || !p_objc_msgSend) return;
    g_in_clock_mode = 0;
    void *lvc = p_objc_msgSend(g_mvc, p_sel_registerName("launcherViewController"));
    void *lpar = lvc ? p_objc_msgSend(lvc, p_sel_registerName("parentViewController")) : 0;
    if (lpar && lvc) p_objc_msgSend(lpar, p_sel_registerName("popToViewController:animated:"), lvc, 0);
    if (lvc) p_objc_msgSend(lvc, p_sel_registerName("setViewMode:animated:"), 1, 0);
    log1("[CAP] enter_app_grid");
    setup_app_grid_and_render(0);
}

static void on_crown_press(void *ctx)
{
    (void)ctx;
    void *wsCls = p_objc_getClass("IOSSHLMainWorkspace");
    void *ws = wsCls ? p_objc_msgSend(wsCls, p_sel_registerName("sharedInstance")) : 0;
    unsigned int hasFg = (ws && obj_responds(ws, "hasForegroundApplication"))
        ? (unsigned int)p_objc_msgSend(ws, p_sel_registerName("hasForegroundApplication")) : 0;
    log2("[CAP] CROWN PRESS! hasFg=", hasFg);
    if (hasFg && ws) {
        log1("[CAP] CROWN exiting fg app");
        g_fg_seq++;
        write_fg_touch(g_fg_seq, 0, 0, 2);
        if (p_usleep) p_usleep(400000);
        write_fg_touch(0, 0, 0, 0);
        if ((unsigned int)p_objc_msgSend(ws, p_sel_registerName("respondsToSelector:"), p_sel_registerName("activateShellWithInterruption:resultBlock:"))) {
            p_objc_msgSend(ws, p_sel_registerName("activateShellWithInterruption:resultBlock:"), 1, 0);
        }
        if ((unsigned int)p_objc_msgSend(ws, p_sel_registerName("respondsToSelector:"), p_sel_registerName("terminateAllApps"))) {
            p_objc_msgSend(ws, p_sel_registerName("terminateAllApps"));
        }
        p_objc_msgSend(ws, p_sel_registerName("suspendAllPresentations"));
        g_in_clock_mode = 0;
        recreate_surface();
        g_post_exit_recreate = 4;
        enter_app_grid_mode();
    } else if (g_mvc) {
        if (g_in_clock_mode) {
            enter_app_grid_mode();
        } else {
            /* The crown press is the guest's own way into the clock: from
             * here on the clock is really on screen, not just pushed. */
            g_clock_guest_up = 1;
            enter_clock_mode();
        }
    }
}

static void on_crown_up(void *ctx)
{
    (void)ctx;
    void *wsCls = p_objc_getClass("IOSSHLMainWorkspace");
    void *ws = wsCls ? p_objc_msgSend(wsCls, p_sel_registerName("sharedInstance")) : 0;
    unsigned int hasFg = (ws && obj_responds(ws, "hasForegroundApplication"))
        ? (unsigned int)p_objc_msgSend(ws, p_sel_registerName("hasForegroundApplication")) : 0;
    if (hasFg) {
        g_fg_seq++;
        write_fg_touch(g_fg_seq, 0, -80, 3);
        log1("[CAP] CROWN SCROLL UP");
    } else if (g_mvc) {
        void *lvc = p_objc_msgSend(g_mvc, p_sel_registerName("launcherViewController"));
        if (lvc) {
            p_objc_msgSend(lvc, p_sel_registerName("setViewMode:animated:"), 1, 0);
            setup_app_grid_and_render(0);
        }
    }
}

static void on_crown_down(void *ctx)
{
    (void)ctx;
    void *wsCls = p_objc_getClass("IOSSHLMainWorkspace");
    void *ws = wsCls ? p_objc_msgSend(wsCls, p_sel_registerName("sharedInstance")) : 0;
    unsigned int hasFg = (ws && obj_responds(ws, "hasForegroundApplication"))
        ? (unsigned int)p_objc_msgSend(ws, p_sel_registerName("hasForegroundApplication")) : 0;
    if (hasFg) {
        g_fg_seq++;
        write_fg_touch(g_fg_seq, 0, 80, 4);
        log1("[CAP] CROWN SCROLL DOWN");
    } else if (g_mvc) {
        void *lvc = p_objc_msgSend(g_mvc, p_sel_registerName("launcherViewController"));
        if (lvc) {
            p_objc_msgSend(lvc, p_sel_registerName("setViewMode:animated:"), 3, 0);
            setup_app_grid_and_render(0);
        }
    }
}

static void on_side_btn(void *ctx)
{
    (void)ctx;
    void *wsCls = p_objc_getClass("IOSSHLMainWorkspace");
    void *ws = wsCls ? p_objc_msgSend(wsCls, p_sel_registerName("sharedInstance")) : 0;
    unsigned int hasFg = (ws && obj_responds(ws, "hasForegroundApplication"))
        ? (unsigned int)p_objc_msgSend(ws, p_sel_registerName("hasForegroundApplication")) : 0;
    if (hasFg) {
        g_fg_seq++;
        write_fg_touch(g_fg_seq, 0, 0, 5);
        log1("[CAP] SIDE/BACK BTN");
    } else if (g_mvc) {
        if (g_in_clock_mode) {
            enter_app_grid_mode();
        } else {
            enter_clock_mode();
        }
    }
}

/* Dump the Carousel class table once a second for the first two minutes: watchOS 3.0 may
 * name its view controllers differently from 2.1, and we need the real names to hook them. */
static void *discover_fn(void *arg)
{
    (void)arg;
    for (int i = 0; i < 120; i++) {
        if (p_sleep) p_sleep(1);
        if ((CAP_HOOKS & 0x40) && (i % 10) == 0 && g_os_major >= 3) dump_csl_classes();
        try_hid_hooks();
        if (CAP_HOOKS & 0x8000000) try_watchdog_hooks();
        /* try_vc_hooks() races the main thread's swizzle on the same Method and crashes the
         * app, so it stays disabled until we can serialise it. */
    }
    return 0;
}

static void *worker_fn(void *arg)
{
    (void)arg;
    if (p_sleep) p_sleep(5);
    unsigned int beat = 0;
    while (1) {
        if (g_os_major >= 3) {
            /* watchOS 3's libdispatch exports _dispatch_main_q as a function, not the queue object,
             * so dispatch_async_f() on it crashed Carousel with SIGBUS. Render from this thread. */
            if (!g_rendering) {
                g_rendering = 1;
                setup_app_grid_and_render(0);
            }
        } else if (!g_rendering && p_dispatch_async_f && p_main_q) {
            g_rendering = 1;
            p_dispatch_async_f(p_main_q, 0, setup_app_grid_and_render);
        } else if (!p_main_q) {
            /* No main queue: never touch UIKit off the main thread, just keep the worker alive. */
            static int warned = 0;
            if (!warned) { warned = 1; log1("[CAP] no main queue, idle"); }
        }
        if ((CAP_HOOKS & N31_FACE_RENDER_BIT) && !g_clock_auto && g_mvc &&
            p_dispatch_async_f && p_main_q) {
            g_clock_auto = 1;
            p_dispatch_async_f(p_main_q, 0, enter_clock_mode_cb);
            log1("[CAP] clock brought up without the crown");
        }
        if ((++beat % 20) == 0) log2("[CAP] worker beat ", beat);
        /* 4 Hz idle present. The MBX kick used to stall this thread for seconds;
         * the CPU clear does not. Touches call request_present() as well. */
        if (p_usleep) p_usleep(250000);
        else if (p_sleep) p_sleep(1);
    }
    return 0;
}

struct fg_touch_msg {
    uint32_t seq;
    int32_t x;
    int32_t y;
    uint32_t touch;
};
static uint32_t g_seen_seq = 0;
static volatile int g_has_pending_touch = 0;
static int g_pending_x = 0;
static int g_pending_y = 0;
static uint32_t g_pending_op = 1;

static void write_fg_touch(uint32_t seq, int x, int y, uint32_t touch)
{
    if (!p_open || !p_write || !p_close) return;
    int f = p_open("/tmp/n31_fgtouch.bin", O_WRONLY | O_CREAT | O_TRUNC, 0666);
    if (f >= 0) {
        struct fg_touch_msg m = { seq, x, y, touch };
        p_write(f, &m, sizeof(m));
        p_close(f);
    }
}

static void *find_scrollable_view(void *v, int depth)
{
    if (!v || depth > 14 || !p_objc_msgSend) return 0;
    if ((unsigned int)p_objc_msgSend(v, p_sel_registerName("isHidden"))) return 0;
    void *svCls = p_objc_getClass("UIScrollView");
    if (svCls && (unsigned int)p_objc_msgSend(v, p_sel_registerName("isKindOfClass:"), svCls)) {
        mypt sz = ((mypt (*)(void *, void *))p_objc_msgSend)(v, p_sel_registerName("contentSize"));
        cg_rect b = ((cg_rect (*)(void *, void *))p_objc_msgSend)(v, p_sel_registerName("bounds"));
        if (sz.y > b.h + 4.0f) return v;
    }
    void *subs = p_objc_msgSend(v, p_sel_registerName("subviews"));
    unsigned int sc = subs ? (unsigned int)p_objc_msgSend(subs, p_sel_registerName("count")) : 0;
    for (unsigned int i = 0; i < sc; i++) {
        void *found = find_scrollable_view(p_objc_msgSend(subs, p_sel_registerName("objectAtIndex:"), i), depth + 1);
        if (found) return found;
    }
    return 0;
}

static int pop_nav_recursive(void *vc, int depth)
{
    if (!vc || depth > 8 || !p_objc_msgSend) return 0;
    void *pvc = p_objc_msgSend(vc, p_sel_registerName("presentedViewController"));
    if (pvc) {
        if (pop_nav_recursive(pvc, depth + 1)) return 1;
        p_objc_msgSend(vc, p_sel_registerName("dismissViewControllerAnimated:completion:"), 0, 0);
        log1("[CAP] app dismissed modal!");
        return 1;
    }
    void *navCls = p_objc_getClass("UINavigationController");
    if (navCls && (unsigned int)p_objc_msgSend(vc, p_sel_registerName("isKindOfClass:"), navCls)) {
        void *vcs = p_objc_msgSend(vc, p_sel_registerName("viewControllers"));
        unsigned int cnt = vcs ? (unsigned int)p_objc_msgSend(vcs, p_sel_registerName("count")) : 0;
        if (cnt > 1) {
            p_objc_msgSend(vc, p_sel_registerName("popViewControllerAnimated:"), 0);
            log1("[CAP] app popped nav!");
            return 1;
        }
    }
    void *ch = p_objc_msgSend(vc, p_sel_registerName("childViewControllers"));
    unsigned int cc = ch ? (unsigned int)p_objc_msgSend(ch, p_sel_registerName("count")) : 0;
    for (unsigned int i = 0; i < cc; i++) {
        if (pop_nav_recursive(p_objc_msgSend(ch, p_sel_registerName("objectAtIndex:"), i), depth + 1)) return 1;
    }
    return 0;
}

/* VC hierarchy probe (CAP_HOOKS 0x10000000): one question per boot --
 * did the app commit a view-controller transition after a synthetic touch? */
static int g_vcdump_pending;
static void dump_vc_tree(const char *tag);
static void dump_layer_tree(void *layer, int depth, int *count);

static void handle_app_pending_touch(void *kw)
{
    if (!g_has_pending_touch || !kw || !p_objc_msgSend) return;
    g_has_pending_touch = 0;
    log_ticks("[CAP] tick app handle touch");
    uint32_t op = g_pending_op;
    if (op == 3 || op == 4) {
        void *sv = find_scrollable_view(kw, 0);
        if (sv) {
            mypt off = ((mypt (*)(void *, void *))p_objc_msgSend)(sv, p_sel_registerName("contentOffset"));
            mypt sz = ((mypt (*)(void *, void *))p_objc_msgSend)(sv, p_sel_registerName("contentSize"));
            cg_rect b = ((cg_rect (*)(void *, void *))p_objc_msgSend)(sv, p_sel_registerName("bounds"));
            float ny = off.y + (float)g_pending_y;
            float maxy = sz.y - b.h;
            if (maxy < 0.0f) maxy = 0.0f;
            if (ny < 0.0f) ny = 0.0f;
            if (ny > maxy) ny = maxy;
            mypt npt = { off.x, ny };
            ((void (*)(void *, void *, mypt, int))p_objc_msgSend)(sv, p_sel_registerName("setContentOffset:animated:"), npt, 0);
            log2("[CAP] app scrolled y=", (unsigned int)(int)ny);
        } else {
            log1("[CAP] app no scrollable view");
        }
        return;
    }
    if (op == 5) {
        void *rvc = p_objc_msgSend(kw, p_sel_registerName("rootViewController"));
        pop_nav_recursive(rvc, 0);
        return;
    }
    mypt pt = { (float)g_pending_x, (float)g_pending_y };
    log2("[CAP] app handle touch x=", (unsigned int)g_pending_x);
    log2("[CAP] app handle touch y=", (unsigned int)g_pending_y);

    void *hit = ((void *(*)(void *, void *, mypt, void *))p_objc_msgSend)(
        kw, p_sel_registerName("hitTest:withEvent:"), pt, 0);
    const char *hcls = (hit && p_object_getClassName) ? p_object_getClassName(hit) : "(nil)";
    log_s("[CAP] app hit cls=", hcls);

    void *uiCtrlCls = p_objc_getClass("UIControl");
    void *uiSwCls = p_objc_getClass("UISwitch");
    void *tvCellCls = p_objc_getClass("UITableViewCell");
    void *tvCls = p_objc_getClass("UITableView");
    void *cvCellCls = p_objc_getClass("UICollectionViewCell");
    void *cvCls = p_objc_getClass("UICollectionView");

    int handled = 0;
    void *v = hit;
    void *cell = 0;
    void *cvcell = 0;
    for (int depth = 0; v && depth < 16; depth++) {
        if (!cell && !cvcell && uiCtrlCls && (unsigned int)p_objc_msgSend(v, p_sel_registerName("isKindOfClass:"), uiCtrlCls)) {
            if (uiSwCls && (unsigned int)p_objc_msgSend(v, p_sel_registerName("isKindOfClass:"), uiSwCls)) {
                unsigned int isOn = (unsigned int)p_objc_msgSend(v, p_sel_registerName("isOn"));
                p_objc_msgSend(v, p_sel_registerName("setOn:animated:"), isOn ? 0 : 1, 0);
                p_objc_msgSend(v, p_sel_registerName("sendActionsForControlEvents:"), (1u << 12));
            } else {
                p_objc_msgSend(v, p_sel_registerName("sendActionsForControlEvents:"), (1u << 0) | (1u << 6));
            }
            log1("[CAP] app fired UIControl");
            handled = 1;
            break;
        }
        if (!cell && tvCellCls && (unsigned int)p_objc_msgSend(v, p_sel_registerName("isKindOfClass:"), tvCellCls)) {
            cell = v;
        }
        if (cell && tvCls && (unsigned int)p_objc_msgSend(v, p_sel_registerName("isKindOfClass:"), tvCls)) {
            void *ip = p_objc_msgSend(v, p_sel_registerName("indexPathForCell:"), cell);
            if (ip) {
                p_objc_msgSend(v, p_sel_registerName("selectRowAtIndexPath:animated:scrollPosition:"), ip, 0, 0);
                void *del = p_objc_msgSend(v, p_sel_registerName("delegate"));
                log_s("[CAP] app table delegate=", (del && p_object_getClassName) ? p_object_getClassName(del) : "(nil)");
                log2("[CAP] app sel row=", (unsigned int)p_objc_msgSend(ip, p_sel_registerName("row")));
                if (del && (unsigned int)p_objc_msgSend(del, p_sel_registerName("respondsToSelector:"), p_sel_registerName("tableView:didSelectRowAtIndexPath:"))) {
                    dump_vc_tree("before-select");
                    log_ticks("[CAP] tick before push");
                    p_objc_msgSend(del, p_sel_registerName("tableView:didSelectRowAtIndexPath:"), v, ip);
                    log_ticks("[CAP] tick after push");
                    g_recreate_after_push = 40;
                    log1("[CAP] app selected row!");
                    g_thumb_left = 8;
                    dump_vc_tree("after-select");
                    g_vcdump_pending = 1;
                }
            }
            handled = 1;
            break;
        }
        if (!cvcell && cvCellCls && (unsigned int)p_objc_msgSend(v, p_sel_registerName("isKindOfClass:"), cvCellCls)) {
            cvcell = v;
        }
        if (cvcell && cvCls && (unsigned int)p_objc_msgSend(v, p_sel_registerName("isKindOfClass:"), cvCls)) {
            void *ip = p_objc_msgSend(v, p_sel_registerName("indexPathForCell:"), cvcell);
            if (ip) {
                p_objc_msgSend(v, p_sel_registerName("selectItemAtIndexPath:animated:scrollPosition:"), ip, 0, 0);
                void *del = p_objc_msgSend(v, p_sel_registerName("delegate"));
                if (del && (unsigned int)p_objc_msgSend(del, p_sel_registerName("respondsToSelector:"), p_sel_registerName("collectionView:didSelectItemAtIndexPath:"))) {
                    p_objc_msgSend(del, p_sel_registerName("collectionView:didSelectItemAtIndexPath:"), v, ip);
                    log1("[CAP] app selected cv item!");
                }
            }
            handled = 1;
            break;
        }
        v = p_objc_msgSend(v, p_sel_registerName("superview"));
    }
    if (!handled && pt.y < 52.0f && pt.x < 100.0f) {
        void *rvc = p_objc_msgSend(kw, p_sel_registerName("rootViewController"));
        pop_nav_recursive(rvc, 0);
    }
}

/* The shim paints the app window by hand, so the app never commits a CA
 * transaction and the Carousel's compositor keeps showing the previous page.
 * Forcing a display + transaction commit makes the compositor pick the new
 * page up. */
static void force_ca_commit(void *win)
{
    if (!(CAP_HOOKS & 0x40000000)) return;
    if (!win || !p_objc_msgSend) return;
    void *layer = p_objc_msgSend(win, p_sel_registerName("layer"));
    if (layer) {
        p_objc_msgSend(layer, p_sel_registerName("setNeedsDisplay"));
        p_objc_msgSend(layer, p_sel_registerName("displayIfNeeded"));
    }
    void *txCls = p_objc_getClass("CATransaction");
    if (txCls) p_objc_msgSend(txCls, p_sel_registerName("flush"));
    log1("[CAP] forced CA commit");
}

static void render_app_fn(void *ctx_unused)
{
    (void)ctx_unused;
    static int app_logged = 0;
    void *appCls = p_objc_getClass("UIApplication");
    void *app = appCls ? p_objc_msgSend(appCls, p_sel_registerName("sharedApplication")) : 0;
    if (!app) { g_app_rendering = 0; return; }
    unsigned int state = (unsigned int)p_objc_msgSend(app, p_sel_registerName("applicationState"));
    void *wins = p_objc_msgSend(app, p_sel_registerName("windows"));
    unsigned int wc = wins ? (unsigned int)p_objc_msgSend(wins, p_sel_registerName("count")) : 0;
    void *kw = p_objc_msgSend(app, p_sel_registerName("keyWindow"));
    if (!kw && wc > 0) {
        kw = p_objc_msgSend(wins, p_sel_registerName("objectAtIndex:"), 0);
    }
    if (!app_logged) {
        app_logged = 1;
        log2("[CAP] fg app=", (unsigned int)app);
        log2("[CAP] fg wins count=", wc);
        log2("[CAP] fg kw=", (unsigned int)kw);
    }
    if (g_vcdump_pending) { g_vcdump_pending = 0; dump_vc_tree("next-frame"); }
    if (state == 0 && kw) {
        int had_touch = g_has_pending_touch;
        log_ticks("[CAP] tick app render start");
        handle_app_pending_touch(kw);
        if (had_touch) force_ca_commit(kw);
        log_ticks("[CAP] tick app after touch");
        sync_shared_surface();
        if (g_recreate_after_push > 0) {
            g_recreate_after_push--;
            if ((g_recreate_after_push % 4) == 0) take_newer_own_surface(kw);
            else render_window_to_surface(kw);
        } else {
            render_window_to_surface(kw);
        }
        log_ticks("[CAP] tick app frame");
    } else if (state != 0) {
        if (!g_using_shared_surf) clear_surface_black();
    }
    g_app_rendering = 0;
}

static void *hid_coord_event(void *hev)
{
    if (!hev) return 0;
    void *ch = p_IOHIDEventGetChildren ? p_IOHIDEventGetChildren(hev) : 0;
    long cnt = (ch && p_CFArrayGetCount) ? p_CFArrayGetCount(ch) : 0;
    if (cnt > 0 && p_CFArrayGetValueAtIndex) {
        void *c0 = p_CFArrayGetValueAtIndex(ch, 0);
        if (c0) return c0;
    }
    return hev;
}

static void hook_sendEvent(void *self, void *cmd, void *ev)
{
    static int ev_log = 0;
    if (ev_log < 20 && ev && p_objc_msgSend) {
        ev_log++;
        log2("[CAP] app sendEvent #", (unsigned int)ev_log);
        void *hev = ((unsigned int)p_objc_msgSend(ev, p_sel_registerName("respondsToSelector:"), p_sel_registerName("_hidEvent")))
            ? p_objc_msgSend(ev, p_sel_registerName("_hidEvent")) : 0;
        if (hev && p_IOHIDEventGetType && p_IOHIDEventGetType(hev) == 11) {
            void *cev = hid_coord_event(hev);
            long touch = p_IOHIDEventGetIntegerValue ? p_IOHIDEventGetIntegerValue(hev, 0xb0009) : 0;
            float fx = p_IOHIDEventGetFloatValue ? p_IOHIDEventGetFloatValue(cev, 0xb0000) : 0.0f;
            float fy = p_IOHIDEventGetFloatValue ? p_IOHIDEventGetFloatValue(cev, 0xb0001) : 0.0f;
            log2("[CAP]   app touch=", (unsigned int)touch);
            log2("[CAP]   app tx=", (unsigned int)(int)fx);
            log2("[CAP]   app ty=", (unsigned int)(int)fy);
        }
    }
    if (orig_sendEvent) orig_sendEvent(self, cmd, ev);
    if (!g_app_rendering && p_dispatch_async_f && p_main_q) {
        g_app_rendering = 1;
        p_dispatch_async_f(p_main_q, 0, render_app_fn);
    }
}

static void *app_worker_fn(void *arg)
{
    (void)arg;
    if (p_sleep) p_sleep(2);
    int tick = 0;
    int idle = 0;
    while (1) {
        int trigger = 0;
        if (p_open && p_read && p_close) {
            int f = p_open("/tmp/n31_fgtouch.bin", O_RDONLY, 0);
            if (f >= 0) {
                struct fg_touch_msg m = {0, 0, 0, 0};
                long nr = p_read(f, &m, sizeof(m));
                p_close(f);
                if (nr == (long)sizeof(m) && m.seq != 0 && m.seq != g_seen_seq) {
                    g_seen_seq = m.seq;
                    if (m.touch == 2) {
                        if (g_is_carousel == 0 && !g_using_shared_surf) clear_surface_black();
                    } else if (m.touch == 1 || m.touch == 3 || m.touch == 4 || m.touch == 5) {
                        g_pending_x = m.x;
                        g_pending_y = m.y;
                        g_pending_op = m.touch;
                        g_has_pending_touch = 1;
                        trigger = 1;
                        log_ticks("[CAP] tick app recv touch");
                    }
                }
            }
        }
        /* Poll the touch file fast so the touch -> frame latency stays low, but
         * only pay for the expensive full-window render when it is needed:
         * right after a touch, or on a slow idle refresh. */
        if (trigger || (idle % 12) == 0) {
            if (!g_app_rendering && p_dispatch_async_f && p_main_q) {
                g_app_rendering = 1;
                p_dispatch_async_f(p_main_q, 0, render_app_fn);
            }
        }
        idle++;
        if (p_usleep) p_usleep(20000);
        else if (p_sleep) p_sleep(1);
    }
    return 0;
}

static float g_down_x = 0.0f;
static float g_down_y = 0.0f;
static int g_has_down = 0;

static void hook_carousel_sendEvent(void *self, void *cmd, void *ev)
{
    if (orig_sendEvent) orig_sendEvent(self, cmd, ev);
    if (!ev || !p_objc_msgSend) return;
    void *hev = ((unsigned int)p_objc_msgSend(ev, p_sel_registerName("respondsToSelector:"), p_sel_registerName("_hidEvent")))
        ? p_objc_msgSend(ev, p_sel_registerName("_hidEvent")) : 0;
    static void *g_last_hev = 0;
    if (hev && hev == g_last_hev) return;
    if (hev) g_last_hev = hev;
    static int evl = 0;
    if (evl < 10) {
        evl++;
        log2("[CAP] carousel sendEvent hev=", (unsigned int)hev);
    }
    if (hev && p_IOHIDEventGetType && p_IOHIDEventGetType(hev) == 11) {
        void *cev = hid_coord_event(hev);
        long mask = p_IOHIDEventGetIntegerValue ? p_IOHIDEventGetIntegerValue(hev, 0xb0007) : 0;
        long touch = p_IOHIDEventGetIntegerValue ? p_IOHIDEventGetIntegerValue(hev, 0xb0009) : 0;
        float fx = p_IOHIDEventGetFloatValue ? p_IOHIDEventGetFloatValue(cev, 0xb0000) : 0.0f;
        float fy = p_IOHIDEventGetFloatValue ? p_IOHIDEventGetFloatValue(cev, 0xb0001) : 0.0f;
        int tx = (int)fx;
        int ty = (int)fy;
        static int hlog = 0;
        if (hlog < 20) {
            hlog++;
            log2("[CAP] carousel hid mask=", (unsigned int)mask);
            log2("[CAP]   touch=", (unsigned int)touch);
            log2("[CAP]   tx=", (unsigned int)tx);
            log2("[CAP]   ty=", (unsigned int)ty);
        }
        if (touch && (tx > 0 || ty > 0) && g_mvc) {
            float ftx = (float)tx;
            float fty = (float)ty;
            void *wsCls = p_objc_getClass("IOSSHLMainWorkspace");
            void *ws = wsCls ? p_objc_msgSend(wsCls, p_sel_registerName("sharedInstance")) : 0;
            unsigned int hasFg = (ws && obj_responds(ws, "hasForegroundApplication"))
        ? (unsigned int)p_objc_msgSend(ws, p_sel_registerName("hasForegroundApplication")) : 0;
            void *lvc = p_objc_msgSend(g_mvc, p_sel_registerName("launcherViewController"));
            unsigned int vm = lvc ? (unsigned int)p_objc_msgSend(lvc, p_sel_registerName("viewMode")) : 0;
            if (hasFg) {
                g_fg_seq++;
                log_ticks("[CAP] tick fwd touch");
                write_fg_touch(g_fg_seq, tx, ty, 1);
                log2("[CAP] fwd fg touch x=", (unsigned int)tx);
                log2("[CAP] fwd fg touch y=", (unsigned int)ty);
            } else if (!g_in_clock_mode && lvc && vm == 1) {
                void *lview = p_objc_msgSend(lvc, p_sel_registerName("view"));
                void *subs = lview ? p_objc_msgSend(lview, p_sel_registerName("subviews")) : 0;
                unsigned int scnt = subs ? (unsigned int)p_objc_msgSend(subs, p_sel_registerName("count")) : 0;
                void *s0 = scnt > 0 ? p_objc_msgSend(subs, p_sel_registerName("objectAtIndex:"), 0) : 0;
                void *s0subs = s0 ? p_objc_msgSend(s0, p_sel_registerName("subviews")) : 0;
                unsigned int s0cnt = s0subs ? (unsigned int)p_objc_msgSend(s0subs, p_sel_registerName("count")) : 0;
                void *c = s0cnt > 0 ? p_objc_msgSend(s0subs, p_sel_registerName("objectAtIndex:"), 0) : 0;
                void *csubs = c ? p_objc_msgSend(c, p_sel_registerName("subviews")) : 0;
                unsigned int ccnt = csubs ? (unsigned int)p_objc_msgSend(csubs, p_sel_registerName("count")) : 0;
                void *best_bid = 0;
                float best_d2 = 28.0f * 28.0f;
                for (unsigned int i = 0; i < ccnt; i++) {
                    void *ic = p_objc_msgSend(csubs, p_sel_registerName("objectAtIndex:"), i);
                    mypt cpt = ((mypt (*)(void *, void *))p_objc_msgSend)(ic, p_sel_registerName("center"));
                    float sx = 120.0f + cpt.x;
                    float sy = 216.0f + cpt.y;
                    float ex = ftx - sx;
                    float ey = fty - sy;
                    float d2 = ex * ex + ey * ey;
                    if (d2 < best_d2) {
                        void *node = p_objc_msgSend(ic, p_sel_registerName("node"));
                        void *bid = node ? p_objc_msgSend(node, p_sel_registerName("bundleIdentifier")) : 0;
                        if (bid) {
                            best_d2 = d2;
                            best_bid = bid;
                        }
                    }
                }
                    if (best_bid) {
                        const char *cbid = (const char *)p_objc_msgSend(best_bid, p_sel_registerName("UTF8String"));
                        log_s("[CAP] carousel hit bid=", cbid);
                        recreate_surface();
                        hook_tappedIcon(lvc, 0, best_bid);
                        request_present();
                    } else {
                    request_present();
                    float cx = ftx - 120.0f;
                    float cy = fty - 216.0f;
                    if (cx * cx + cy * cy < 26.0f * 26.0f) {
                        enter_clock_mode();
                    }
                }
            }
        }
    }
}

static void *g_autotest_player = 0;
static void autotest_play_audio(void)
{
    static int done = 0;
    if (done) return;
    done = 1;
    if (!p_open) return;
    int afd = p_open("/private/var/mobile/n31_autotest_audio", O_RDONLY, 0);
    if (afd < 0) return;
    p_close(afd);
    dlopen("/System/Library/Frameworks/AVFoundation.framework/AVFoundation", 2);
    void *nsurlCls = p_objc_getClass("NSURL");
    void *avpCls = p_objc_getClass("AVAudioPlayer");
    if (!nsurlCls || !avpCls) { log1("[CAP] autotest: no NSURL/AVAudioPlayer"); return; }
    void *url = p_objc_msgSend(nsurlCls, p_sel_registerName("fileURLWithPath:"),
        nsstr("/private/var/mobile/Media/iTunes_Control/Music/F00/TRK001.m4a"));
    void *err = 0;
    void *alloc = p_objc_msgSend(avpCls, p_sel_registerName("alloc"));
    void *player = p_objc_msgSend(alloc, p_sel_registerName("initWithContentsOfURL:error:"), url, &err);
    log2("[CAP] autotest player=", (unsigned int)player);
    log2("[CAP] autotest err=", (unsigned int)err);
    if (player) {
        g_autotest_player = player;
        p_objc_msgSend(player, p_sel_registerName("prepareToPlay"));
        unsigned int ok = (unsigned int)p_objc_msgSend(player, p_sel_registerName("play"));
        log2("[CAP] autotest play ok=", ok);
    }
}

/* -[CAWindowServerDisplay setBlanked:] is what asks the framebuffer to power
 * off. That power-off tears down the scanout buffer and launchd starts a new
 * Carousel, which is the respring in the middle of a tap. Stay lit. */
static void (*orig_setBlanked)(void *, void *, int);
static void hook_setBlanked(void *self, void *cmd, int blanked)
{
    (void)self;
    (void)cmd;
    if (blanked) {
        static int n;
        if (n++ < 6) log1("[CAP] setBlanked ignored");
        return;
    }
    if (orig_setBlanked) orig_setBlanked(self, cmd, 0);
}

static void hook_viewDidAppear(void *self, void *cmd, int anim)
{
    g_mvc = self;
    log2("[CAP] mvc viewDidAppear self=", (unsigned)self);
    if (orig_viewDidAppear) orig_viewDidAppear(self, cmd, anim);
    {
        void *appCls = p_objc_getClass("UIApplication");
        void *app = appCls ? p_objc_msgSend(appCls, p_sel_registerName("sharedApplication")) : 0;
        if (app && obj_responds(app, "setIdleTimerDisabled:")) {
            p_objc_msgSend(app, p_sel_registerName("setIdleTimerDisabled:"), 1);
            log1("[CAP] idle timer disabled");
        }
    }
    autotest_play_audio();
    if (!g_worker_started && p_pthread_create) {
        g_worker_started = 1;
        unsigned long tid[4] = {0, 0, 0, 0};
        p_pthread_create(tid, 0, worker_fn, 0);
        log1("[CAP] started render worker thread");
    }
}

#define N31_VC_HOOKS 64
static void *g_vc_cls[N31_VC_HOOKS];
static void *g_vc_orig[N31_VC_HOOKS];
static int g_vc_n = 0;

static void hook_viewDidLoad(void *self, void *cmd)
{
    void *cls = p_object_getClass ? p_object_getClass(self) : 0;
    void (*orig)(void *, void *) = 0;
    for (int i = 0; i < g_vc_n; i++) {
        if (g_vc_cls[i] == cls) {
            orig = (void (*)(void *, void *))g_vc_orig[i];
            break;
        }
    }
    if (!g_mvc) {
        g_mvc = self;
        log_s("[CAP] mvc viewDidLoad ", obj_name(self));
    } else if (CAP_HOOKS & 0x40) {
        log_s("[CAP] vc viewDidLoad ", obj_name(self));
    }
    if (orig) orig(self, cmd);
    else if (orig_viewDidLoad) orig_viewDidLoad(self, cmd);
}

/* watchOS 3.0's Carousel root view controller is probably a SUBCLASS of CSLUIMainViewController,
 * so a hook on the parent class never fires. Hook -viewDidLoad on every Carousel-ish class that
 * implements it itself, and remember whichever instance shows up first. */
static int g_vc_hooked = 0;
static void try_vc_hooks(void)
{
    if (g_vc_hooked || !p_objc_getClassList || !p_class_getName || !p_class_copyMethodList) return;
    void *buf[8192];
    int n = p_objc_getClassList(buf, 8192);
    if (n > 8192) n = 8192;
    if (n < 0) n = 0;
    for (int i = 0; i < n; i++) {
        const char *cn = p_class_getName(buf[i]);
        if (!cn) continue;
        if (!(cn[0] == 'C' && cn[1] == 'S' && cn[2] == 'L')) continue;
        unsigned int mn = 0;
        void *ms = p_class_copyMethodList(buf[i], &mn);
        if (!ms) continue;
        for (unsigned int k = 0; k < mn; k++) {
            void *m = ((void **)ms)[k];
            void *sel = m ? p_method_getName(m) : 0;
            const char *nm = (sel && p_sel_getName) ? p_sel_getName(sel) : 0;
            if (!nm || !streq(nm, "viewDidLoad")) continue;
            void *orig = p_method_getImplementation(m);
            if (orig == (void *)hook_viewDidLoad) break;
            if (g_vc_n < N31_VC_HOOKS) {
                p_method_setImplementation(m, (void *)hook_viewDidLoad);
                g_vc_cls[g_vc_n] = buf[i];
                g_vc_orig[g_vc_n] = orig;
                g_vc_n++;
                g_vc_hooked = 1;
                log_s("[CAP] vc hooked ", cn);
            }
            break;
        }
    }
}

/* --- watchOS 3.0: force the on-wrist state so the Carousel will finally show its clock UI.
 *
 * watchOS 3 gates the clock behind wrist detection (CSLUIOnWristManager), which needs an
 * accelerometer HID event our emulator never produces.  The manager exposes
 * -forceOnWristDetect / -forceOnWristUpdate, so we call them on the main thread.
 * libdispatch's main queue is not usable here, so we use performSelectorOnMainThread:. */
static void *g_helper_inst = 0;

/* Capture the CSLUIOnWristManager instance as it is created: its -init / -initOnWrist are the
 * only reliable handle we have (there is no +sharedInstance in the class-method table). */
static void hook_owm_init(void *self, void *cmd)
{
    if (orig_owm_init) orig_owm_init(self, cmd);
    if (g_owm) return;
    g_owm = self;
    log1("[CAP] captured CSLUIOnWristManager");
    /* We are on the main thread here, so we can drive the wrist state directly. */
    log2("[CAP] owm fakeAlwaysOnWrist ", (unsigned)(call0(self, "_fakeAlwaysOnWrist") != 0));
    log2("[CAP] owm wristDisabledPref ", (unsigned)(call0(self, "_wristDetectionDisabledPreference") != 0));
    if (obj_responds(self, "forceOnWristDetect")) {
        p_objc_msgSend(self, p_sel_registerName("forceOnWristDetect"));
        log1("[CAP] called forceOnWristDetect");
    }
    if (obj_responds(self, "forceOnWristUpdate")) {
        p_objc_msgSend(self, p_sel_registerName("forceOnWristUpdate"));
        log1("[CAP] called forceOnWristUpdate");
    }
    log2("[CAP] owm onWristState ", (unsigned)(call0(self, "onWristState") != 0));
}

static void hook_owm_initOnWrist(void *self, void *cmd)
{
    if (orig_owm_initOnWrist) orig_owm_initOnWrist(self, cmd);
    if (g_owm) return;
    g_owm = self;
    log1("[CAP] captured CSLUIOnWristManager (initOnWrist)");
    if (obj_responds(self, "forceOnWristDetect")) {
        p_objc_msgSend(self, p_sel_registerName("forceOnWristDetect"));
        log1("[CAP] called forceOnWristDetect");
    }
    if (obj_responds(self, "forceOnWristUpdate")) {
        p_objc_msgSend(self, p_sel_registerName("forceOnWristUpdate"));
        log1("[CAP] called forceOnWristUpdate");
    }
}

/* watchOS 3 keeps the wrist state behind CSLWristDetectionSensor / CSLOnWristDeviceState.
 * Intercept the setters so we can see (and later force) the on-wrist value. */
static void hook_setWristState(void *self, void *cmd, int state)
{
    log2("[CAP] wrist sensor _setOnWristState ", (unsigned)state);
    if (orig_setWristState) orig_setWristState(self, cmd, state);
}

static void hook_setSensorState(void *self, void *cmd, int state)
{
    log2("[CAP] wrist deviceState setSensorOnWristState ", (unsigned)state);
    if (orig_setSensorState) orig_setSensorState(self, cmd, state);
}

static void *find_class_method(void *cls, const char *name)
{
    if (!cls || !p_object_getClass || !p_class_copyMethodList || !p_method_getName || !p_sel_getName) return 0;
    void *meta = p_object_getClass(cls);
    unsigned int mn = 0;
    void *ms = p_class_copyMethodList(meta, &mn);
    if (!ms) return 0;
    for (unsigned int i = 0; i < mn; i++) {
        void *m = ((void **)ms)[i];
        void *sel = m ? p_method_getName(m) : 0;
        const char *nm = (sel && p_sel_getName) ? p_sel_getName(sel) : 0;
        if (nm && streq(nm, name)) return m;
    }
    return 0;
}

static void *call0(void *obj, const char *selname)
{
    if (!obj || !obj_responds(obj, selname)) return 0;
    return p_objc_msgSend(obj, p_sel_registerName(selname));
}

static void n31_main_work(void *self, void *cmd)
{
    (void)self;
    (void)cmd;
    log1("[CAP] main work start");
    void *inst = g_owm;
    log2("[CAP] owm instance ", (unsigned)(inst != 0));
    if (!inst) {
        /* Not created yet: try the class-method table once, but only a real +sharedInstance. */
        void *owmCls = p_objc_getClass("CSLUIOnWristManager");
        void *cm = owmCls ? find_class_method(owmCls, "sharedInstance") : 0;
        if (cm) {
            void *imp = p_method_getImplementation(cm);
            inst = ((void *(*)(void *, void *))imp)(owmCls, p_sel_registerName("sharedInstance"));
            log2("[CAP] owm sharedInstance ", (unsigned)(inst != 0));
        }
    }
    if (!inst) return;
    log2("[CAP] owm onWristState ", (unsigned)(call0(inst, "onWristState") != 0));
    log2("[CAP] owm fakeAlwaysOnWrist ", (unsigned)(call0(inst, "_fakeAlwaysOnWrist") != 0));
    log2("[CAP] owm wristDisabledPref ", (unsigned)(call0(inst, "_wristDetectionDisabledPreference") != 0));
    if (obj_responds(inst, "forceOnWristDetect")) {
        p_objc_msgSend(inst, p_sel_registerName("forceOnWristDetect"));
        log1("[CAP] called forceOnWristDetect");
    }
    if (obj_responds(inst, "forceOnWristUpdate")) {
        p_objc_msgSend(inst, p_sel_registerName("forceOnWristUpdate"));
        log1("[CAP] called forceOnWristUpdate");
    }
    log2("[CAP] owm state after ", (unsigned)(call0(inst, "onWristState") != 0));
}

static void n31_helper_setup(void)
{
    if (g_helper_inst) return;
    if (!p_objc_allocateClassPair || !p_class_addMethod || !p_objc_registerClassPair || !p_class_createInstance) {
        log1("[CAP] runtime helpers unavailable");
        return;
    }
    void *cls = p_objc_allocateClassPair(0, "N31Helper", 0);
    if (!cls) { log1("[CAP] allocateClassPair failed"); return; }
    p_class_addMethod(cls, p_sel_registerName("n31Work"), (void *)n31_main_work, "v@:");
    p_objc_registerClassPair(cls);
    g_helper_inst = p_class_createInstance(cls, 0);
    log2("[CAP] helper inst ", (unsigned)(g_helper_inst != 0));
}

static void n31_schedule_work(void)
{
    if (!g_helper_inst) return;
    p_objc_msgSend(g_helper_inst, p_sel_registerName("performSelectorOnMainThread:withObject:waitUntilDone:"),
                   p_sel_registerName("n31Work"), 0, 0);
}

/* watchOS 3.0 has no IOSSHLHIDHandler: find whichever class owns -HandleHIDEvent: instead. */
static int g_hid_hooked = 0;
static void try_hid_hooks(void)
{
    if (g_hid_hooked || !p_objc_getClassList || !p_class_getName) return;
    if (!(CAP_HOOKS & 0x01)) return;
    void *buf[8192];
    int n = p_objc_getClassList(buf, 8192);
    if (n > 8192) n = 8192;
    if (n < 0) n = 0;
    for (int i = 0; i < n; i++) {
        const char *cn = p_class_getName(buf[i]);
        if (!cn) continue;
        int ish = 0;
        for (const char *q = cn; *q; q++)
            if (q[0] == 'H' && q[1] == 'I' && q[2] == 'D') { ish = 1; break; }
        if (!ish) continue;
        unsigned int mn = 0;
        void *ms = p_class_copyMethodList(buf[i], &mn);
        if (!ms) continue;
        for (unsigned int k = 0; k < mn; k++) {
            void *m = ((void **)ms)[k];
            void *sel = m ? p_method_getName(m) : 0;
            const char *nm = (sel && p_sel_getName) ? p_sel_getName(sel) : 0;
            if (!nm || !streq(nm, "handleHIDEvent:")) continue;
            void *orig = p_method_getImplementation(m);
            p_method_setImplementation(m, (void *)hook_handleHID);
            orig_handleHID = (unsigned int (*)(void *, void *, void *))orig;
            g_hid_hooked = 1;
            log_s("[CAP] hid hooked ", cn);
            log_s("[CAP] hid meth ", nm);
            return;
        }
    }
}

/* --- FrontBoard launch watchdog (CAP_HOOKS 0x8000000) ---
 * watchOS 2.2's Carousel hosts FrontBoard's app-launch machinery. When an app
 * is too slow to scene-create, FBApplicationProcess kills it:
 *   "com.apple.NanoSettings failed to scene-create after 15.04s
 *    (launch took 4.96s of total time limit 20.00s)"
 * The budget comes from
 *   -[FBApplicationProcessWatchdogPolicy watchdogIntervalForProcess:eventContext:]
 * (the same class carries watchdogScale / watchdogExtension / BKNoWatchdogs).
 * Our emulated 684MHz CPU is far slower than real hardware, so a budget that
 * is generous on a watch is fatal here. Scale the interval; do not touch the
 * timeout bookkeeping itself. */
/* The second argument is not a pointer: it is FrontBoard's watchdog event context, a struct
 * {int event; FBSSceneSettings *settings; FBSSceneTransitionContext *transitionContext} passed
 * BY VALUE (AAPCS: event in r3, the two pointers on the stack).  Declaring it as one pointer
 * forwarded only r3, so the original read the settings and context out of this hook's own stack
 * frame: garbage.  Event 1 (launch) never reads them; event 3 (resume a backgrounded app after
 * the screen wakes) sends -isBackgrounded to that garbage and Carousel crashed (F-025). */
typedef struct { int event; void *settings; void *transitionContext; } n31_wd_ctx;
static double (*orig_wd_interval)(void *, void *, void *, n31_wd_ctx);
/* watchOS 2.1 does not have FBProcessManager, so the class that produces the
 * launch budget has to be found among the candidates. Every candidate keeps
 * its own original implementation: one shared IMP would call the wrong method
 * with the wrong self. */
static int n31_starts_with(const char *s, const char *pre)
{
    if (!s || !pre) return 0;
    int i = 0;
    while (pre[i] && s[i] && pre[i] == s[i]) i++;
    return pre[i] == 0;
}

#define N31_WD_MAX 8
static const char *g_wd_name[N31_WD_MAX];
static void *g_wd_imp[N31_WD_MAX];
static int g_wd_n = 0;
static double g_wd_last_value = 20.0;

static double hook_wd_interval(void *self, void *sel, void *proc, n31_wd_ctx ctx)
{
    double v = g_wd_last_value;
    const char *sn = (self && p_object_getClassName) ? p_object_getClassName(self) : 0;
    if (sn) {
        for (int i = 0; i < g_wd_n; i++) {
            if (g_wd_name[i] && streq(g_wd_name[i], sn)) {
                v = ((double (*)(void *, void *, void *, n31_wd_ctx))g_wd_imp[i])(self, sel, proc, ctx);
                break;
            }
        }
    }
    if (!(v > 0.0 && v < 100000.0)) v = g_wd_last_value > 0.0 ? g_wd_last_value : 20.0;
    g_wd_last_value = v;
    log2("[CAP] wd interval ms=", (unsigned)(v * 1000.0));
    return v * 30.0;
}

static int g_wd_hooked = 0;
static int g_wd_dumped = 0;
static int g_wd_thread_started = 0;

static int g_wd_dispatched = 0;
static char g_wd_target_name[80];

/* Carousel transaction watchdog.  Besides the launch budget above, Carousel times every
 * UI transaction (the launcher zoom into a launching app included) against its own
 * -watchdogTimeout; when that runs out, Carousel raises "Transaction watchdog fired" and
 * exits, which takes the launching app with it ("Terminating since there is no system
 * app").  Under memory pressure on the emulated 684MHz CPU, Settings and Music launches
 * outlive that timeout although the launch watchdog (scaled above) still allows them.
 * Scale -watchdogTimeout, as the launch interval is scaled: a transaction that is really
 * stuck still fires, only later. */
#define N31_TXWD_MAX 8
#define N31_TXWD_SCALE 8.0
static void *g_txwd_cls[N31_TXWD_MAX];
static void *g_txwd_imp[N31_TXWD_MAX];
static int g_txwd_n;
static unsigned g_txwd_logged;
static double hook_tx_watchdog_timeout(void *self, void *sel)
{
    void *c = (self && p_object_getClass) ? p_object_getClass(self) : 0;
    for (; c; c = p_class_getSuperclass ? p_class_getSuperclass(c) : 0) {
        for (int i = 0; i < g_txwd_n; i++) {
            if (g_txwd_cls[i] != c) continue;
            double v = ((double (*)(void *, void *))g_txwd_imp[i])(self, sel);
            double r = (v > 0.0 && v < 3600.0) ? v * N31_TXWD_SCALE : v;
            if (g_txwd_logged++ < 16) log2("[CAP] transaction watchdog timeout ms=", (unsigned)(r * 1000.0));
            return r;
        }
        if (!p_class_getSuperclass) break;
    }
    return 0.0;
}
static int g_txwd_installed;
static void txwd_install(void)
{
    if (g_txwd_installed++) return;
    if (!p_objc_getClassList || !p_class_copyMethodList || !p_method_getName || !p_sel_getName ||
        !p_class_getName || !p_method_setImplementation || !p_method_getImplementation || !p_malloc) return;
    int n = p_objc_getClassList(0, 0);
    if (n <= 0 || n > 65536) return;
    void **buf = (void **)p_malloc((unsigned long)n * sizeof(void *));
    if (!buf) return;
    n = p_objc_getClassList(buf, n);
    for (int i = 0; i < n && g_txwd_n < N31_TXWD_MAX; i++) {
        unsigned int mn = 0;
        void *ms = p_class_copyMethodList(buf[i], &mn);
        if (!ms) continue;
        for (unsigned int k = 0; k < mn; k++) {
            void *m = ((void **)ms)[k];
            void *sel = m ? p_method_getName(m) : 0;
            const char *nm = sel ? p_sel_getName(sel) : 0;
            if (!nm || !streq(nm, "watchdogTimeout")) continue;
            void *imp = p_method_getImplementation(m);
            if (!imp) break;
            g_txwd_cls[g_txwd_n] = buf[i];
            g_txwd_imp[g_txwd_n] = imp;
            g_txwd_n++;
            p_method_setImplementation(m, (void *)hook_tx_watchdog_timeout);
            log_s("[CAP] transaction watchdog timeout scaled on ", p_class_getName(buf[i]));
            break;
        }
    }
    log2("[CAP] transaction watchdog hooks=", (unsigned)g_txwd_n);
}

/* The install has to happen on the main thread: swizzling a Method from the
 * discovery thread races the main thread executing that very method, which is
 * exactly how try_vc_hooks() used to crash the app. */
static void wd_install_on_main(void *ctx)
{
    void *cls = ctx;
    if (!cls) return;
    txwd_install();
    if (!p_class_copyMethodList || !p_method_getName || !p_sel_getName) return;
    if (g_wd_n >= N31_WD_MAX) return;
    unsigned int mn = 0;
    void *ms = p_class_copyMethodList(cls, &mn);
    if (!ms) return;
    for (unsigned int k = 0; k < mn; k++) {
        void *m = ((void **)ms)[k];
        void *sel = m ? p_method_getName(m) : 0;
        const char *nm = (sel && p_sel_getName) ? p_sel_getName(sel) : 0;
        if (!nm || !n31_starts_with(nm, "watchdogIntervalForProcess")) continue;
        void *imp = p_method_getImplementation(m);
        if (!imp) continue;
        const char *cn = p_class_getName ? p_class_getName(cls) : "(unknown)";
        g_wd_name[g_wd_n] = cn;
        g_wd_imp[g_wd_n] = imp;
        g_wd_n++;
        p_method_setImplementation(m, (void *)hook_wd_interval);
        g_wd_hooked = 1;
        log_s("[CAP] watchdog interval hooked on ", cn);
        log1("[CAP] watchdog hook installed on main thread");
        return;
    }
}

static void try_watchdog_hooks(void)
{
    if (g_wd_hooked || g_wd_dispatched) return;
    if (!p_objc_getClass || !p_class_copyMethodList || !p_class_getName ||
        !p_method_getName || !p_sel_getName) return;
    /* FBProcessManager is the class that produces the 20.00s total launch
     * budget (observed: wd interval ms=0x4e20). It is loaded late in the boot,
     * so poll for it BY NAME instead of taking whichever class happens to come
     * first in the class list -- that race made one run hook
     * FBApplicationProcessWatchdogPolicy instead, which is never called, so
     * the launch watchdog was never relaxed. */
    void *cls = p_objc_getClass("FBProcessManager");
    const char *cn = "FBProcessManager";
    if (!cls) {
        /* watchOS 2.1 has no FBProcessManager: hook every class that implements
         * the selector, each with its own original implementation. The class
         * that is actually called is the one that produces the budget. */
        if (!p_objc_getClassList) return;
        if (!p_dispatch_async_f || !p_main_q) return;
        void *buf[8192];
        int n = p_objc_getClassList(buf, 8192);
        if (n > 8192) n = 8192;
        int scheduled = 0;
        for (int i = 0; i < n && scheduled < N31_WD_MAX; i++) {
            const char *c2 = p_class_getName(buf[i]);
            if (!c2) continue;
            unsigned int mn = 0;
            void *ms = p_class_copyMethodList(buf[i], &mn);
            if (!ms) continue;
            int has = 0;
            for (unsigned int k = 0; k < mn; k++) {
                void *m = ((void **)ms)[k];
                void *sel = m ? p_method_getName(m) : 0;
                const char *nm = (sel && p_sel_getName) ? p_sel_getName(sel) : 0;
                if (nm && n31_starts_with(nm, "watchdogIntervalForProcess")) { has = 1; break; }
            }
            if (!has) continue;
            g_wd_dispatched = 1;
            p_dispatch_async_f(p_main_q, buf[i], wd_install_on_main);
            scheduled++;
        }
        if (!scheduled) return;
        log2("[CAP] watchdog hook scheduled for candidates=", (unsigned)scheduled);
        return;
    }
    if (!p_dispatch_async_f || !p_main_q) return;
    g_wd_dispatched = 1;
    { int i = 0; for (const char *q = cn; *q && i < 79; q++, i++) g_wd_target_name[i] = *q;
      g_wd_target_name[i] = 0; }
    p_dispatch_async_f(p_main_q, cls, wd_install_on_main);
    log_s("[CAP] watchdog hook scheduled for ", g_wd_target_name);
}


/* 1 when the probe file selects the NanoGLES route (watchOS 2.2.2).  There Carousel handles
 * the Home key (crown press) itself and the volume keys arrive as crown scroll events
 * (kernel patch 0024), so the 2.1-era crown emulation below must not act a second time. */
/* any word of /var/mobile/n31_probe (the whole file, unlike the 32-byte n31_nglr_mode read) */
static int n31_probe_has(const char *w)
{
    const char *paths[2] = { "/var/mobile/n31_probe", "/private/var/mobile/n31_probe" };
    for (int i = 0; i < 2; i++) {
        int fd = p_open(paths[i], O_RDONLY, 0);
        if (fd < 0) continue;
        char buf[512];
        long n = p_read(fd, buf, (size_t)(sizeof(buf) - 1));
        p_close(fd);
        if (n <= 0) continue;
        buf[n] = 0;
        return has_sub(buf, w) ? 1 : 0;
    }
    return 0;
}
static int n31_nglr_mode(void)
{
    static int cached = -1;
    if (cached >= 0) return cached;
    cached = 0;
    const char *paths[2] = { "/var/mobile/n31_probe", "/private/var/mobile/n31_probe" };
    for (int i = 0; i < 2; i++) {
        int fd = p_open(paths[i], O_RDONLY, 0);
        if (fd < 0) continue;
        char buf[32];
        long n = p_read(fd, buf, (size_t)(sizeof(buf) - 1));
        p_close(fd);
        if (n <= 0) continue;
        buf[n] = 0;
        cached = has_sub(buf, "nglr") ? 1 : 0;
        break;
    }
    return cached;
}

static unsigned int hook_handleHID(void *self, void *cmd, void *ev)
{
    static int hid_log = 0;
    if (ev && p_IOHIDEventGetType) {
        uint32_t t = p_IOHIDEventGetType(ev);
        if (hid_log < 30) {
            hid_log++;
            log2("[CAP] HID type=", t);
        }
        if (t == 3 && p_IOHIDEventGetIntegerValue) {
            long down = p_IOHIDEventGetIntegerValue(ev, 0x30002);
            long usage = p_IOHIDEventGetIntegerValue(ev, 0x30001);
            if (down != 0) {
                log2("[CAP] HID KEY DOWN usage=", (unsigned int)usage);
                if (p_dispatch_async_f && p_main_q && !n31_nglr_mode()) {
                    if (usage == 0x40) {
                        p_dispatch_async_f(p_main_q, 0, on_crown_press);
                    } else if (usage == 0xe9) {
                        p_dispatch_async_f(p_main_q, 0, on_crown_up);
                    } else if (usage == 0xea) {
                        p_dispatch_async_f(p_main_q, 0, on_crown_down);
                    } else if (usage == 0xcd) {
                        p_dispatch_async_f(p_main_q, 0, on_side_btn);
                    }
                }
            }
        }
    }
    unsigned int r = orig_handleHID ? orig_handleHID(self, cmd, ev) : 0;
    request_present();
    return r;
}

/* Print every method of a class so we can hook the real watchOS 3.0 entry points. */
static void dump_methods(void *cls, const char *tag)
{
    if (!cls || !p_class_copyMethodList || !p_method_getName) return;
    unsigned int n = 0;
    void *ms = p_class_copyMethodList(cls, &n);
    if (!ms) return;
    log_s("[CAP] -- methods ", tag);
    for (unsigned int i = 0; i < n && i < 160; i++) {
        void *m = ((void **)ms)[i];
        void *sel = m ? p_method_getName(m) : 0;
        const char *nm = (sel && p_sel_getName) ? p_sel_getName(sel) : 0;
        log_s("[CAP] meth ", nm ? nm : "?");
    }
}

static const char *cls_name(void *cls)
{
    if (!cls) return 0;
    return p_class_getName ? p_class_getName(cls) : 0;
}

static const char *obj_name(void *o)
{
    if (!o) return 0;
    return p_object_getClassName ? p_object_getClassName(o) : 0;
}

static void dump_vc_tree(const char *tag)
{
    if (!(CAP_HOOKS & 0x10000000)) return;
    if (!p_objc_msgSend) return;
    void *appCls = p_objc_getClass("UIApplication");
    void *app = appCls ? p_objc_msgSend(appCls, p_sel_registerName("sharedApplication")) : 0;
    void *wins = app ? p_objc_msgSend(app, p_sel_registerName("windows")) : 0;
    unsigned int wc = wins ? (unsigned int)p_objc_msgSend(wins, p_sel_registerName("count")) : 0;
    log_s("[CAP] vcdump tag=", tag);
    log2("[CAP] vcdump windows=", wc);
    for (unsigned int i = 0; i < wc; i++) {
        void *w = p_objc_msgSend(wins, p_sel_registerName("objectAtIndex:"), i);
        void *rvc = w ? p_objc_msgSend(w, p_sel_registerName("rootViewController")) : 0;
        void *lyr = w ? p_objc_msgSend(w, p_sel_registerName("layer")) : 0;
        void *subs = lyr ? p_objc_msgSend(lyr, p_sel_registerName("sublayers")) : 0;
        log2("[CAP] vcdump layersub=", subs ? (unsigned int)p_objc_msgSend(subs, p_sel_registerName("count")) : 0);
        log_s("[CAP] vcdump winroot=", obj_name(rvc));
        { int lc = 0; dump_layer_tree(lyr, 0, &lc); }
        if (!rvc) continue;
        void *navCls = p_objc_getClass("UINavigationController");
        if (navCls && (unsigned int)p_objc_msgSend(rvc, p_sel_registerName("isKindOfClass:"), navCls)) {
            void *vcs = p_objc_msgSend(rvc, p_sel_registerName("viewControllers"));
            unsigned int cnt = vcs ? (unsigned int)p_objc_msgSend(vcs, p_sel_registerName("count")) : 0;
            log2("[CAP] vcdump navcount=", cnt);
            for (unsigned int k = 0; k < cnt; k++) {
                void *vc = p_objc_msgSend(vcs, p_sel_registerName("objectAtIndex:"), k);
                log2("[CAP] vcdump navidx=", k);
                log_s("[CAP] vcdump navvc=", obj_name(vc));
                {
                    void *vw = p_objc_msgSend(vc, p_sel_registerName("view"));
                    void *vl = vw ? p_objc_msgSend(vw, p_sel_registerName("layer")) : 0;
                    void *sup = vl ? p_objc_msgSend(vl, p_sel_registerName("superlayer")) : 0;
                    cg_rect vf, sf;
                    vf.x = vf.y = vf.w = vf.h = 0.0f;
                    sf.x = sf.y = sf.w = sf.h = 0.0f;
                    if (vl) vf = ((cg_rect (*)(void *, void *))p_objc_msgSend)(vl, p_sel_registerName("frame"));
                    if (sup) sf = ((cg_rect (*)(void *, void *))p_objc_msgSend)(sup, p_sel_registerName("frame"));
                    log_s("[CAP] vcdump navview=", obj_name(vw));
                    log2("[CAP] vcdump navview x=", (unsigned)(int)vf.x);
                    log2("[CAP] vcdump navview w=", (unsigned)(int)vf.w);
                    log2("[CAP] vcdump navsuper x=", (unsigned)(int)sf.x);
                    log2("[CAP] vcdump navsuper w=", (unsigned)(int)sf.w);
                }
            }
            void *top = p_objc_msgSend(rvc, p_sel_registerName("topViewController"));
            log_s("[CAP] vcdump navtop=", obj_name(top));
        }
        void *pres = p_objc_msgSend(rvc, p_sel_registerName("presentedViewController"));
        log_s("[CAP] vcdump presented=", obj_name(pres));
        void *ch = p_objc_msgSend(rvc, p_sel_registerName("childViewControllers"));
        unsigned int cc = ch ? (unsigned int)p_objc_msgSend(ch, p_sel_registerName("count")) : 0;
        log2("[CAP] vcdump childcount=", cc);
        for (unsigned int k = 0; k < cc; k++) {
            void *vc = p_objc_msgSend(ch, p_sel_registerName("objectAtIndex:"), k);
            log2("[CAP] vcdump childidx=", k);
            log_s("[CAP] vcdump childvc=", obj_name(vc));
        }
    }
}

/* Layer subtree dump: proves whether the pushed view controller's view is in
 * the window's layer tree and where it sits. */
static void dump_layer_tree(void *layer, int depth, int *count)
{
    if (!layer || depth > 5 || !count || *count > 30) return;
    (*count)++;
    cg_rect f = ((cg_rect (*)(void *, void *))p_objc_msgSend)(layer, p_sel_registerName("frame"));
    log2("[CAP] lay depth=", (unsigned)depth);
    log_s("[CAP] lay cls=", p_object_getClassName ? p_object_getClassName(layer) : "?");
    log2("[CAP] lay x=", (unsigned)(int)f.x);
    log2("[CAP] lay y=", (unsigned)(int)f.y);
    log2("[CAP] lay w=", (unsigned)(int)f.w);
    log2("[CAP] lay h=", (unsigned)(int)f.h);
    void *subs = p_objc_msgSend(layer, p_sel_registerName("sublayers"));
    unsigned int n = subs ? (unsigned int)p_objc_msgSend(subs, p_sel_registerName("count")) : 0;
    for (unsigned int k = 0; k < n; k++)
        dump_layer_tree(p_objc_msgSend(subs, p_sel_registerName("objectAtIndex:"), k), depth + 1, count);
}


/* Resolve the Carousel window straight from UIApplication. watchOS 3.0 never reaches
 * -[CSLUIMainViewController viewDidAppear:] in our runs, so the shim must not depend on it. */
static int obj_responds(void *obj, const char *selname)
{
    if (!obj || !p_objc_msgSend) return 0;
    return (unsigned int)p_objc_msgSend(obj, p_sel_registerName("respondsToSelector:"),
                                       p_sel_registerName(selname)) ? 1 : 0;
}

/* Report whether the wrist/setup keys we wrote into the image are actually visible to the app. */
static void dump_defaults(void)
{
    static const char *keys[4] = {"FakeAlwaysOnWrist", "DisableWristDetection",
                                  "ShowOnWristStatus", "ShowCompanionLinkStatus"};
    static const char *doms[3] = {"com.apple.demo-settings", "com.apple.Carousel",
                                   "NSGlobalDomain"};
    for (int d = 0; d < 3; d++) {
        for (int k = 0; k < 4; k++) {
            void *v = p_CFPreferencesCopyAppValue ? p_CFPreferencesCopyAppValue(keys[k], doms[d]) : 0;
            char line[160];
            int n = 0;
            const char *p1 = doms[d];
            while (*p1 && n < 120) line[n++] = *p1++;
            line[n++] = ' ';
            p1 = keys[k];
            while (*p1 && n < 150) line[n++] = *p1++;
            line[n++] = '=';
            line[n++] = v ? '1' : '0';
            line[n] = 0;
            log_s("[CAP] pref ", line);
        }
    }
}

static void *find_carousel_window(void **out_mvc)
{
    if (out_mvc) *out_mvc = 0;
    void *uiAppCls = p_objc_getClass("UIApplication");
    if (!uiAppCls) { log1("[CAP] fcw no UIApplication class"); return 0; }
    void *app = p_objc_msgSend(uiAppCls, p_sel_registerName("sharedApplication"));
    if (!app) { log1("[CAP] fcw sharedApplication nil"); return 0; }
    void *win = 0;
    if (obj_responds(app, "keyWindow"))
        win = p_objc_msgSend(app, p_sel_registerName("keyWindow"));
    void *wins = obj_responds(app, "windows") ? p_objc_msgSend(app, p_sel_registerName("windows")) : 0;
    long wn = wins ? p_CFArrayGetCount(wins) : 0;
    {
        static int wlog = 0;
        if (!wlog) { wlog = 1; log2("[CAP] windows ", (unsigned)wn); }
    }
    for (long i = 0; i < wn && !win; i++)
        win = p_CFArrayGetValueAtIndex(wins, i);
    if (!win) {
        static int nwlog = 0;
        if (nwlog < 3) { nwlog++; log2("[CAP] fcw windows count=", (unsigned)wn); }
        return 0;
    }
    void *rvc = obj_responds(win, "rootViewController")
        ? p_objc_msgSend(win, p_sel_registerName("rootViewController")) : 0;
    {
        static int rlog = 0;
        if (!rlog && rvc) { rlog = 1; log_s("[CAP] rootVC ", obj_name(rvc)); }
    }
    for (int d = 0; rvc && d < 12; d++) {
        const char *cn = obj_name(rvc);
        if (cn && streq(cn, "CSLUIMainViewController")) {
            if (out_mvc) *out_mvc = rvc;
            return win;
        }
        rvc = p_objc_msgSend(rvc, p_sel_registerName("parentViewController"));
    }
    return win;
}


/* --- watchOS 3.0 main-thread probe (CAP_HOOKS 0x200) ---
 *
 * Everything we tried so far ran find_carousel_window() from the render worker thread, where
 * [UIApplication sharedApplication] comes back NULL (UIKit is main-thread-only), so the 3.0
 * fallback path was never actually exercised. These hooks run on the main thread and report
 * what UIKit really has: the window list, the key window and the view controllers that appear.
 */
static void (*orig_base_vc_viewDidLoad)(void *, void *);
static void (*orig_window_makeKey)(void *, void *);
static void *g_probe_first_vc = 0;
static int g_probe_report_done = 0;

static void probe_report(void)
{
    void *uiAppCls = p_objc_getClass("UIApplication");
    if (!uiAppCls) { log1("[CAP] probe no UIApplication class"); return; }
    void *app = p_objc_msgSend(uiAppCls, p_sel_registerName("sharedApplication"));
    if (!app) { log1("[CAP] probe sharedApplication nil"); return; }
    void *wins = obj_responds(app, "windows") ? p_objc_msgSend(app, p_sel_registerName("windows")) : 0;
    long wn = wins ? p_CFArrayGetCount(wins) : -1;
    void *kw = obj_responds(app, "keyWindow") ? p_objc_msgSend(app, p_sel_registerName("keyWindow")) : 0;
    log2("[CAP] probe app=", (unsigned)app);
    log2("[CAP] probe windows=", (unsigned)wn);
    log2("[CAP] probe keyWindow=", (unsigned)kw);
    for (long i = 0; i < wn && i < 8; i++) {
        void *w = p_CFArrayGetValueAtIndex(wins, i);
        log_s("[CAP] probe win ", obj_name(w));
        void *rvc = obj_responds(w, "rootViewController")
            ? p_objc_msgSend(w, p_sel_registerName("rootViewController")) : 0;
        log_s("[CAP] probe rootVC ", obj_name(rvc));
    }
}

static void probe_report_once(void)
{
    if (g_probe_report_done) return;
    g_probe_report_done = 1;
    probe_report();
}

static void hook_base_vc_viewDidLoad(void *self, void *cmd)
{
    if (orig_base_vc_viewDidLoad) orig_base_vc_viewDidLoad(self, cmd);
    if (!g_probe_first_vc) {
        g_probe_first_vc = self;
        log_s("[CAP] probe first VC ", obj_name(self));
        probe_report_once();
    }
}

static void hook_window_makeKeyAndVisible(void *self, void *cmd)
{
    log_s("[CAP] probe makeKeyAndVisible ", obj_name(self));
    if (orig_window_makeKey) orig_window_makeKey(self, cmd);
    probe_report();
    /* The window exists on the main thread now: rasterise it into our IOSurface. */
    render_window_to_surface(self);
}


/* --- watchOS 3.0 startup trace (CAP_HOOKS 0x400) ---
 *
 * watchOS 3.0's Carousel never gets past the Apple logo: no UIViewController ever loads its
 * view and no UIWindow is ever made key. The objc metadata of the 3.0 Carousel shows the
 * startup chain (CarouselStartup -> waitForServices / runDemoOrSetupAssistantIfNeeded ->
 * Carousel startUI -> mainInterfaceDidAppear), so we trace exactly those steps to see which
 * one never happens.
 */
static void (*orig_startUI)(void *, void *);
static void (*orig_waitForServices)(void *, void *);
static void (*orig_runDemoOrSetup)(void *, void *, void *, int);
static void (*orig_appleLogoDone)(void *, void *);
static void (*orig_mainInterfaceDidAppear)(void *, void *);
static void (*orig_makeMainWindowVisible)(void *, void *);
static void (*orig_loadPlugins)(void *, void *);
static unsigned int (*orig_isInSetup)(void *, void *);
static unsigned int (*orig_setupNeedsToRun)(void *, void *);
static unsigned int (*orig_setupCompleted)(void *, void *);
static unsigned int (*orig_inSetup)(void *, void *);
static unsigned int (*orig_isOrShouldBeRunning)(void *, void *);

static void hook_startUI(void *self, void *cmd)
{
    log1("[CAP] trace Carousel startUI enter");
    if (orig_startUI) orig_startUI(self, cmd);
    log1("[CAP] trace Carousel startUI exit");
}

static void hook_waitForServices(void *self, void *cmd)
{
    log1("[CAP] trace CarouselStartup waitForServices enter");
    if (orig_waitForServices) orig_waitForServices(self, cmd);
    log1("[CAP] trace CarouselStartup waitForServices exit");
}

static void hook_runDemoOrSetup(void *self, void *cmd, void *arg, int checkDemo)
{
    log1("[CAP] trace runDemoOrSetupAssistantIfNeeded checkDemo=");
    log2("[CAP] trace   checkDemo=", (unsigned)checkDemo);
    if (orig_runDemoOrSetup) orig_runDemoOrSetup(self, cmd, arg, checkDemo);
}

static void hook_appleLogoDone(void *self, void *cmd)
{
    log1("[CAP] trace CarouselStartup _appleLogoDone");
    if (orig_appleLogoDone) orig_appleLogoDone(self, cmd);
}

static void hook_mainInterfaceDidAppear(void *self, void *cmd)
{
    log1("[CAP] trace CarouselStartup mainInterfaceDidAppear");
    if (orig_mainInterfaceDidAppear) orig_mainInterfaceDidAppear(self, cmd);
}

static void hook_makeMainWindowVisible(void *self, void *cmd)
{
    log1("[CAP] trace Carousel _makeMainWindowVisibleAndKeyWindowIfNone");
    if (orig_makeMainWindowVisible) orig_makeMainWindowVisible(self, cmd);
}

static void hook_loadPlugins(void *self, void *cmd)
{
    log1("[CAP] trace CarouselStartup loadPlugins");
    if (orig_loadPlugins) orig_loadPlugins(self, cmd);
}

/* Force the device into "setup already done / not in setup" state: watchOS 3.0 blocks the whole
 * main UI behind the Setup Assistant, which cannot finish without a paired iPhone. */
static unsigned int hook_isInSetup(void *self, void *cmd)
{
    log1("[CAP] force Carousel isInSetup -> 0");
    return 0;
}

static unsigned int hook_setupNeedsToRun(void *self, void *cmd)
{
    log1("[CAP] force CSLSetupAssistant _setupNeedsToRun -> 0");
    return 0;
}

static unsigned int hook_setupCompleted(void *self, void *cmd)
{
    log1("[CAP] force CSLSetupAssistant setupCompleted -> 1");
    return 1;
}

static unsigned int hook_inSetup(void *self, void *cmd)
{
    log1("[CAP] force CSLSetupAssistant inSetup -> 0");
    return 0;
}

static unsigned int hook_isOrShouldBeRunning(void *self, void *cmd)
{
    log1("[CAP] force CSLSetupAssistant isOrShouldBeRunning -> 0");
    return 0;
}


/* deeper startup trace: everything that runs before CarouselStartup's work */
static void (*orig_app_didFinishLaunching)(void *, void *, void *, void *);
static void (*orig_preFBHook)(void *, void *);
static void (*orig_postFBHook)(void *, void *);
static void (*orig_preFBSystemAppMain)(void *, void *);
static void (*orig_carousel_init)(void *, void *);
static void (*orig_startup_init)(void *, void *);
static void (*orig_populateUIState)(void *, void *, void *);
static void (*orig_aliveForWatchdog)(void *, void *, void *);
static void (*orig_performDeferredLaunchWork)(void *, void *);
static void (*orig_finishCarouselStartup)(void *, void *);

static void hook_app_didFinishLaunching(void *self, void *cmd, void *app, void *opts)
{
    log1("[CAP] trace Carousel applicationDidFinishLaunching");
    if (orig_app_didFinishLaunching) orig_app_didFinishLaunching(self, cmd, app, opts);
    log1("[CAP] trace Carousel applicationDidFinishLaunching exit");
}
static void hook_preFBHook(void *self, void *cmd)
{
    log1("[CAP] trace preFrontBoardInitializationHook");
    if (orig_preFBHook) orig_preFBHook(self, cmd);
    log1("[CAP] trace preFrontBoardInitializationHook exit");
}
static void hook_postFBHook(void *self, void *cmd)
{
    log1("[CAP] trace postFrontBoardInitializationHook");
    if (orig_postFBHook) orig_postFBHook(self, cmd);
}
static void hook_preFBSystemAppMain(void *self, void *cmd)
{
    log1("[CAP] trace preFBSystemAppMain");
    if (orig_preFBSystemAppMain) orig_preFBSystemAppMain(self, cmd);
}
static void hook_carousel_init(void *self, void *cmd)
{
    log1("[CAP] trace Carousel init");
    if (orig_carousel_init) orig_carousel_init(self, cmd);
}
static void hook_startup_init(void *self, void *cmd)
{
    log1("[CAP] trace CarouselStartup init");
    if (orig_startup_init) orig_startup_init(self, cmd);
}
static void hook_populateUIState(void *self, void *cmd, void *state)
{
    log1("[CAP] trace Carousel populateUIState");
    if (orig_populateUIState) orig_populateUIState(self, cmd, state);
}
static void hook_aliveForWatchdog(void *self, void *cmd, void *dict)
{
    log1("[CAP] trace Carousel applicationIsAliveForSystemWatchdog");
    if (orig_aliveForWatchdog) orig_aliveForWatchdog(self, cmd, dict);
}
static void hook_performDeferredLaunchWork(void *self, void *cmd)
{
    log1("[CAP] trace CarouselStartup _performDeferredLaunchWork");
    if (orig_performDeferredLaunchWork) orig_performDeferredLaunchWork(self, cmd);
}
static void hook_finishCarouselStartup(void *self, void *cmd)
{
    log1("[CAP] trace CarouselStartup _finishCarouselStartup");
    if (orig_finishCarouselStartup) orig_finishCarouselStartup(self, cmd);
}


/* --- UIKit startup probe (CAP_HOOKS 0x800) ---
 *
 * The Carousel app delegate is never even created (-[Carousel init] never runs), so the process
 * dies inside UIKit's own startup. These hooks show how far UIApplicationMain gets.
 */
static void (*orig_uiapp_init)(void *, void *);
static void (*orig_uiapp_run)(void *, void *);
static void (*orig_uiapp_setDelegate)(void *, void *, void *);
static void *(*orig_uiapp_shared)(void *, void *);

static void hook_uiapp_init(void *self, void *cmd)
{
    log_s("[CAP] trace UIApplication-ish init ", obj_name(self));
    if (orig_uiapp_init) orig_uiapp_init(self, cmd);
    log1("[CAP] trace UIApplication init exit");
}

static void hook_uiapp_run(void *self, void *cmd)
{
    log1("[CAP] trace UIApplication run");
    if (orig_uiapp_run) orig_uiapp_run(self, cmd);
}

static void hook_uiapp_setDelegate(void *self, void *cmd, void *del)
{
    log_s("[CAP] trace UIApplication setDelegate ", obj_name(del));
    if (orig_uiapp_setDelegate) orig_uiapp_setDelegate(self, cmd, del);
}

static void *hook_uiapp_shared(void *self, void *cmd)
{
    void *r = orig_uiapp_shared ? orig_uiapp_shared(self, cmd) : 0;
    static int n = 0;
    if (n < 10) {
        n++;
        log2("[CAP] trace +[UIApplication sharedApplication] -> ", (unsigned)r);
        /* Who asks for the UIApplication instance before UIApplicationMain runs? */
        log_caller("[CAP] sharedApplication caller", __builtin_return_address(0));
    }
    return r;
}

static void swizzle_classmethod(void *cls, const char *name, void **orig, void *hook)
{
    if (!cls || !p_object_getClass || !p_class_getInstanceMethod) return;
    void *meta = p_object_getClass(cls);
    void *m = meta ? p_class_getInstanceMethod(meta, p_sel_registerName(name)) : 0;
    if (!m) { log_s("[CAP] missing class method ", name); return; }
    *orig = p_method_getImplementation(m);
    p_method_setImplementation(m, hook);
    log1("[CAP] hooked");
    log_s("[CAP] hook +[", name);
}



/* NanoMediaUI's now-playing screen builds @[ +[NMUTheme statusBarSourceIndicatorImage] ] when
 * the playback source is unknown. That image comes from an asset catalog CoreUI cannot match
 * here (no kMGArtworkDeviceIdiom answer), so it is nil and the array literal throws
 * NSInvalidArgumentException as soon as playback starts. Hand back an empty image instead. */
static void *(*orig_nmu_sbimg)(void *, void *);
static void *g_nmu_empty_img;
static void *hook_nmu_sbimg(void *self, void *sel)
{
    void *r = orig_nmu_sbimg ? orig_nmu_sbimg(self, sel) : 0;
    if (r) return r;
    if (!g_nmu_empty_img) {
        void *ui = p_objc_getClass("UIImage");
        void *a = ui ? p_objc_msgSend(ui, p_sel_registerName("alloc")) : 0;
        g_nmu_empty_img = a ? p_objc_msgSend(a, p_sel_registerName("init")) : 0;
        log1("[CAP] NMUTheme statusBarSourceIndicatorImage nil -> empty UIImage");
    }
    return g_nmu_empty_img;
}

/* A local track is playable only if -[MPMediaLibraryPlaybackItemMetadata
 * _cachedLocalPlaybackAssetFilePathWithIntegrityCheck:YES ...] returns its file. With the check on,
 * that needs ML3TrackPropertyVerifiedIntegrity, i.e. ML3TrackIntegrityVerify() against
 * item_extra.integrity, a FairPlay digest (ML3TrackIntegrityCompute) that the paired phone's sync
 * normally leaves behind. A library written on the host has no digest and FairPlay computes none
 * here (-[ML3MusicLibrary updateTrackIntegrity] writes nothing), so every track reads as a damaged
 * download: the method clears the cached path, deletes the .m4a and returns nil, and NanoMusic's
 * queue ends empty ("don't have a current item after reload"). Ask for the path without the
 * digest check; the temporary-cloud-download and streaming-quality checks still apply. */
static void *(*orig_ml_cachedpath)(void *, void *, int, void *, void *, void *);
static void *hook_ml_cachedpath(void *self, void *sel, int check, void *q, void *pt, void *ub)
{
    static int logged;
    if (check && !logged) { logged = 1; log1("[CAP] local asset path: integrity check off"); }
    return orig_ml_cachedpath(self, sel, 0, q, pt, ub);
}

/* dladdr() lets us name the image a return address belongs to (the 32-bit Dl_info layout is
 * four pointers, which matches the armv7 ABI). */
typedef struct {
    const char *dli_fname;
    void *dli_fbase;
    const char *dli_sname;
    void *dli_saddr;
} n31_dl_info;
static int (*p_dladdr)(const void *, n31_dl_info *);

static void log_caller(const char *tag, void *addr)
{
    if (!addr) { log_s(tag, "(null)"); return; }
    log2(tag, (unsigned)addr);
    if (p_dladdr) {
        n31_dl_info info;
        info.dli_fname = 0; info.dli_fbase = 0; info.dli_sname = 0; info.dli_saddr = 0;
        if (p_dladdr(addr, &info) && info.dli_fname) {
            log_s("[CAP] caller image ", info.dli_fname);
            log2("[CAP] caller image base=", (unsigned)info.dli_fbase);
            log2("[CAP] caller offset=", (unsigned)((char *)addr - (char *)info.dli_fbase));
        }
    }
}


/* --- UIKit method dump (CAP_HOOKS 0x2000) ---
 *
 * watchOS 3.0's Carousel never gets a UIApplication instance: UIKit's own
 * +[UIApplication sharedApplication] returns nil. To see why, we need the real implementation
 * of that class method, so we look it up in the metaclass at runtime and print its IMP.
 */
static void dump_methods_of(void *cls, const char *tag, int maxn)
{
    if (!cls || !p_class_copyMethodList || !p_method_getName || !p_sel_getName) return;
    unsigned int n = 0;
    void *ms = p_class_copyMethodList(cls, &n);
    if (!ms) { log_s(tag, "(no method list)"); return; }
    log_s(tag, " count=");
    log2(tag, n);
    int printed = 0;
    for (unsigned int i = 0; i < n && printed < maxn; i++) {
        void *m = ((void **)ms)[i];
        void *sel = m ? p_method_getName(m) : 0;
        const char *nm = (sel && p_sel_getName) ? p_sel_getName(sel) : 0;
        if (!nm) continue;
        printed++;
        log_s("[CAP] sel ", nm);
        void *imp = p_method_getImplementation(m);
        log2("[CAP]   imp=", (unsigned)imp);
        if (streq(nm, "sharedApplication") || streq(nm, "init") || streq(nm, "run"))
            log_caller("[CAP]   imp image", imp);
    }
}


/* watchOS 3.0 moved the startup chain into class methods on CarouselStartup / CSLSetupAssistant.
 * swizzle() only finds instance methods, so the class methods have to be hooked through the
 * metaclass - otherwise they are silently skipped ("[CAP] missing ..."). */
static void (*orig_cls_preFBSystemAppMain)(void *, void *);
static void (*orig_cls_preFBHook)(void *, void *);
static void (*orig_cls_postFBHook)(void *, void *);
static unsigned int (*orig_cls_setupNeedsToRun)(void *, void *);
static unsigned int (*orig_cls_inSetup)(void *, void *);
static void (*orig_cls_runDemoOrSetup)(void *, void *, void *);

static void hook_cls_preFBSystemAppMain(void *self, void *cmd)
{
    log1("[CAP] trace +[CarouselStartup preFBSystemAppMain] enter");
    if (orig_cls_preFBSystemAppMain) orig_cls_preFBSystemAppMain(self, cmd);
    log1("[CAP] trace +[CarouselStartup preFBSystemAppMain] exit");
}

static void hook_cls_postFBHook(void *self, void *cmd)
{
    log1("[CAP] trace +[CarouselStartup postFrontBoardInitializationHook] enter");
    if (orig_cls_postFBHook) orig_cls_postFBHook(self, cmd);
    log1("[CAP] trace +[CarouselStartup postFrontBoardInitializationHook] exit");
}

static void hook_cls_preFBHook(void *self, void *cmd)
{
    log1("[CAP] trace +[CarouselStartup preFrontBoardInitializationHook] enter");
    if (orig_cls_preFBHook) orig_cls_preFBHook(self, cmd);
    log1("[CAP] trace +[CarouselStartup preFrontBoardInitializationHook] exit");
}

static unsigned int hook_cls_setupNeedsToRun(void *self, void *cmd)
{
    unsigned int r = orig_cls_setupNeedsToRun ? orig_cls_setupNeedsToRun(self, cmd) : 0;
    log2("[CAP] trace +[CSLSetupAssistant _setupNeedsToRun] = ", r);
    return r;
}

static unsigned int hook_cls_inSetup(void *self, void *cmd)
{
    unsigned int r = orig_cls_inSetup ? orig_cls_inSetup(self, cmd) : 0;
    log2("[CAP] trace +[CSLSetupAssistant inSetup] = ", r);
    return r;
}

static void hook_cls_runDemoOrSetup(void *self, void *cmd, void *arg)
{
    log1("[CAP] trace +[CarouselStartup runDemoOrSetupAssistantIfNeeded:]");
    if (orig_cls_runDemoOrSetup) orig_cls_runDemoOrSetup(self, cmd, arg);
}


/* --- watchOS 3.0: find where FBSystemAppMain stops (CAP_HOOKS 0x8000) ---
 *
 * The startup chain reaches +[CarouselStartup preFrontBoardInitializationHook] but never
 * reaches the app delegate's -applicationDidFinishLaunching:, and +[UIApplication
 * sharedApplication] returns nil. UIKit's own class methods tell us which step blocks:
 * _startWindowServerIfNecessary / _startStatusBarServerIfNecessary talk to the render
 * server and the status bar server over XPC.
 */
static void (*orig_uiapp_init)(void *, void *);
static void (*orig_startWindowServer)(void *, void *);
static void (*orig_startStatusBarServer)(void *, void *);
static void (*orig_registerAsSystemApp)(void *, void *);

static void hook_uiapp_init2(void *self, void *cmd)
{
    log1("[CAP] trace -[UIApplication init] enter");
    if (orig_uiapp_init) orig_uiapp_init(self, cmd);
    log1("[CAP] trace -[UIApplication init] exit");
}

static void hook_startWindowServer(void *self, void *cmd)
{
    log1("[CAP] trace +[UIApplication _startWindowServerIfNecessary] enter");
    if (orig_startWindowServer) orig_startWindowServer(self, cmd);
    log1("[CAP] trace +[UIApplication _startWindowServerIfNecessary] exit");
}

static void hook_startStatusBarServer(void *self, void *cmd)
{
    log1("[CAP] trace +[UIApplication _startStatusBarServerIfNecessary] enter");
    if (orig_startStatusBarServer) orig_startStatusBarServer(self, cmd);
    log1("[CAP] trace +[UIApplication _startStatusBarServerIfNecessary] exit");
}

static void hook_registerAsSystemApp(void *self, void *cmd)
{
    log1("[CAP] trace +[UIApplication registerAsSystemApp] enter");
    if (orig_registerAsSystemApp) orig_registerAsSystemApp(self, cmd);
    log1("[CAP] trace +[UIApplication registerAsSystemApp] exit");
}

static const char *find_str(const char *hay, const char *needle)
{
    if (!hay || !needle) return 0;
    size_t nl = 0;
    while (needle[nl]) nl++;
    if (!nl) return hay;
    for (; *hay; hay++) {
        size_t i = 0;
        while (i < nl && hay[i] == needle[i]) i++;
        if (i == nl) return hay;
    }
    return 0;
}

/* watchOS 3.0 needs a different boot path from the verified 2.1 one, so the shim asks the
 * filesystem which OS it runs on instead of guessing from the Carousel class layout. */
static int detect_os_major(void)
{
    const char *paths[2] = {"/System/Library/CoreServices/SystemVersion.plist",
                            "/System/Library/CoreServices/Preferences/SystemVersion.plist"};
    for (int i = 0; i < 2; i++) {
        if (!p_open || !p_read || !p_close) break;
        int fd = p_open(paths[i], O_RDONLY, 0);
        if (fd < 0) continue;
        char buf[512];
        long n = p_read(fd, buf, (size_t)sizeof(buf) - 1);
        p_close(fd);
        if (n <= 0) continue;
        buf[n] = 0;
        const char *hit = find_str(buf, "ProductVersion");
        if (!hit) continue;
        /* XML plist: <key>ProductVersion</key><string>3.0</string> */
        while (*hit && *hit != '>') hit++;
        if (*hit != '>') continue;
        hit++;
        while (*hit && *hit != '>') hit++;
        if (*hit != '>') continue;
        hit++;
        {
            int maj = 0;
            while (*hit >= '0' && *hit <= '9') {
                maj = maj * 10 + (*hit - '0');
                hit++;
            }
            if (maj > 0) return maj;
        }
    }
    return 0;
}

/* Log every loaded Carousel class once, so we can see what watchOS 3.0 really provides. */
static void dump_csl_classes(void)
{
    if (!p_objc_getClassList || !p_class_getName) return;
    static void *seen[8192];
    static int seen_n = 0;
    void *buf[8192];
    int n = p_objc_getClassList(buf, 8192);
    /* objc_getClassList reports the total class count, which can exceed the buffer we gave it:
     * reading past the end made class_getName() chase a garbage pointer and SIGBUS the app. */
    if (n > 8192) n = 8192;
    if (n < 0) n = 0;
    for (int i = 0; i < n; i++) {
        const char *cn = p_class_getName(buf[i]);
        if (!cn) continue;
        if (!((cn[0] == 'C' && cn[1] == 'S' && cn[2] == 'L') ||
              (cn[0] == 'I' && cn[1] == 'O' && cn[2] == 'S' && cn[3] == 'S' && cn[4] == 'H' && cn[5] == 'L') ||
              (cn[0] == 'H' && cn[1] == 'I' && cn[2] == 'D') ||
              (cn[0] == 'C' && cn[1] == 'L' && cn[2] == 'K') ||
              (cn[0] == 'N' && cn[1] == 'C'))) continue;
        int dup = 0;
        for (int k = 0; k < seen_n; k++)
            if (seen[k] == buf[i]) { dup = 1; break; }
        if (dup) continue;
        if (seen_n < 8192) seen[seen_n++] = buf[i];
        log_s("[CAP] class ", cn);
    }
}

/* Only swizzle a method the class implements ITSELF: class_getInstanceMethod() also finds
 * inherited methods, and replacing (for example) NSObject's -init would break every allocation. */
static int class_implements(void *cls, const char *name)
{
    if (!cls || !p_class_copyMethodList || !p_method_getName || !p_sel_getName) return 0;
    unsigned int mn = 0;
    void *ms = p_class_copyMethodList(cls, &mn);
    if (!ms) return 0;
    for (unsigned int i = 0; i < mn; i++) {
        void *m = ((void **)ms)[i];
        void *sel = m ? p_method_getName(m) : 0;
        const char *nm = (sel && p_sel_getName) ? p_sel_getName(sel) : 0;
        if (nm && streq(nm, name)) return 1;
    }
    return 0;
}

static void swizzle(void *cls, const char *name, void **orig, void *hook)
{
    if (!cls) return;
    void *sel = p_sel_registerName(name);
    void *m = p_class_getInstanceMethod(cls, sel);
    if (!m) { log_s("[CAP] missing ", name); return; }
    *orig = p_method_getImplementation(m);
    p_method_setImplementation(m, hook);
    log1("[CAP] hooked");
    log_s("[CAP] hook ", name);
    log_s("[CAP] hookcls ", cls_name(cls) ? cls_name(cls) : "?");
}

static int hook_ret1(void *self, void *sel) {
    return 1;
}

/* 13V144 Carousel spends the pre-startUI CPU in
 * -[MCProfileConnection _queueCreateAndResumePublicXPCConnection], which
 * profiled's absence turns into an XPC reconnect loop. One attempt is enough
 * for the error handler; further entries return. */
static void (*orig_mc_priv_xpc)(void *, void *);
static void (*orig_mc_pub_xpc)(void *, void *);
static unsigned int g_mc_priv_once;
static unsigned int g_mc_pub_once;

static void hook_mc_priv_xpc(void *self, void *cmd)
{
    (void)self; (void)cmd; (void)orig_mc_priv_xpc;
    if (g_mc_priv_once++) return;
    /* The first call barrier-syncs on profiled and never returns (thread_switch). */
    log1("[CAP] MCProfileConnection private XPC skipped");
}

static void hook_mc_pub_xpc(void *self, void *cmd)
{
    (void)self; (void)cmd; (void)orig_mc_pub_xpc;
    if (g_mc_pub_once++) return;
    log1("[CAP] MCProfileConnection public XPC skipped");
}

/* 13V144 then blocks in semaphore_wait inside
 * +[FBSystemApp systemApplicationIsAliveForWatchdog:], which calls
 * -[BKSSystemApplication bootstrap] -> checkIn/ping and never gets a reply.
 * Same treatment as the 2.1 devices call: do not make the call. */
static unsigned int g_fb_watchdog_once, g_bks_boot_once, g_bks_check_once, g_bks_ping_once;

static int hook_fb_watchdog(void *self, void *cmd, void *client)
{
    (void)self; (void)cmd; (void)client;
    if (g_fb_watchdog_once++) return 1;
    log1("[CAP] FBSystemApp watchdog skipped");
    return 1;
}

static void hook_bks_bootstrap(void *self, void *cmd)
{
    (void)self; (void)cmd;
    if (g_bks_boot_once++) return;
    log1("[CAP] BKS bootstrap skipped");
}

static void hook_bks_checkin(void *self, void *cmd)
{
    (void)self; (void)cmd;
    if (g_bks_check_once++) return;
    log1("[CAP] BKS checkIn skipped");
}

static int hook_bks_ping(void *self, void *cmd)
{
    (void)self; (void)cmd;
    if (g_bks_ping_once++) return 1;
    log1("[CAP] BKS ping skipped");
    return 1;
}

/* After bootstrap returns, FBApplicationLibrary _reload blocks in
 * -[MCProfileConnection checkIn] via removedSystemAppBundleIDs. profiled
 * is not running, so the check-in wait never completes. */
static unsigned int g_mc_check_once, g_mc_removed_once;

static void hook_mc_checkin(void *self, void *cmd)
{
    (void)self; (void)cmd;
    if (g_mc_check_once++) return;
    log1("[CAP] MCProfileConnection checkIn skipped");
}

#if CAP_HOOKS & 0x2000000
/* NanoPassKit's NPKLibrary raises an assertion when it cannot refresh the pass
 * descriptions ("failed to update its pass descriptions too many times"), which
 * aborts the Carousel (SIGABRT). launchd then re-execs it: that is the
 * respring under the finger. This nano has no Wallet at all, so an empty
 * description list is the correct answer. */
static void *(*orig_npk_passdescs)(void *, void *);
static void *hook_npk_passdescs(void *self, void *cmd)
{
    static int n;
    if (n++ < 4) log1("[CAP] NPKLibrary passDescriptions -> empty");
    (void)self; (void)cmd;
    void *cls = p_objc_getClass("NSArray");
    if (cls && p_objc_msgSend && p_sel_registerName)
        return p_objc_msgSend(cls, p_sel_registerName("array"));
    return 0;
}
#endif

static void *hook_mc_removed_apps(void *self, void *cmd)
{
    (void)self; (void)cmd;
    if (g_mc_removed_once++) return 0;
    log1("[CAP] removedSystemAppBundleIDs nil");
    return 0;
}

/* 13V144 then busy-loops in -[IDSDaemonController blockUntilConnected]
 * (dispatch_group_wait_slow -> semaphore_timedwait). identityservicesd is
 * not running. Returning is the same kind of skip as the 2.1 devices patch. */
static unsigned int g_ids_block_once;

static void hook_ids_block_until(void *self, void *cmd)
{
    (void)self; (void)cmd;
    if (g_ids_block_once++) return;
    log1("[CAP] IDS blockUntilConnected skipped");
}

/* watchOS 2.2.2 ships identityservicesd in N31InactiveJobs: the daemon never
 * starts, and -[IDSDaemonController blockUntilConnected] plus the 2-second
 * reconnect turn every failed connection into a service lookup (about 580 per
 * minute). The original -_makeConnectionWithLaunch:completionBlock: already has
 * a synchronous NO branch that does not call completion; the caller handles NO
 * itself, so refusing the connect here stops the loop without side effects. */
static int g_ids_gate_inactive = -1;
static int (*orig_ids_make_conn)(void *, void *, int, void *);
static unsigned int g_ids_gate_refused;
static const char g_ids_gate_msg_on[] __attribute__((used)) =
    "[CAP] IDS gate: inactive=1";
static const char g_ids_gate_msg_off[] __attribute__((used)) =
    "[CAP] IDS gate: inactive=0";

static void ids_gate_compute(void)
{
    int inactive = 0;
    if (g_ids_gate_inactive >= 0) return;
    if (p_open) {
        int fd = p_open("/System/Library/LaunchDaemons/com.apple.identityservicesd.plist",
                        O_RDONLY, 0);
        if (fd < 0) {
            int fd_inactive = p_open(
                "/System/Library/N31InactiveJobs/LaunchDaemons/com.apple.identityservicesd.plist",
                O_RDONLY, 0);
            if (fd_inactive >= 0) {
                if (p_close) p_close(fd_inactive);
                inactive = 1;
            }
        } else if (p_close) {
            p_close(fd);
        }
    }
    g_ids_gate_inactive = inactive;
    if (inactive) log1(g_ids_gate_msg_on);
    else log1(g_ids_gate_msg_off);
}

static int hook_ids_make_conn(void *self, void *cmd, int launch, void *completion)
{
    if (g_ids_gate_inactive == 1) {
        (void)self; (void)cmd; (void)launch; (void)completion;
        if (g_ids_gate_refused++ < 3) log1("[CAP] IDS gate: refused connect");
        return 0;
    }
    if (!orig_ids_make_conn) return 0;
    return orig_ids_make_conn(self, cmd, launch, completion);
}

/* --- watchOS 3.0 startup trace table (CAP_HOOKS 0x10000) ---
 *
 * The previous probe only hooked *class* methods of CarouselStartup / CSLSetupAssistant, but
 * otool -oV on Carousel3 shows that init, applicationDidFinishLaunching, waitForServices,
 * runDemoOrSetupAssistantIfNeeded: and the whole CSLSetupAssistant gate are *instance*
 * methods ("[CAP] missing ..." therefore meant "not installed", not "never called").
 *
 * One generic hook per return kind keeps the table small: the original IMP is looked up by
 * (class, selector), so the same hook can serve several classes.
 */
#define TRACE_MAX 48
#define TRACE_LOGS 8

typedef struct {
    const char *cls;
    const char *sel;
    void *orig;
    int logs;
} trace_ent;

static trace_ent g_trace[TRACE_MAX];
static int g_trace_n = 0;

static trace_ent *trace_find(void *self, void *cmd)
{
    const char *nm = (p_sel_getName && cmd) ? p_sel_getName(cmd) : 0;
    const char *cn = self ? obj_name(self) : 0;
    trace_ent *fallback = 0;
    int nfallback = 0;
    int i;
    if (!nm) return 0;
    for (i = 0; i < g_trace_n; i++) {
        if (!streq(g_trace[i].sel, nm)) continue;
        if (cn && g_trace[i].cls && streq(g_trace[i].cls, cn)) return &g_trace[i];
        fallback = &g_trace[i];
        nfallback++;
    }
    /* A subclass instance misses the exact match: fall back only when the selector is
     * unambiguous, otherwise we could call the wrong implementation. */
    return (nfallback == 1) ? fallback : 0;
}

static void trace_hook_void(void *self, void *cmd, void *arg)
{
    trace_ent *e = trace_find(self, cmd);
    const char *nm = e ? e->sel : "?";
    if (!e) { log1("[CAP] trace (unresolved) "); return; }
    if (e->logs < TRACE_LOGS) { e->logs++; log_s("[CAP] trace ", nm); }
    if (e->orig) ((void (*)(void *, void *, void *))e->orig)(self, cmd, arg);
}

static void *trace_hook_id(void *self, void *cmd)
{
    trace_ent *e = trace_find(self, cmd);
    const char *nm = e ? e->sel : "?";
    void *r = 0;
    if (!e) { log1("[CAP] trace (unresolved id) "); return 0; }
    if (e->logs < TRACE_LOGS) { e->logs++; log_s("[CAP] trace ", nm); }
    if (e->orig) r = ((void *(*)(void *, void *))e->orig)(self, cmd);
    return r;
}

static unsigned int trace_hook_bool(void *self, void *cmd)
{
    trace_ent *e = trace_find(self, cmd);
    const char *nm = e ? e->sel : "?";
    unsigned int r = 0;
    if (!e) { log1("[CAP] trace (unresolved bool) "); return 0; }
    if (e->logs < TRACE_LOGS) {
        e->logs++;
        log_s("[CAP] trace ", nm);
        if (e->orig) r = ((unsigned int (*)(void *, void *))e->orig)(self, cmd);
        log2("[CAP]   -> ", r);
        return r;
    }
    if (e->orig) r = ((unsigned int (*)(void *, void *))e->orig)(self, cmd);
    return r;
}

static void trace_register(void *cls, const char *sel, void *orig, int kind)
{
    if (g_trace_n >= TRACE_MAX) return;
    void *hook = (kind == 1) ? (void *)trace_hook_id :
                 (kind == 2) ? (void *)trace_hook_bool : (void *)trace_hook_void;
    g_trace[g_trace_n].cls = cls_name(cls);
    g_trace[g_trace_n].sel = sel;
    g_trace[g_trace_n].orig = orig;
    g_trace[g_trace_n].logs = 0;
    g_trace_n++;
    log_s("[CAP] traced ", sel);
    log_s("[CAP] tracecls ", cls_name(cls) ? cls_name(cls) : "?");
    return;
}

static void trace_install(void *cls, const char *sel, int kind)
{
    if (!cls || !p_class_getInstanceMethod || !p_method_getImplementation ||
        !p_method_setImplementation || !p_sel_registerName) return;
    if (!class_implements(cls, sel)) { log_s("[CAP] no impl ", sel); return; }
    void *m = p_class_getInstanceMethod(cls, p_sel_registerName(sel));
    if (!m) { log_s("[CAP] missing ", sel); return; }
    void *orig = p_method_getImplementation(m);
    p_method_setImplementation(m, (kind == 1) ? (void *)trace_hook_id :
                                    (kind == 2) ? (void *)trace_hook_bool :
                                                  (void *)trace_hook_void);
    trace_register(cls, sel, orig, kind);
}

static void trace_install_class(void *cls, const char *sel, int kind)
{
    if (!cls || !p_object_getClass || !p_class_getInstanceMethod ||
        !p_method_getImplementation || !p_method_setImplementation || !p_sel_registerName) return;
    void *meta = p_object_getClass(cls);
    if (!meta) return;
    void *m = p_class_getInstanceMethod(meta, p_sel_registerName(sel));
    if (!m) { log_s("[CAP] missing class method ", sel); return; }
    void *orig = p_method_getImplementation(m);
    p_method_setImplementation(m, (kind == 1) ? (void *)trace_hook_id :
                                    (kind == 2) ? (void *)trace_hook_bool :
                                                  (void *)trace_hook_void);
    trace_register(cls, sel, orig, kind);
}

/* Runtime anchors with the image they live in: watchOS 3.0 loads some libraries
 * (libobjc, libsystem_kernel, libdispatch) from files instead of the dyld cache, so their
 * runtime addresses do NOT follow the cache slide. The kernel's syscall trace prints those
 * pcs; without the image base we cannot map them back to a symbol. */
static void log_anchor2(const char *name)
{
    void *p = dlsym((void *)-2, name);
    log_s("[CAP] anchor ", name);
    log2("[CAP]   addr=", (unsigned)p);
    if (p && p_dladdr) {
        n31_dl_info info;
        info.dli_fname = 0; info.dli_fbase = 0; info.dli_sname = 0; info.dli_saddr = 0;
        if (p_dladdr(p, &info) && info.dli_fname) {
            log_s("[CAP]   image ", info.dli_fname);
            log2("[CAP]   base=", (unsigned)info.dli_fbase);
        }
    }
}

/* --- CAP_HOOKS 0x20000: thread stack dump (watchOS 3.0 stall analysis) ---
 *
 * watchOS 3.0's Carousel never draws a single pixel: no UIApplication instance is ever
 * created, so the stall is somewhere inside the FrontBoard bring-up. Guessing from the
 * kernel side only tells us *that* a thread sits in ulock_wait, not *who* waits and on
 * what. So we ask the kernel for our own task's thread list and read THREAD_EXTENDED_INFO,
 * whose tail holds the kernel-unwound call stack (struct pth_stack_truncated).
 *
 * The exact offset of that array differs between Darwin releases, so we do not guess it:
 * we score every word of the structure with dladdr() and keep the longest run of words
 * that map back into a loaded image. That run is the stack; everything else is metadata.
 */
typedef unsigned int n31_mport;
typedef unsigned int n31_mcount;
static int (*p_task_threads)(n31_mport, n31_mport *, n31_mcount *);
static int (*p_thread_info)(n31_mport, int, void *, n31_mcount *);
static int (*p_mach_task_self_)(void);
static int g_stackdump_started = 0;

static int addr_in_image(unsigned int a)
{
    n31_dl_info info;
    if (!p_dladdr || a < 0x1000) return 0;
    info.dli_fname = 0; info.dli_fbase = 0; info.dli_sname = 0; info.dli_saddr = 0;
    return p_dladdr((void *)a, &info) && info.dli_fname != 0;
}

static void dump_one_thread(n31_mport th, unsigned int idx)
{
    unsigned int basic[16];
    n31_mcount bc = 16;
    unsigned int ext[256];
    n31_mcount ec = 256;
    int best = -1, bestlen = 0, run = 0;

    log2("[CAP] thread ", idx);
    log2("[CAP]  port ", th);
    if (p_thread_info && p_thread_info(th, 1 /* THREAD_BASIC_INFO */, basic, &bc) == 0) {
        log2("[CAP]  bi suspend ", basic[0]);
        log2("[CAP]  bi sleep ", basic[1]);
        log2("[CAP]  bi vsize ", basic[2]);
        log2("[CAP]  bi run_state ", basic[3]);
        log2("[CAP]  bi flags ", basic[4]);
    } else {
        log1("[CAP]  basic info failed");
    }
    if (!p_thread_info || p_thread_info(th, 3 /* THREAD_EXTENDED_INFO */, ext, &ec) != 0) {
        log1("[CAP]  ext info failed");
        return;
    }
    log2("[CAP]  ext words ", ec);
    for (n31_mcount i = 0; i < ec; i++) {
        if (addr_in_image(ext[i])) {
            run++;
            if (run > bestlen) { bestlen = run; best = (int)i - run + 1; }
        } else {
            run = 0;
        }
    }
    log2("[CAP]  stack words ", (unsigned)bestlen);
    if (bestlen < 3) return;
    {
        int n = bestlen < 48 ? bestlen : 48;
        for (int i = 0; i < n; i++) {
            unsigned int a = ext[best + i];
            log2("[CAP]  frame addr ", a);
            if (p_dladdr) {
                n31_dl_info info;
                info.dli_fname = 0; info.dli_fbase = 0; info.dli_sname = 0; info.dli_saddr = 0;
                if (p_dladdr((void *)a, &info) && info.dli_fname) {
                    log_s("[CAP]   img ", info.dli_fname);
                    log2("[CAP]   base ", (unsigned)info.dli_fbase);
                    log2("[CAP]   off ", (unsigned)((char *)a - (char *)info.dli_fbase));
                    log_s("[CAP]   sname ", info.dli_sname ? info.dli_sname : "(none)");
                }
            }
        }
    }
}

static void dump_all_threads(void)
{
    n31_mport *list = 0;
    n31_mcount cnt = 0;
    n31_mport task;

    if (!p_task_threads || !p_mach_task_self_) { log1("[CAP] no mach thread APIs"); return; }
    task = (n31_mport)p_mach_task_self_();
    log2("[CAP] dump task ", task);
    if (p_task_threads(task, &list, &cnt) != 0) { log1("[CAP] task_threads failed"); return; }
    log2("[CAP] thread count ", cnt);
    for (n31_mcount i = 0; i < cnt && i < 64; i++) dump_one_thread(list[i], i);
}

static void *stackdump_fn(void *arg)
{
    (void)arg;
    for (int r = 0; r < 6; r++) {
        if (p_sleep) p_sleep(20);
        log1("[CAP] ===== THREAD DUMP =====");
        dump_all_threads();
    }
    return 0;
}

/* 13V144 spins before startUI. task_threads faults on this kernel, so sample the
 * interrupted thread from SIGPROF and walk the ARM r7 frame chain. */
struct n31_uc {
    int onstack;
    unsigned mask;
    void *ss_sp;
    unsigned ss_size;
    int ss_flags;
    void *link;
    unsigned mcsize;
    unsigned *mc;
};
struct n31_itv { int sec; int usec; int isec; int iusec; };

static volatile int g_stk_left;

static void stk_hex(char *d, unsigned v)
{
    int i;
    for (i = 7; i >= 0; i--) {
        unsigned nib = (v >> (i * 4)) & 15u;
        d[7 - i] = (char)(nib < 10u ? '0' + nib : 'a' + nib - 10u);
    }
}

static void stk_sample(int sig, void *info, void *ctx)
{
    struct n31_uc *uc = (struct n31_uc *)ctx;
    char buf[160];
    int n = 0;
    unsigned pc = 0, lr = 0, fp = 0, frames[6];
    int nf = 0;
    (void)sig;
    (void)info;
    if (g_stk_left <= 0 || !p_write || fd_con < 0)
        return;
    g_stk_left--;
    {
        char mark[24];
        int k = 0;
        mark[k++] = '['; mark[k++] = 'C'; mark[k++] = 'A'; mark[k++] = 'P'; mark[k++] = ']';
        mark[k++] = ' '; mark[k++] = 's'; mark[k++] = 'i'; mark[k++] = 'g'; mark[k++] = ' ';
        stk_hex(mark + k, (unsigned)ctx);
        k += 8;
        mark[k++] = '\n';
        p_write(fd_con, mark, (size_t)k);
    }
    if (!uc || (unsigned)uc < 0x1000u || (unsigned)uc >= 0x50000000u)
        return;
    {
        unsigned *w = (unsigned *)uc;
        char raw[96];
        int k = 0, i;
        raw[k++] = '['; raw[k++] = 'C'; raw[k++] = 'A'; raw[k++] = 'P'; raw[k++] = ']';
        raw[k++] = ' '; raw[k++] = 'r'; raw[k++] = 'a'; raw[k++] = 'w';
        for (i = 0; i < 8; i++) {
            raw[k++] = ' ';
            stk_hex(raw + k, w[i]);
            k += 8;
        }
        raw[k++] = '\n';
        p_write(fd_con, raw, (size_t)k);
    }
    if (uc->mc && uc->mcsize >= 12u + 17u * 4u) {
        pc = uc->mc[3 + 15];
        lr = uc->mc[3 + 14];
        fp = uc->mc[3 + 7];
    }
    while (nf < 6 && fp > 0x1000u && (fp & 3u) == 0u) {
        unsigned next = *(unsigned *)fp;
        unsigned ret = *(unsigned *)(fp + 4u);
        if (next <= fp || next > fp + 0x40000u)
            break;
        frames[nf++] = ret;
        fp = next;
    }
    (void)fp;
    buf[n++] = '['; buf[n++] = 'C'; buf[n++] = 'A'; buf[n++] = 'P'; buf[n++] = ']'; buf[n++] = ' ';
    buf[n++] = 's'; buf[n++] = 't'; buf[n++] = 'k'; buf[n++] = ' ';
    stk_hex(buf + n, pc); n += 8; buf[n++] = ' ';
    stk_hex(buf + n, lr); n += 8;
    {
        int i;
        for (i = 0; i < nf; i++) {
            buf[n++] = ' ';
            stk_hex(buf + n, frames[i]);
            n += 8;
        }
    }
    buf[n++] = ' ';
    stk_hex(buf + n, uc->mcsize);
    n += 8;
    buf[n++] = '\n';
    p_write(fd_con, buf, (size_t)n);
    if (fd >= 0) p_write(fd, buf, (size_t)n);
}

/* sendsig enters the trampoline with r0=catcher, r1=infostyle, r2=sig,
 * r3=siginfo, and the ucontext pointer stored at [sp]. A C sigaction
 * handler therefore sees a null context on this kernel. */
void n31_sig_note(unsigned sig, unsigned info, unsigned uctx)
{
    unsigned pc = 0, lr = 0, fp = 0, frames[6];
    int nf = 0;
    (void)info;
    if (g_stk_left <= 0) return;
    g_stk_left--;
    if (uctx > 0x1000u && uctx < 0x50000000u && (uctx & 3u) == 0u) {
        unsigned mc = *(unsigned *)(uctx + 28u);
        unsigned mcsize = *(unsigned *)(uctx + 24u);
        if (mc > 0x1000u && mc < 0x50000000u && mcsize >= 80u) {
            fp = *(unsigned *)(mc + 40u);
            lr = *(unsigned *)(mc + 68u);
            pc = *(unsigned *)(mc + 72u);
        }
    }
    while (nf < 6 && fp > 0x1000u && fp < 0x50000000u && (fp & 3u) == 0u) {
        unsigned next = *(unsigned *)fp;
        unsigned ret = *(unsigned *)(fp + 4u);
        if (next <= fp || next > fp + 0x40000u) break;
        frames[nf++] = ret;
        fp = next;
    }
    {
        char buf[160];
        int n = 0, i;
        buf[n++] = '['; buf[n++] = 'C'; buf[n++] = 'A'; buf[n++] = 'P'; buf[n++] = ']';
        buf[n++] = ' '; buf[n++] = 'b'; buf[n++] = 'l'; buf[n++] = 'k'; buf[n++] = ' ';
        stk_hex(buf + n, sig); n += 8; buf[n++] = ' ';
        stk_hex(buf + n, pc); n += 8; buf[n++] = ' ';
        stk_hex(buf + n, lr); n += 8;
        for (i = 0; i < nf; i++) {
            buf[n++] = ' ';
            stk_hex(buf + n, frames[i]);
            n += 8;
        }
        buf[n++] = '\n';
        if (p_write && fd_con >= 0) p_write(fd_con, buf, (size_t)n);
    }
}

__attribute__((naked)) void n31_sigtramp(void)
{
    __asm__ volatile(
        "mov r4, r1\n\t"
        "ldr r5, [sp]\n\t"
        "mov r0, r2\n\t"
        "mov r1, r3\n\t"
        "mov r2, r5\n\t"
        "bl _n31_sig_note\n\t"
        "mov r0, r5\n\t"
        "mov r1, r4\n\t"
        "movw r12, #184\n\t"
        "svc #0x80\n\t"
        "b .\n\t"
    );
}

static void n31_arm_sample_start(void)
{
    struct {
        unsigned handler;
        unsigned tramp;
        unsigned mask;
        int flags;
    } sa;
    struct n31_itv it;
    int (*p___sigaction)(int, const void *, void *);
    int (*p_setitimer)(int, const void *, void *);
    int rc;
    p___sigaction = dlsym((void *)-2, "__sigaction");
    p_setitimer = dlsym((void *)-2, "setitimer");
    if (!p___sigaction || !p_setitimer) {
        log1("[CAP] no __sigaction/setitimer");
        return;
    }
    sa.handler = (unsigned)n31_sigtramp;
    sa.tramp = (unsigned)n31_sigtramp | 1u;
    sa.mask = 0;
    sa.flags = 0x0042; /* SA_SIGINFO | SA_RESTART */
    rc = p___sigaction(14, &sa, 0);
    if (rc != 0) {
        log2("[CAP] __sigaction rc ", (unsigned)rc);
        return;
    }
    it.sec = 8; it.usec = 0; it.isec = 8; it.iusec = 0;
    g_stk_left = 8;
    rc = p_setitimer(0, &it, 0); /* ITIMER_REAL */
    log2("[CAP] SIGALRM tramp rc ", (unsigned)rc);
}

/* backboardd calls IOMobileFramebufferRequestPowerChange(conn, 0) to blank.
 * That is the selector-12 path that tears the scanout down and launchd then
 * starts a new Carousel. The symbol lives in the dyld cache, so this only
 * runs in a process that actually has it (backboardd). Power-on still works
 * because the kernel already lit the panel during boot; both states return
 * success and do nothing, which keeps the panel where the kernel left it. */
static void neuter_framebuffer_power(void)
{
    void *fb = dlopen("/System/Library/PrivateFrameworks/IOMobileFramebuffer.framework/IOMobileFramebuffer", 2);
    void *fn = dlsym(fb ? fb : (void *)-2, "IOMobileFramebufferRequestPowerChange");
    if (!fn) fn = dlsym((void *)-2, "IOMobileFramebufferRequestPowerChange");
    if (!fn) { log1("[CAP] no RequestPowerChange"); return; }
    unsigned addr = (unsigned)fn & ~1u;
    int (*p_mprotect)(void *, unsigned, int) = (int (*)(void *, unsigned, int))dlsym((void *)-2, "mprotect");
    void (*dflush)(void *, unsigned) = (void (*)(void *, unsigned))dlsym((void *)-2, "sys_dcache_flush");
    void (*iflush)(void *, unsigned) = (void (*)(void *, unsigned))dlsym((void *)-2, "sys_icache_invalidate");
    if (!p_mprotect) { log1("[CAP] no mprotect"); return; }
    unsigned page = addr & ~0xfffu;
    if (p_mprotect((void *)page, 0x2000u, 7) != 0) {
        log2("[CAP] power mprotect failed at ", addr);
        return;
    }
    unsigned short *p = (unsigned short *)addr;
    p[0] = 0x2000; /* movs r0, #0 */
    p[1] = 0x4770; /* bx lr */
    if (dflush) dflush((void *)addr, 4);
    if (iflush) iflush((void *)addr, 4);
    log2("[CAP] RequestPowerChange neutered ", addr);
}

#if CAP_HOOKS & 0x4000000
/* libSystem backtrace(): the only stack source that works on watchOS 2.2.
 * NSThread there answers "yes" to -respondsToSelector: for -callStackSymbols but
 * the selector is not implemented, so calling it raises a second exception inside
 * the uncaught handler and the process dies before it can print anything. */
static void dump_backtrace(const char *tag)
{
    static int (*p_bt)(void **, int);
    static int tried;
    if (!tried) {
        tried = 1;
        p_bt = (int (*)(void **, int))dlsym((void *)-2, "backtrace");
    }
    if (!p_bt) { log_s(tag, "(no backtrace symbol)"); return; }
    void *bt[32];
    int n = p_bt(bt, 32);
    for (int i = 0; i < n && i < 24; i++) log_caller(tag, bt[i]);
}
#else
static void dump_backtrace(const char *tag)
{
    (void)tag;
}
#endif

#if CAP_HOOKS & 0x1000000
/* An uncaught NSException kills the Carousel (SIGABRT) and launchd re-execs it,
 * which is the respring under the finger. Print the exception and its stack so
 * the offending call site can be identified instead of guessed. */
static void caprobe_uncaught_handler(void *exc)
{
    if (!p_objc_msgSend || !p_sel_registerName || !p_objc_getClass) return;
    void *desc = p_objc_msgSend(exc, p_sel_registerName("description"));
    if (desc) {
        const char *u = (const char *)p_objc_msgSend(desc, p_sel_registerName("UTF8String"));
        log_s("[CAP] UNCAUGHT: ", u);
    }
    dump_backtrace("[CAP] UNCAUGHT");
}
#endif

#if CAP_HOOKS & 0x4000000
/* watchOS 2.2's Carousel aborts with
 *   *** Terminating app due to uncaught exception 'NSInvalidArgumentException',
 *       reason: '-[__NSCFString hasPrefix:]: nil argument'
 * The ARGUMENT is nil (a nil receiver would only return 0 silently), so some
 * Carousel code calls -hasPrefix: with a missing string. Guard the method: log the
 * receiver and the call site, then answer NO instead of raising, so the Carousel
 * survives and launchd does not re-exec it -- that re-exec is the respring. */
static signed char (*orig_hasprefix)(void *, void *, void *);
static signed char hook_hasprefix(void *self, void *cmd, void *arg)
{
    if (!arg) {
        static int n;
        if (n++ < 8) {
            log1("[CAP] hasPrefix: nil argument -> answering NO");
            if (self && p_objc_msgSend && p_sel_registerName) {
                /* -UTF8String already returns a C string; sending it another
                 * objc message treats those bytes as an isa pointer and faults. */
                const char *s = (const char *)p_objc_msgSend(self, p_sel_registerName("UTF8String"));
                log_s("[CAP] hasPrefix receiver=", s);
            }
            dump_backtrace("[CAP] HP");
        }
        return 0;
    }
    return orig_hasprefix ? orig_hasprefix(self, cmd, arg) : 0;
}

/* Install the guard on the class that actually implements the method. __NSCFString
 * may inherit -hasPrefix: from NSString; hooking both would make the hook call
 * itself, so only the owning class is patched. */
static void install_hasprefix_guard(void)
{
    if (!p_objc_getClass || !p_class_getInstanceMethod || !p_method_getImplementation ||
        !p_method_setImplementation || !p_sel_registerName) return;
    void *sel = p_sel_registerName("hasPrefix:");
    void *nsCls = p_objc_getClass("NSString");
    void *cfCls = p_objc_getClass("__NSCFString");
    void *mNs = nsCls ? p_class_getInstanceMethod(nsCls, sel) : 0;
    void *mCf = cfCls ? p_class_getInstanceMethod(cfCls, sel) : 0;
    void *impNs = mNs ? p_method_getImplementation(mNs) : 0;
    void *impCf = mCf ? p_method_getImplementation(mCf) : 0;
    if (!mNs) { log1("[CAP] no NSString hasPrefix:"); return; }
    if (mCf && impCf && impCf != impNs) {
        orig_hasprefix = (signed char (*)(void *, void *, void *))impCf;
        p_method_setImplementation(mCf, (void *)hook_hasprefix);
        log1("[CAP] hasPrefix: guard on __NSCFString");
    } else {
        orig_hasprefix = (signed char (*)(void *, void *, void *))impNs;
        p_method_setImplementation(mNs, (void *)hook_hasprefix);
        log1("[CAP] hasPrefix: guard on NSString");
    }
}
#endif

__attribute__((constructor)) static void caprobe_init(void)
{
    void *h = dlopen("/usr/lib/libSystem.B.dylib", 2);
    p_open = dlsym((void *)-2, "open");
    p_read = dlsym((void *)-2, "read");
    p_write = dlsym((void *)-2, "write");
    p_close = dlsym((void *)-2, "close");
    p_sleep = dlsym((void *)-2, "sleep");
    p_usleep = dlsym((void *)-2, "usleep");
    void *hiok = dlopen("/System/Library/Frameworks/IOKit.framework/IOKit", 2);
    p_IOHIDEventGetType = dlsym(hiok ? hiok : (void *)-2, "IOHIDEventGetType");
    p_IOHIDEventGetIntegerValue = dlsym(hiok ? hiok : (void *)-2, "IOHIDEventGetIntegerValue");
    p_IOHIDEventGetFloatValue = dlsym(hiok ? hiok : (void *)-2, "IOHIDEventGetFloatValue");
    p_IOHIDEventGetChildren = dlsym(hiok ? hiok : (void *)-2, "IOHIDEventGetChildren");
    void *hcf = dlopen("/System/Library/Frameworks/CoreFoundation.framework/CoreFoundation", 2);
    p_CFArrayGetCount = dlsym(hcf ? hcf : (void *)-2, "CFArrayGetCount");
    p_CFArrayGetValueAtIndex = dlsym(hcf ? hcf : (void *)-2, "CFArrayGetValueAtIndex");
    p_CFRelease = dlsym(hcf ? hcf : (void *)-2, "CFRelease");
    p_CFPreferencesCopyAppValue = dlsym(hcf ? hcf : (void *)-2, "CFPreferencesCopyAppValue");
    p_pthread_create = dlsym((void *)-2, "pthread_create");
    p_mach_absolute_time = (unsigned long long (*)(void))dlsym((void *)-2, "mach_absolute_time");
    p_mach_timebase_info = (int (*)(void *))dlsym((void *)-2, "mach_timebase_info");
    if (p_mach_timebase_info) {
        unsigned int tb[2] = {0, 0};
        if (p_mach_timebase_info(tb) == 0 && tb[1]) { g_tb_numer = tb[0]; g_tb_denom = tb[1]; }
    }
    log2("[CAP] tb numer=", g_tb_numer);
    log2("[CAP] tb denom=", g_tb_denom);
    p_dladdr = (int (*)(const void *, n31_dl_info *))dlsym((void *)-2, "dladdr");
    p_dispatch_async_f = dlsym((void *)-2, "dispatch_async_f");
    p_main_q = 0;
    p_dispatch_get_main_queue = dlsym((void *)-2, "dispatch_get_main_queue");
    if (p_dispatch_get_main_queue) {
        /* watchOS 3.0 exports _dispatch_main_q as a function, not the queue object: using it as a
         * queue made the worker jump into garbage (SIGBUS). Always go through the public API. */
        p_main_q = p_dispatch_get_main_queue();
    } else {
        p_main_q = dlsym((void *)-2, "_dispatch_main_q");
    }
    p_posix_spawn = dlsym((void *)-2, "posix_spawn");
    if (!p_open || !p_write) { p_open = dlsym(h, "open"); p_write = dlsym(h, "write"); }
    if (!p_read || !p_close) { p_read = dlsym(h, "read"); p_close = dlsym(h, "close"); }
    if (p_open && p_write) {
        fd = p_open("/private/var/mobile/caprobe.txt", O_WRONLY | O_CREAT | O_APPEND, 0666);
        if (fd < 0) fd = p_open("/tmp/caprobe.txt", O_WRONLY | O_CREAT | O_APPEND, 0666);
        fd_con = p_open("/dev/console", O_WRONLY, 0);
    }
#if CAP_HOOKS & 0x1000000
    if (fd_con >= 0) {
        /* launchd dup2's fd 0/1/2 to /dev/null, so an uncaught ObjC exception,
         * a malloc abort or an assert() message never reaches the serial log.
         * Point stdout/stderr at the console so the abort reason is visible.
         * NEVER do this in launchd itself: on watchOS 2.1 it makes the init
         * process die in a loop (250k aborts, 131 MB of serial log in w221u). */
        int (*p_dup2)(int, int) = (int (*)(int, int))dlsym((void *)-2, "dup2");
        if (p_dup2) {
            p_dup2(fd_con, 1);
            p_dup2(fd_con, 2);
            log1("[CAP] stdout/stderr -> console");
        }
    }
#endif
    {
        int (*p_getpid)(void) = (int (*)(void))dlsym((void *)-2, "getpid");
        g_pid = p_getpid ? (unsigned int)p_getpid() : 0;
    }
    log1("[CAP] loaded v73");
    {
        const char *(*gp)(void) = (const char *(*)(void))dlsym((void *)-2, "getprogname");
        const char *pn = gp ? gp() : 0;
        if (pn && streq(pn, "backboardd")) {
            neuter_framebuffer_power();
            return;
        }
    }
    {
        /* The dyld shared cache is mapped with an ASLR slide: report its base so the PC
         * samples can be turned back into static cache addresses for symbolisation. */
        void *(*p_cachebase)(void) = (void *(*)(void))dlsym((void *)-2, "_dyld_get_shared_cache_base_address");
        if (p_cachebase) {
            void *b = p_cachebase();
            log2("[CAP] shared cache base=", (unsigned)b);
            if (b) log2("[CAP] shared cache slide=", (unsigned)b - 0x1a000000u);
        } else {
            log1("[CAP] no _dyld_get_shared_cache_base_address");
        }
    }
    log2("[CAP] dispatch_async_f ", (unsigned)(p_dispatch_async_f != 0));
    log2("[CAP] main_q ", (unsigned)(p_main_q != 0));
    log2("[CAP] get_main_queue fn ", (unsigned)(p_dispatch_get_main_queue != 0));
    log2("[CAP] main_q ptr ", (unsigned)(uint32_t)p_main_q);

    if (p_open) {
        int afd = p_open("/private/var/mobile/n31_autotest_audio", O_RDONLY, 0);
        if (afd >= 0) {
            p_close(afd);
            void *h_av = dlopen("/System/Library/Frameworks/AVFoundation.framework/AVFoundation", 2);
            (void)h_av;
        }
    }

    void *ho = dlopen("/usr/lib/libobjc.A.dylib", 2);
    p_objc_getClass = dlsym(ho, "objc_getClass");
    p_objc_allocateClassPair = dlsym(ho, "objc_allocateClassPair");
    p_class_addMethod = dlsym(ho, "class_addMethod");
    p_objc_registerClassPair = dlsym(ho, "objc_registerClassPair");
    p_class_createInstance = dlsym(ho, "class_createInstance");
    p_object_getClass = dlsym(ho, "object_getClass");
    p_sel_registerName = dlsym(ho, "sel_registerName");
    p_class_getInstanceMethod = dlsym(ho, "class_getInstanceMethod");
    p_method_getImplementation = dlsym(ho, "method_getImplementation");
    p_method_setImplementation = dlsym(ho, "method_setImplementation");
    p_objc_msgSend = dlsym(ho, "objc_msgSend");
    p_object_getClassName = dlsym(ho, "object_getClassName");
    p_objc_getClassList = dlsym(ho, "objc_getClassList");
    p_class_getName = dlsym(ho, "class_getName");
    p_class_copyMethodList = dlsym(ho, "class_copyMethodList");
    p_class_getSuperclass = dlsym(ho, "class_getSuperclass");
    p_class_copyIvarList = dlsym(ho, "class_copyIvarList");
    p_ivar_getName = dlsym(ho, "ivar_getName");
    p_ivar_getTypeEncoding = dlsym(ho, "ivar_getTypeEncoding");
    p_object_getIvar = dlsym(ho, "object_getIvar");
    p_malloc = dlsym(ho, "malloc");
    p_method_getName = dlsym(ho, "method_getName");
    p_sel_getName = dlsym(ho, "sel_getName");
    p_method_getTypeEncoding = dlsym(ho, "method_getTypeEncoding");
    p_method_getNumberOfArguments = dlsym(ho, "method_getNumberOfArguments");
    p_method_copyArgumentType = dlsym(ho, "method_copyArgumentType");
    p_method_copyReturnType = dlsym(ho, "method_copyReturnType");
    p_free = dlsym((void *)-2, "free");
    if (!p_objc_getClass) return;

#if CAP_HOOKS & 0x1000000
    {
        void (*p_set_uncaught)(void (*)(void *)) =
            (void (*)(void (*)(void *)))dlsym(ho, "NSSetUncaughtExceptionHandler");
        if (!p_set_uncaught)
            p_set_uncaught = (void (*)(void (*)(void *)))dlsym((void *)-2, "NSSetUncaughtExceptionHandler");
        if (p_set_uncaught) {
            p_set_uncaught(caprobe_uncaught_handler);
            log1("[CAP] uncaught handler installed");
        } else {
            log1("[CAP] no NSSetUncaughtExceptionHandler");
        }
    }
#endif

    void *hio = dlopen("/System/Library/Frameworks/IOSurface.framework/IOSurface", 2);
    p_IOSurfaceCreate = dlsym(hio ? hio : (void *)-2, "IOSurfaceCreate");
    p_IOSurfaceLookup = dlsym(hio ? hio : (void *)-2, "IOSurfaceLookup");
    p_IOSurfaceLock = dlsym(hio ? hio : (void *)-2, "IOSurfaceLock");
    p_IOSurfaceUnlock = dlsym(hio ? hio : (void *)-2, "IOSurfaceUnlock");
    p_IOSurfaceGetBaseAddress = dlsym(hio ? hio : (void *)-2, "IOSurfaceGetBaseAddress");
    p_IOSurfaceGetID = dlsym(hio ? hio : (void *)-2, "IOSurfaceGetID");

    void *hcg = dlopen("/System/Library/Frameworks/CoreGraphics.framework/CoreGraphics", 2);
    p_CGColorSpaceCreateDeviceRGB = dlsym(hcg ? hcg : (void *)-2, "CGColorSpaceCreateDeviceRGB");
    p_CGBitmapContextCreate = dlsym(hcg ? hcg : (void *)-2, "CGBitmapContextCreate");
    p_CGContextSaveGState = dlsym(hcg ? hcg : (void *)-2, "CGContextSaveGState");
    p_CGContextRestoreGState = dlsym(hcg ? hcg : (void *)-2, "CGContextRestoreGState");
    p_CGContextTranslateCTM = dlsym(hcg ? hcg : (void *)-2, "CGContextTranslateCTM");
    p_CGContextScaleCTM = dlsym(hcg ? hcg : (void *)-2, "CGContextScaleCTM");
    p_CGContextDrawImage = dlsym(hcg ? hcg : (void *)-2, "CGContextDrawImage");
    p_CGBitmapContextCreateImage = dlsym(hcg ? hcg : (void *)-2, "CGBitmapContextCreateImage");
    p_CGContextRelease = dlsym(hcg ? hcg : (void *)-2, "CGContextRelease");
    p_CGColorSpaceRelease = dlsym(hcg ? hcg : (void *)-2, "CGColorSpaceRelease");
    p_CGImageRelease = dlsym(hcg ? hcg : (void *)-2, "CGImageRelease");

    void *hui = dlopen("/System/Library/Frameworks/UIKit.framework/UIKit", 2);
    p_UIGraphicsPushContext = dlsym(hui ? hui : (void *)-2, "UIGraphicsPushContext");
    p_UIGraphicsPopContext = dlsym(hui ? hui : (void *)-2, "UIGraphicsPopContext");

    g_os_major = detect_os_major();
    log2("[CAP] os major ", (unsigned)g_os_major);

    void *mvc = p_objc_getClass("CSLUIMainViewController");
    if (mvc && g_os_major == 0) {
        /* Fallback version probe: -[IOSSHLWorkspace canLaunchApplication:launchIntoBackground:url:error:]
         * exists in watchOS 2.1 but was dropped in 3.0, so its absence identifies 3.0. */
        void *wsChk = p_objc_getClass("IOSSHLWorkspace");
        void *mChk = wsChk ? p_class_getInstanceMethod(
            wsChk, p_sel_registerName("canLaunchApplication:launchIntoBackground:url:error:")) : 0;
        g_os_major = mChk ? 2 : 3;
        log2("[CAP] os major fallback ", (unsigned)g_os_major);
    }
    if (!mvc) {
        void *bndCls = p_objc_getClass("NSBundle");
        void *mb = bndCls ? p_objc_msgSend(bndCls, p_sel_registerName("mainBundle")) : 0;
        void *bid = mb ? p_objc_msgSend(mb, p_sel_registerName("bundleIdentifier")) : 0;
        const char *cbid = bid ? (const char *)p_objc_msgSend(bid, p_sel_registerName("UTF8String")) : 0;
        log_s("[CAP] non-Carousel app=", cbid);
        if (cbid && !streq(cbid, "com.apple.nanobuddy") && !streq(cbid, "com.apple.Setup") && !streq(cbid, "com.apple.PreBoard")) {
            /* probe word "nmnative": leave NanoMusic's playback-source and routing gates alone
             * (these three forced returns predate the measured wired-headphone route) */
            if (streq(cbid, "com.apple.NanoMusic")) {
                dlopen("/System/Library/PrivateFrameworks/NanoMediaUI.framework/NanoMediaUI", 2);
                swizzle_classmethod(p_objc_getClass("NMUTheme"), "statusBarSourceIndicatorImage",
                                    (void **)&orig_nmu_sbimg, (void *)hook_nmu_sbimg);
                dlopen("/System/Library/Frameworks/MediaPlayer.framework/MediaPlayer", 2);
                swizzle(p_objc_getClass("MPMediaLibraryPlaybackItemMetadata"),
                        "_cachedLocalPlaybackAssetFilePathWithIntegrityCheck:returningAssetQuality:protectionType:usesPurchaseBundle:",
                        (void **)&orig_ml_cachedpath, (void *)hook_ml_cachedpath);
            }
            if (streq(cbid, "com.apple.NanoMusic") && n31_probe_has("mpnocache")) {
                /* Starting a local track queues setCachedLocalPlaybackAssetFilePath: writes through
                 * medialibraryd's single writer connection; here each one takes minutes and playback
                 * waits behind them. The base class does no caching and just calls the handler. */
                dlopen("/System/Library/Frameworks/MediaPlayer.framework/MediaPlayer", 2);
                void *sub = p_objc_getClass("MPMediaLibraryPlaybackItemMetadata");
                void *base = p_objc_getClass("MPMediaPlaybackItemMetadata");
                void *sel = p_sel_registerName("setCachedLocalPlaybackAssetFilePath:protectionType:assetQuality:withCompletionHandler:");
                void *mb = base ? p_class_getInstanceMethod(base, sel) : 0;
                void *ms = sub ? p_class_getInstanceMethod(sub, sel) : 0;
                if (mb && ms && ms != mb) {
                    p_method_setImplementation(ms, p_method_getImplementation(mb));
                    log1("[CAP] mpnocache: local playback asset cache write skipped");
                } else log1("[CAP] mpnocache: method missing");
            }
            if (streq(cbid, "com.apple.NanoMusic") && n31_probe_has("nmnative")) log1("[CAP] NanoMusic: nmnative, no gate hooks");
            else if (streq(cbid, "com.apple.NanoMusic")) {
                dlopen("/System/Library/PrivateFrameworks/NanoMusicCore.framework/NanoMusicCore", 2);
                void *armCls = p_objc_getClass("NMCAudioRoutingManager");
                void *psmCls = p_objc_getClass("NMCPlaybackSourceManager");
                void *orig_dummy = 0;
                swizzle(armCls, "hasPickedVirtualAudioRoute", &orig_dummy, (void *)hook_ret1);
                swizzle(armCls, "isSpeakerRouteEnabled", &orig_dummy, (void *)hook_ret1);
                swizzle(psmCls, "playbackSource", &orig_dummy, (void *)hook_ret1);
                log1("[CAP] NanoMusic local+3.5mm audio hooks installed!");
            }
            void *uiAppCls = p_objc_getClass("UIApplication");
            if (CAP_HOOKS & 0x02)
                swizzle(uiAppCls, "sendEvent:", (void **)&orig_sendEvent, (void *)hook_sendEvent);
            if (CAP_HOOKS & 0x20000000) {
                /* A nav push that is animated never commits its layer tree
                 * here (the transition is driven by the window server), so the
                 * pushed page would never reach the framebuffer. */
                void *uiViewCls = p_objc_getClass("UIView");
                if (uiViewCls && p_objc_msgSend) {
                    p_objc_msgSend(uiViewCls, p_sel_registerName("setAnimationsEnabled:"), 0);
                    log1("[CAP] UIView animations disabled in app");
                }
            }
            if (p_pthread_create && (CAP_HOOKS & 0x08)) {
                unsigned long tid[4] = {0, 0, 0, 0};
                p_pthread_create(tid, 0, app_worker_fn, 0);
                log1("[CAP] started non-Carousel app render worker!");
                if (CAP_HOOKS & 0x10000000) g_thumb_left = 3;
            }
        }
        return;
    }
    g_is_carousel = 1;

    /* The mach task_threads/thread_info path crashed the Carousel with EXC_BAD_ACCESS on
     * our kernel (the mach traps are not implemented there), so it stays off by default:
     * enable 0x40000 only after the kernel side is fixed. */
    if ((CAP_HOOKS & 0x40000) && p_pthread_create && !g_stackdump_started) {
        g_stackdump_started = 1;
        unsigned long tid3[4] = {0, 0, 0, 0};
        int derr = p_pthread_create(tid3, 0, stackdump_fn, 0);
        log2("[CAP] stackdump pthread err ", (unsigned)derr);
        log1("[CAP] started thread dump thread");
    }

    if ((CAP_HOOKS & 0x8000000) && p_pthread_create && !g_wd_thread_started && g_is_carousel) {
        /* FrontBoard's watchdog policy class may only appear later in the boot,
         * so retry the hook from the discovery thread rather than once here. */
        g_wd_thread_started = 1;
        unsigned long tid3[4] = {0, 0, 0, 0};
        p_pthread_create(tid3, 0, discover_fn, 0);
        log1("[CAP] started watchdog hook discovery thread");
    }

    if (g_os_major >= 3 && (CAP_HOOKS & (0x08 | 0x100)) != 0) {
        /* watchOS 3.0: -[CSLUIMainViewController viewDidAppear:] never fires in our runs, so the
         * render worker has to start on its own and find the window through UIApplication. */
        if ((CAP_HOOKS & 0x08) && !g_worker_started && p_pthread_create) {
            g_worker_started = 1;
            unsigned long tid[4] = {0, 0, 0, 0};
            int perr = p_pthread_create(tid, 0, worker_fn, 0);
            log2("[CAP] worker pthread err ", (unsigned)perr);
            log1("[CAP] started render worker thread (os3)");
        }
        if ((CAP_HOOKS & 0x100) && p_pthread_create) {
            unsigned long tid2[4] = {0, 0, 0, 0};
            p_pthread_create(tid2, 0, discover_fn, 0);
            log1("[CAP] started class discovery thread (os3)");
        }
        if (CAP_HOOKS & 0x04)
            swizzle(mvc, "viewDidLoad", (void **)&orig_viewDidLoad, (void *)hook_viewDidLoad);
        void *owmCls = p_objc_getClass("CSLUIOnWristManager");
        if (owmCls && class_implements(owmCls, "initOnWrist")) {
            swizzle(owmCls, "initOnWrist", (void **)&orig_owm_initOnWrist, (void *)hook_owm_initOnWrist);
        }
        void *sensorCls = p_objc_getClass("CSLWristDetectionSensor");
        if (sensorCls && class_implements(sensorCls, "_setOnWristState:")) {
            swizzle(sensorCls, "_setOnWristState:", (void **)&orig_setWristState, (void *)hook_setWristState);
        }
        void *devStateCls = p_objc_getClass("CSLOnWristDeviceState");
        if (devStateCls && class_implements(devStateCls, "setSensorOnWristState:")) {
            swizzle(devStateCls, "setSensorOnWristState:", (void **)&orig_setSensorState, (void *)hook_setSensorState);
        }
        if (CAP_HOOKS & 0x40) {
            /* CFPreferencesCopyAppValue() goes through cfprefsd over XPC and crashes the Carousel
             * on our kernel, so the defaults probe stays disabled. */
            dump_methods(p_objc_getClass("CSLUIHIDHandler"), "CSLUIHIDHandler");
            dump_methods(mvc, "CSLUIMainViewController");
            dump_methods(p_objc_getClass("CSLUICarouselApplication"), "CSLUICarouselApplication");
            dump_methods(p_objc_getClass("CSLUICompanionLinkStatusViewController"), "CSLUICompanionLinkStatusViewController");
            dump_methods(p_objc_getClass("CSLUIOnWristManager"), "CSLUIOnWristManager");
            dump_methods(p_objc_getClass("CSLClockWindowManager"), "CSLClockWindowManager");
            dump_methods(p_objc_getClass("CSLWristDetectionSensor"), "CSLWristDetectionSensor");
            dump_methods(p_objc_getClass("CSLForcedOnWristAggdObserver"), "CSLForcedOnWristAggdObserver");
            dump_methods(p_objc_getClass("CSLOnWristDeviceState"), "CSLOnWristDeviceState");
        }
    }

    if (CAP_HOOKS & 0x200) {
        /* Probe from the main thread: the render worker cannot touch UIKit safely. */
        void *uvc = p_objc_getClass("UIViewController");
        if (uvc && class_implements(uvc, "viewDidLoad")) {
            swizzle(uvc, "viewDidLoad", (void **)&orig_base_vc_viewDidLoad, (void *)hook_base_vc_viewDidLoad);
            log1("[CAP] probe: UIViewController viewDidLoad hooked");
        }
        void *uw = p_objc_getClass("UIWindow");
        if (uw && class_implements(uw, "makeKeyAndVisible")) {
            swizzle(uw, "makeKeyAndVisible", (void **)&orig_window_makeKey, (void *)hook_window_makeKeyAndVisible);
            log1("[CAP] probe: UIWindow makeKeyAndVisible hooked");
        }
    }

    if (CAP_HOOKS & 0x400) {
        void *carCls = p_objc_getClass("Carousel");
        void *startupCls = p_objc_getClass("CarouselStartup");
        void *setupCls = p_objc_getClass("CSLSetupAssistant");
        if (carCls) {
            swizzle(carCls, "startUI", (void **)&orig_startUI, (void *)hook_startUI);
            swizzle(carCls, "isInSetup", (void **)&orig_isInSetup, (void *)hook_isInSetup);
            /* 13V144 also gates the clock on isInSetupMode. Same answer: setup is done. */
            swizzle(carCls, "isInSetupMode", (void **)&orig_isInSetup, (void *)hook_isInSetup);
            swizzle(carCls, "_makeMainWindowVisibleAndKeyWindowIfNone",
                    (void **)&orig_makeMainWindowVisible, (void *)hook_makeMainWindowVisible);
        }
        if (startupCls) {
            swizzle(startupCls, "waitForServices", (void **)&orig_waitForServices, (void *)hook_waitForServices);
            swizzle(startupCls, "_runDemoOrSetupAssistantIfNeeded:shouldCheckDemoMode:",
                    (void **)&orig_runDemoOrSetup, (void *)hook_runDemoOrSetup);
            swizzle(startupCls, "_appleLogoDone", (void **)&orig_appleLogoDone, (void *)hook_appleLogoDone);
            swizzle(startupCls, "mainInterfaceDidAppear", (void **)&orig_mainInterfaceDidAppear, (void *)hook_mainInterfaceDidAppear);
            swizzle(startupCls, "loadPlugins", (void **)&orig_loadPlugins, (void *)hook_loadPlugins);
        }
        if (carCls) {
            swizzle(carCls, "applicationDidFinishLaunching:", (void **)&orig_app_didFinishLaunching, (void *)hook_app_didFinishLaunching);
            swizzle(carCls, "preFrontBoardInitializationHook", (void **)&orig_preFBHook, (void *)hook_preFBHook);
            swizzle(carCls, "postFrontBoardInitializationHook", (void **)&orig_postFBHook, (void *)hook_postFBHook);
            swizzle(carCls, "init", (void **)&orig_carousel_init, (void *)hook_carousel_init);
            swizzle(carCls, "populateUIState:", (void **)&orig_populateUIState, (void *)hook_populateUIState);
            swizzle(carCls, "applicationIsAliveForSystemWatchdog:", (void **)&orig_aliveForWatchdog, (void *)hook_aliveForWatchdog);
        }
        if (startupCls) {
            swizzle(startupCls, "preFBSystemAppMain", (void **)&orig_preFBSystemAppMain, (void *)hook_preFBSystemAppMain);
            swizzle(startupCls, "preFrontBoardInitializationHook", (void **)&orig_preFBHook, (void *)hook_preFBHook);
            swizzle(startupCls, "postFrontBoardInitializationHook", (void **)&orig_postFBHook, (void *)hook_postFBHook);
            swizzle(startupCls, "init", (void **)&orig_startup_init, (void *)hook_startup_init);
            swizzle(startupCls, "_performDeferredLaunchWork", (void **)&orig_performDeferredLaunchWork, (void *)hook_performDeferredLaunchWork);
            swizzle(startupCls, "_finishCarouselStartup", (void **)&orig_finishCarouselStartup, (void *)hook_finishCarouselStartup);
        }
        if (setupCls) {
            swizzle(setupCls, "_setupNeedsToRun", (void **)&orig_setupNeedsToRun, (void *)hook_setupNeedsToRun);
            swizzle(setupCls, "setupCompleted", (void **)&orig_setupCompleted, (void *)hook_setupCompleted);
            swizzle(setupCls, "inSetup", (void **)&orig_inSetup, (void *)hook_inSetup);
            swizzle(setupCls, "isOrShouldBeRunning", (void **)&orig_isOrShouldBeRunning, (void *)hook_isOrShouldBeRunning);
        }
        log1("[CAP] startup trace hooks installed");
    }

    if (CAP_HOOKS & 0x800) {
        /* Runtime address of objc_msgSend: matching it against the static dyld-cache symbol
         * table gives the cache slide, which is needed to symbolise PC samples. */
        log2("[CAP] objc_msgSend addr=", (unsigned)p_objc_msgSend);
        void *uiAppCls = p_objc_getClass("UIApplication");
        if (uiAppCls) {
            swizzle(uiAppCls, "run", (void **)&orig_uiapp_run, (void *)hook_uiapp_run);
            swizzle(uiAppCls, "setDelegate:", (void **)&orig_uiapp_setDelegate, (void *)hook_uiapp_setDelegate);
            log1("[CAP] UIKit startup probe installed");
        } else {
            log1("[CAP] UIKit startup probe: no UIApplication class");
        }
        if (p_objc_getClassList) {
            int total = p_objc_getClassList(0, 0);
            log2("[CAP] probe objc class count=", (unsigned)total);
        }
    }

    if (CAP_HOOKS & 0x1000) {
        /* Probe UIKit BEFORE any of our hooks are installed: if +[UIApplication sharedApplication]
         * is already nil here, the nil is pre-UIApplicationMain behaviour, not something the
         * shim caused. */
        void *uiAppCls0 = p_objc_getClass("UIApplication");
        if (uiAppCls0) {
            void *app0 = p_objc_msgSend(uiAppCls0, p_sel_registerName("sharedApplication"));
            log2("[CAP] pre-hook +[UIApplication sharedApplication] -> ", (unsigned)app0);
            void *cls2 = p_objc_getClass("UIApplication");
            void *app2 = cls2 ? p_objc_msgSend(cls2, p_sel_registerName("sharedApplication")) : 0;
            log2("[CAP] pre-hook second call -> ", (unsigned)app2);
        } else {
            log1("[CAP] pre-hook: no UIApplication class");
        }
    }

    if (CAP_HOOKS & 0x4000) {
        void *startupCls2 = p_objc_getClass("CarouselStartup");
        void *setupCls2 = p_objc_getClass("CSLSetupAssistant");
        if (startupCls2) {
            swizzle_classmethod(startupCls2, "preFBSystemAppMain",
                                (void **)&orig_cls_preFBSystemAppMain, (void *)hook_cls_preFBSystemAppMain);
            swizzle_classmethod(startupCls2, "preFrontBoardInitializationHook",
                                (void **)&orig_cls_preFBHook, (void *)hook_cls_preFBHook);
            swizzle_classmethod(startupCls2, "postFrontBoardInitializationHook",
                                (void **)&orig_cls_postFBHook, (void *)hook_cls_postFBHook);
            swizzle_classmethod(startupCls2, "runDemoOrSetupAssistantIfNeeded:",
                                (void **)&orig_cls_runDemoOrSetup, (void *)hook_cls_runDemoOrSetup);
        } else {
            log1("[CAP] no CarouselStartup class");
        }
        if (setupCls2) {
            swizzle_classmethod(setupCls2, "_setupNeedsToRun",
                                (void **)&orig_cls_setupNeedsToRun, (void *)hook_cls_setupNeedsToRun);
            swizzle_classmethod(setupCls2, "inSetup",
                                (void **)&orig_cls_inSetup, (void *)hook_cls_inSetup);
        } else {
            log1("[CAP] no CSLSetupAssistant class");
        }
    }

    if (CAP_HOOKS & 0x2000) {
        log2("[CAP] objc_msgSend addr=", (unsigned)p_objc_msgSend);
        void *uiAppCls2 = p_objc_getClass("UIApplication");
        if (uiAppCls2) {
            void *meta = p_object_getClass(uiAppCls2);
            dump_methods_of(meta, "[CAP] UIApplication +methods", 80);
            dump_methods_of(uiAppCls2, "[CAP] UIApplication -methods", 80);
            log_s("[CAP] UIApplication class=", p_object_getClassName ? p_object_getClassName(uiAppCls2) : "?");
            log_s("[CAP] UIApplication meta=", p_object_getClassName && meta ? p_object_getClassName(meta) : "?");
        } else {
            log1("[CAP] no UIApplication class");
        }
    }

    if (CAP_HOOKS & 0x800) {
        /* Install the sharedApplication hook only AFTER the 0x2000 dump, otherwise the dumped
         * IMP would be our own hook instead of UIKit's implementation. */
        void *uiAppCls3 = p_objc_getClass("UIApplication");
        if (uiAppCls3) {
            swizzle_classmethod(uiAppCls3, "sharedApplication", (void **)&orig_uiapp_shared, (void *)hook_uiapp_shared);
        }
    }

    if (CAP_HOOKS & 0x8000) {
        void *uiAppCls4 = p_objc_getClass("UIApplication");
        if (uiAppCls4) {
            if (class_implements(uiAppCls4, "init"))
                swizzle(uiAppCls4, "init", (void **)&orig_uiapp_init, (void *)hook_uiapp_init2);
            swizzle_classmethod(uiAppCls4, "_startWindowServerIfNecessary",
                                (void **)&orig_startWindowServer, (void *)hook_startWindowServer);
            swizzle_classmethod(uiAppCls4, "_startStatusBarServerIfNecessary",
                                (void **)&orig_startStatusBarServer, (void *)hook_startStatusBarServer);
            swizzle_classmethod(uiAppCls4, "registerAsSystemApp",
                                (void **)&orig_registerAsSystemApp, (void *)hook_registerAsSystemApp);
            log1("[CAP] UIApplication init/server hooks installed");
        }
    }

    if (CAP_HOOKS & 0x10000) {
        /* Runtime anchors: the class object and two C symbols give three independent
         * slide checks against the static dyld-cache symbol table. */
        {
            void *aCls = p_objc_getClass("UIApplication");
            log2("[CAP] anchor UIApplication class=", (unsigned)aCls);
            log2("[CAP] anchor UIApplication meta=", (unsigned)(aCls ? p_object_getClass(aCls) : 0));
            log2("[CAP] anchor _UIApplicationMain=", (unsigned)dlsym((void *)-2, "_UIApplicationMain"));
            log2("[CAP] anchor FBSystemAppMain=", (unsigned)dlsym((void *)-2, "FBSystemAppMain"));
            log_anchor2("ulock_wait");
            log_anchor2("kevent_qos");
            log_anchor2("_mach_msg_trap");
            log_anchor2("objc_msgSend");
            log_anchor2("dispatch_async");
        }
        /* watchOS 3.0 startup chain, *instance* methods (otool -oV dump of Carousel3):
         * CarouselStartup owns init / applicationDidFinishLaunching / waitForServices /
         * runDemoOrSetupAssistantIfNeeded:, CSLSetupAssistant owns the setup gate, and
         * Carousel owns startUI. The 0x4000 probe only reached class methods, so these
         * steps were never actually observed before. */
        void *startupCls3 = p_objc_getClass("CarouselStartup");
        void *setupCls3 = p_objc_getClass("CSLSetupAssistant");
        void *carouselCls3 = p_objc_getClass("Carousel");
        if (startupCls3) {
            trace_install(startupCls3, "init", 1);
            trace_install(startupCls3, "applicationDidFinishLaunching", 0);
            trace_install(startupCls3, "waitForServices", 0);
            trace_install(startupCls3, "runDemoOrSetupAssistantIfNeeded:", 0);
            trace_install(startupCls3, "_finishCarouselStartup", 0);
            trace_install(startupCls3, "loadPlugins", 0);
            trace_install(startupCls3, "launchCompleted", 2);
            trace_install(startupCls3, "setupManager", 1);
        } else {
            log1("[CAP] no CarouselStartup class");
        }
        if (setupCls3) {
            trace_install(setupCls3, "init", 1);
            trace_install(setupCls3, "setupApplication", 1);
            trace_install(setupCls3, "setupCompleted", 0);
            trace_install(setupCls3, "isInSetup", 2);
            trace_install(setupCls3, "isInSetup_uncached", 2);
            trace_install(setupCls3, "isOrShouldBeRunning", 2);
            trace_install(setupCls3, "applicationDidFinishLaunching", 0);
            trace_install_class(setupCls3, "sharedInstance", 1);
        } else {
            log1("[CAP] no CSLSetupAssistant class");
        }
        if (carouselCls3) {
            trace_install(carouselCls3, "init", 1);
            trace_install(carouselCls3, "startUI", 0);
            trace_install(carouselCls3, "makeMainWindowVisibleAndKeyIfHidden", 0);
            trace_install(carouselCls3, "applicationDidFinishLaunching:", 0);
        } else {
            log1("[CAP] no Carousel class");
        }
        log1("[CAP] instance startup trace installed");
    }

    void *hid = p_objc_getClass("IOSSHLHIDHandler");
    swizzle(hid, "HandleHIDEvent:", (void **)&orig_handleHID, (void *)hook_handleHID);
    if (CAP_HOOKS & 0x04)
        swizzle(mvc, "viewDidAppear:", (void **)&orig_viewDidAppear, (void *)hook_viewDidAppear);
    void *cUiAppCls = p_objc_getClass("UIApplication");
    if (CAP_HOOKS & 0x02)
        swizzle(cUiAppCls, "sendEvent:", (void **)&orig_sendEvent, (void *)hook_carousel_sendEvent);
    {
        void *caDisp = p_objc_getClass("CAWindowServerDisplay");
        if (caDisp)
            swizzle(caDisp, "setBlanked:", (void **)&orig_setBlanked, (void *)hook_setBlanked);
        else
            log1("[CAP] no CAWindowServerDisplay");
    }
    void *lvcCls = p_objc_getClass("CSLLauncherViewController");
    if (CAP_HOOKS & 0x20)
        swizzle(lvcCls, "tappedIconWithBundleIdentifier:", (void **)&orig_tappedIcon, (void *)hook_tappedIcon);
    void *wsCls = p_objc_getClass("IOSSHLWorkspace");
    void *orig_allow = 0;
    void *orig_can = 0;
    void *appCls = p_objc_getClass("IOSSHLApplication");
    void *orig_lds = 0;
    if (CAP_HOOKS & 0x10) {
        swizzle(wsCls, "shouldAllowAppLaunch", &orig_allow, (void *)hook_allowAppLaunch);
        swizzle(wsCls, "canLaunchApplication:launchIntoBackground:url:error:", &orig_can, (void *)hook_canLaunchApp);
        swizzle(appCls, "isLaunchableDuringSetup", &orig_lds, (void *)hook_launchableDuringSetup);
    }
    if (CAP_HOOKS & 0x80000)
        n31_arm_sample_start();
    /* Probe word "nativemc": leave ManagedConfiguration alone now that profiled can run again
     * (with a working profiled the bypass should go). */
    int n31_nativemc = 0;
    {
        char pb[256]; int fd = p_open("/var/mobile/n31_probe", O_RDONLY, 0);
        if (fd >= 0) { long n = p_read(fd, pb, sizeof(pb) - 1); p_close(fd); if (n > 0) { pb[n] = 0; n31_nativemc = has_sub(pb, "nativemc"); } }
    }
    if (n31_nativemc) log1("[CAP] nativemc: MCProfileConnection bypass off (profiled is running)");
    if ((CAP_HOOKS & 0x200000) && !n31_nativemc) {
        dlopen("/System/Library/PrivateFrameworks/ManagedConfiguration.framework/ManagedConfiguration", 2);
        void *mc = p_objc_getClass("MCProfileConnection");
        if (!mc) {
            log1("[CAP] no MCProfileConnection");
        } else {
            swizzle(mc, "_queueCreateAndResumeXPCConnection",
                    (void **)&orig_mc_priv_xpc, (void *)hook_mc_priv_xpc);
            swizzle(mc, "_queueCreateAndResumePublicXPCConnection",
                    (void **)&orig_mc_pub_xpc, (void *)hook_mc_pub_xpc);
            swizzle(mc, "checkIn", (void **)&orig_mc_priv_xpc, (void *)hook_mc_checkin);
            swizzle(mc, "removedSystemAppBundleIDs",
                    (void **)&orig_mc_priv_xpc, (void *)hook_mc_removed_apps);
        }
        /* 0x400000 skips the BackBoard check-in. Leave it off: that check-in is
         * how Carousel registers for HID, and backboardd is running. */
        if (CAP_HOOKS & 0x400000) {
            dlopen("/System/Library/PrivateFrameworks/FrontBoard.framework/FrontBoard", 2);
            dlopen("/System/Library/PrivateFrameworks/BackBoardServices.framework/BackBoardServices", 2);
            void *fb = p_objc_getClass("FBSystemApp");
            if (fb && p_object_getClass)
                swizzle(p_object_getClass(fb), "systemApplicationIsAliveForWatchdog:",
                        (void **)&orig_mc_priv_xpc, (void *)hook_fb_watchdog);
            else
                log1("[CAP] no FBSystemApp");
            void *bks = p_objc_getClass("BKSSystemApplication");
            if (bks)
                swizzle(bks, "bootstrap", (void **)&orig_mc_priv_xpc, (void *)hook_bks_bootstrap);
            void *bkc = p_objc_getClass("BKSSystemApplicationClient");
            if (bkc) {
                swizzle(bkc, "checkIn", (void **)&orig_mc_priv_xpc, (void *)hook_bks_checkin);
                swizzle(bkc, "ping", (void **)&orig_mc_priv_xpc, (void *)hook_bks_ping);
            }
        }
        dlopen("/System/Library/PrivateFrameworks/IDS.framework/IDS", 2);
        void *ids = p_objc_getClass("IDSDaemonController");
        if (ids)
            swizzle(ids, "blockUntilConnected",
                    (void **)&orig_mc_priv_xpc, (void *)hook_ids_block_until);
        else
            log1("[CAP] no IDSDaemonController");
    }
    /* IDS connect gate: deliberately outside the nativemc / 0x200000 test. */
    if (g_is_carousel) {
        ids_gate_compute();
        if (g_ids_gate_inactive == 1) {
            dlopen("/System/Library/PrivateFrameworks/IDS.framework/IDS", 2);
            void *idsGate = p_objc_getClass("IDSDaemonController");
            const char *idsSel = "_makeConnectionWithLaunch:completionBlock:";
            if (!idsGate) {
                log1("[CAP] no IDSDaemonController");
            } else if (p_class_getInstanceMethod && p_sel_registerName) {
                void *idsMethod = p_class_getInstanceMethod(idsGate, p_sel_registerName(idsSel));
                if (!idsMethod) {
                    log_s("[CAP] missing ", idsSel);
                } else {
                    const char *enc = p_method_getTypeEncoding
                        ? p_method_getTypeEncoding(idsMethod) : 0;
                    if (enc && enc[0] != 'B' && enc[0] != 'c') {
                        log1("[CAP] IDS gate: type mismatch");
                    } else {
                        swizzle(idsGate, idsSel,
                                (void **)&orig_ids_make_conn, (void *)hook_ids_make_conn);
                    }
                }
            }
        }
    }
#if CAP_HOOKS & 0x4000000
    install_hasprefix_guard();
#endif
#if CAP_HOOKS & 0x2000000
    {
        dlopen("/System/Library/PrivateFrameworks/NanoPassKit.framework/NanoPassKit", 2);
        void *npk = p_objc_getClass("NPKLibrary");
        if (npk) {
            swizzle(npk, "passDescriptions", (void **)&orig_npk_passdescs, (void *)hook_npk_passdescs);
        } else {
            log1("[CAP] no NPKLibrary");
        }
    }
#endif
    /* Do not kick MBX here. The submit blocks for seconds and draws to dst=0. */
    log1("[CAP] init v73 done");
}
