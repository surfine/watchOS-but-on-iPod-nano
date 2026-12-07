/* Compile-time hook mask, so a crashing hook can be bisected without changing code paths:
 *   0x01 HID hook   0x02 sendEvent hook   0x04 view controller hooks
 *   0x08 render worker (watchOS 3)         0x10 launch-allow hooks
 *   0x20 tappedIcon hook                    0x40 window/method diagnostics
 *   0x100 class discovery thread (no render worker)
 *   0x1000 pre-hook sharedApplication probe   0x2000 UIKit method/IMP dump
 *   0x4000 CarouselStartup/CSLSetupAssistant class methods
 *   0x8000 UIApplication init/window-server class methods
 *   0x10000 watchOS 3.0 startup chain, instance methods (trace table) */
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
static void *(*p_method_getName)(void *);
static const char *(*p_sel_getName)(void *);

static void *find_carousel_window(void **out_mvc);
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

static unsigned int (*orig_handleHID)(void *, void *, void *);
static void (*orig_viewDidAppear)(void *, void *, int);
static void (*orig_viewDidLoad)(void *, void *);
static void (*orig_tappedIcon)(void *, void *, void *);
static void (*orig_sendEvent)(void *, void *, void *);

static uint32_t g_attached_sid = 0;
static int g_post_exit_recreate = 0;

static void ensure_surface(void)
{
    if (g_ctx || !p_IOSurfaceCreate || !p_CGBitmapContextCreate) return;
    if (!g_is_carousel && p_IOSurfaceLookup && p_open && p_read && p_close) {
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
        p_objc_msgSend(dict, p_sel_registerName("setObject:forKey:"), nsnum(1), nsstr("IOSurfaceIsGlobal"));
        g_surf = p_IOSurfaceCreate(dict);
        log2("[CAP] created IOSurface=", (unsigned)g_surf);
        if (!g_surf) return;
        if (p_IOSurfaceGetID) {
            uint32_t sid = p_IOSurfaceGetID(g_surf);
            log2("[CAP] IOSurface ID=", sid);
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
    if (g_ctx && p_CGContextRelease) { p_CGContextRelease(g_ctx); g_ctx = 0; }
    if (g_surf && p_CFRelease) { p_CFRelease(g_surf); g_surf = 0; }
    g_base = 0;
    ensure_surface();
}

static void sync_shared_surface(void)
{
    if (g_is_carousel || !p_open || !p_read || !p_close) return;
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

static void render_window_to_surface(void *win)
{
    if (CAP_HOOKS & 0x40) log1("[CAP] rws enter");
    ensure_surface();
    if (CAP_HOOKS & 0x40) log1("[CAP] rws surface ready");
    if (!g_ctx || !g_base || !win) return;
    if (p_IOSurfaceLock) p_IOSurfaceLock(g_surf, 0, 0);
    volatile uint32_t *vp = g_base;
    for (int i = 0; i < 240 * 432; i++) vp[i] = 0xff010101u;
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
                if (img) {
                    p_objc_msgSend(ic, p_sel_registerName("setIcon:"), img);
                    pop_cnt++;
                }
                p_objc_msgSend(ic, p_sel_registerName("setHidden:"), 0);
                ((void (*)(void *, void *, float))p_objc_msgSend)(ic, p_sel_registerName("setAlpha:"), 1.0f);
                if (verbose && log_idx < 3) {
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
static volatile int g_app_rendering = 0;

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
        g_rendering = 0;
        return;
    }
    g_tick++;
    void *wsCls = p_objc_getClass("IOSSHLMainWorkspace");
    void *ws = wsCls ? p_objc_msgSend(wsCls, p_sel_registerName("sharedInstance")) : 0;
    unsigned int hasFg = (ws && obj_responds(ws, "hasForegroundApplication"))
        ? (unsigned int)p_objc_msgSend(ws, p_sel_registerName("hasForegroundApplication")) : 0;
    if (hasFg) {
        g_rendering = 0;
        return;
    }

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
        if (mview) {
            ((void (*)(void *, void *, float))p_objc_msgSend)(
                mview, p_sel_registerName("setAlpha:"), (g_tick & 1) ? 0.999f : 1.0f
            );
        }
        g_rendering = 0;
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
    if (mview) {
        ((void (*)(void *, void *, float))p_objc_msgSend)(
            mview, p_sel_registerName("setAlpha:"), (g_tick & 1) ? 0.999f : 1.0f
        );
    }
    g_rendering = 0;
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
    if (lpar && cvc) {
        void *top = p_objc_msgSend(lpar, p_sel_registerName("topViewController"));
        if (top != cvc) {
            p_objc_msgSend(lpar, p_sel_registerName("pushViewController:animated:"), cvc, 0);
        }
    } else if (lvc) {
        p_objc_msgSend(lvc, p_sel_registerName("setViewMode:animated:"), 3, 0);
    }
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
        if ((CAP_HOOKS & 0x40) && (i % 10) == 0) dump_csl_classes();
        try_hid_hooks();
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
        if ((++beat % 50) == 0) log2("[CAP] worker beat ", beat);
        if (p_sleep) p_sleep(2);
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

static void handle_app_pending_touch(void *kw)
{
    if (!g_has_pending_touch || !kw || !p_objc_msgSend) return;
    g_has_pending_touch = 0;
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
                if (del && (unsigned int)p_objc_msgSend(del, p_sel_registerName("respondsToSelector:"), p_sel_registerName("tableView:didSelectRowAtIndexPath:"))) {
                    p_objc_msgSend(del, p_sel_registerName("tableView:didSelectRowAtIndexPath:"), v, ip);
                    log1("[CAP] app selected row!");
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
    if (state == 0 && kw) {
        handle_app_pending_touch(kw);
        sync_shared_surface();
        render_window_to_surface(kw);
        ((void (*)(void *, void *, float))p_objc_msgSend)(
            kw, p_sel_registerName("setAlpha:"), (g_tick++ & 1) ? 0.999f : 1.0f
        );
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
                    }
                }
            }
        }
        tick++;
        if ((trigger || (tick & 7) == 0) && !g_app_rendering && p_dispatch_async_f && p_main_q) {
            g_app_rendering = 1;
            p_dispatch_async_f(p_main_q, 0, render_app_fn);
        }
        if (p_usleep) p_usleep(250000);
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
                } else {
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

static void hook_viewDidAppear(void *self, void *cmd, int anim)
{
    g_mvc = self;
    log2("[CAP] mvc viewDidAppear self=", (unsigned)self);
    if (orig_viewDidAppear) orig_viewDidAppear(self, cmd, anim);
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
                if (p_dispatch_async_f && p_main_q) {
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
    if (!g_rendering && g_mvc && p_dispatch_async_f && p_main_q) {
        g_rendering = 1;
        p_dispatch_async_f(p_main_q, 0, setup_app_grid_and_render);
    }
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
    {
        int (*p_getpid)(void) = (int (*)(void))dlsym((void *)-2, "getpid");
        g_pid = p_getpid ? (unsigned int)p_getpid() : 0;
    }
    log1("[CAP] loaded v70");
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
    p_method_getName = dlsym(ho, "method_getName");
    p_sel_getName = dlsym(ho, "sel_getName");
    if (!p_objc_getClass) return;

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
            if (streq(cbid, "com.apple.NanoMusic")) {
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
            if (p_pthread_create && (CAP_HOOKS & 0x08)) {
                unsigned long tid[4] = {0, 0, 0, 0};
                p_pthread_create(tid, 0, app_worker_fn, 0);
                log1("[CAP] started non-Carousel app render worker!");
            }
        }
        return;
    }
    g_is_carousel = 1;

    if (g_os_major >= 3 && (CAP_HOOKS & (0x08 | 0x100))) {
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
    log1("[CAP] init v71 done");
}
