/*
 * n31_sb_perf.c -- Pure-C SpringBoard performance tuning layer for iOS 7.1.2 on iPod nano 7:
 *   1. Configurable _graphicsQuality override (N31_GRAPHICS_QUALITY, default 10 = native iPhone 4
 *      smooth translucency, saving ~2-4 MiB of live-blur FBO memory).
 *   2. Global CADisplayLink frameInterval cap matching N31_MAX_FPS (default 30 FPS).
 *   3. Home Screen Clock icon discrete FPS driver (N31_CLOCK_FPS, default 15 FPS; supports 0..30)
 *      that blocks native 60 Hz CABasicAnimation re-attachment on _seconds/_minutes/_hours layers
 *      and pauses automatically while any foreground app or Lock Screen is active.
 *   4. Optional transition animation speed multiplier (N31_ANIM_SPEED_X10, default 10 = 1.0x stock
 *      iOS 7.1.2 timing), parallax motion-effect disable, and offline XPC spin silencers.
 *
 * Build with upstream ARMv6 stubs (zero external SDK dependencies):
 *   clang -target armv6-apple-ios4.0 -O2 -fno-stack-protector -c n31_sb_perf.c -o n31_sb_perf.o
 *   <ld_wrap> -arch armv6 -dylib -iphoneos_version_min 3.1 \
 *     -install_name /usr/lib/libn31sbperf.dylib n31_sb_perf.o \
 *     <sdk>/libSystem.B.dylib <sdk>/libobjc.A.dylib -o libn31sbperf.dylib
 */
#include <stdint.h>
#include <stddef.h>

struct lite_timeval {
    long tv_sec;
    int  tv_usec;
};

struct lite_tm {
    int   tm_sec;
    int   tm_min;
    int   tm_hour;
    int   tm_mday;
    int   tm_mon;
    int   tm_year;
    int   tm_wday;
    int   tm_yday;
    int   tm_isdst;
    long  tm_gmtoff;
    char *tm_zone;
    int   _pad[8];
};

extern int open(const char *path, int oflag, ...);
extern long write(int fd, const void *buf, unsigned long count);
extern int close(int fd);
extern int snprintf(char *str, unsigned long size, const char *fmt, ...);
extern unsigned long strlen(const char *s);
extern int strcmp(const char *a, const char *b);
extern char *getenv(const char *name);
extern void *dlsym(void *handle, const char *symbol);
extern void *memset(void *d, int c, unsigned long n);
extern void free(void *ptr);
extern int gettimeofday(void *tv, void *tz);

extern void *objc_getClass(const char *name);
extern void *sel_registerName(const char *name);
extern void *objc_msgSend(void *self, void *op, ...);
extern void *objc_allocateClassPair(void *sup, const char *name, unsigned long extraBytes);
extern void  objc_registerClassPair(void *cls);
extern int   class_addMethod(void *cls, void *sel, void *imp, const char *types);
extern void *class_getInstanceMethod(void *cls, void *sel);
extern void *class_getClassMethod(void *cls, void *sel);
extern void *method_getImplementation(void *m);
extern void *method_setImplementation(void *m, void *imp);
extern void *object_getClass(void *o);
extern const char *class_getName(void *cls);

typedef void (*fn_add_anim_t)(void *, void *, void *, void *);
typedef void (*fn_void0_t)(void *, void *);
typedef void (*fn_void1_t)(void *, void *, void *);
typedef void (*fn_void2_t)(void *, void *, void *, void *);
typedef void (*fn_void_bool_t)(void *, void *, signed char);
typedef void (*fn_void_int_t)(void *, void *, int);
typedef void (*fn_void_long_t)(void *, void *, long);
typedef void (*fn_clock_timer_t)(void *, void *, void *, unsigned int);
typedef void *(*fn_id0_t)(void *, void *);
typedef void *(*fn_id2_t)(void *, void *, void *, void *);
typedef void *(*fn_id_uint_t)(void *, void *, unsigned int);
typedef void *(*fn_id_cstr_t)(void *, void *, const char *);
typedef void *(*fn_id_dbl_t)(void *, void *, double);
typedef void *(*fn_sched_timer_t)(void *, void *, double, void *, void *, void *, signed char);
typedef unsigned int (*fn_uint0_t)(void *, void *);
typedef signed char (*fn_bool0_t)(void *, void *);
typedef signed char (*fn_bool1_t)(void *, void *, void *);
typedef const char *(*fn_cstr0_t)(void *, void *);
typedef float (*fn_float0_t)(void *, void *);
typedef double (*fn_double0_t)(void *, void *);
typedef void (*fn_set_float_t)(void *, void *, float);

typedef struct lite_tm *(*fn_localtime_r_t)(const long *, struct lite_tm *);
typedef void *(*fn_get_ivar_t)(void *, const char *);
typedef long (*fn_ivar_offset_t)(void *);
typedef void **(*fn_copy_ivars_t)(void *, unsigned int *);
typedef const char *(*fn_ivar_name_t)(void *);

static fn_add_anim_t    gOrigAddAnimation     = NULL;
static fn_id0_t         gOrigAppInit          = NULL;
static fn_void_long_t   gOrigDLSetFrameInt    = NULL;
static fn_id2_t         gOrigDLCreate         = NULL;

static fn_void_bool_t   gOrigClockSetAnim     = NULL;
static fn_void1_t       gOrigClockUpdateUnan  = NULL;
static fn_clock_timer_t gOrigClockTimerFired  = NULL;
static fn_void0_t       gOrigClockUpdateState = NULL;
static fn_void0_t       gOrigClockDidMoveWin  = NULL;
static fn_void_bool_t   gOrigClockSetPaused   = NULL;
static fn_void0_t       gOrigClockDealloc     = NULL;

static fn_localtime_r_t gFnLocaltimeR = NULL;

static void *gCAAnimCls        = NULL;
static void *gSelIsKindOfClass = NULL;
static void *gSelRespondsTo    = NULL;
static void *gSelSpeed         = NULL;
static void *gSelSetSpeed      = NULL;
static void *gSelDuration      = NULL;
static void *gSelRepeatCount   = NULL;
static void *gSelCount         = NULL;
static void *gSelObjAtIdx      = NULL;
static void *gSelUTF8          = NULL;

#define MAX_CLOCK_VIEWS 8
#define MAX_CLOCK_HANDS (MAX_CLOCK_VIEWS * 3)
static void *gClockViews[MAX_CLOCK_VIEWS];
static void *gClockHandLayers[MAX_CLOCK_HANDS];
static void *gClockHandOwner[MAX_CLOCK_HANDS];
static int   gClockHooksInstalled = 0;
static int   gClockIvarsProbed    = 0;
static long  gOffClockSec         = -1;
static long  gOffClockMin         = -1;
static long  gOffClockHour        = -1;
static void *gClockTimer          = NULL;
static void *gClockTarget         = NULL;
static void *gKeyRotZ             = NULL;
static int   gLastMinHourSec      = -1;
static int   gLastFallbackSec     = -1;
static int   gClockWasPausedByApp = 0;
static unsigned int gClockTickCnt = 0;
static unsigned int gClockBlockedAnims = 0;

static int   gTargetGraphicsQuality = 10;
static int   gMaxFPS                = 30;
static long  gMinDisplayLinkDiv     = 2;
static int   gClockFPS              = 15;
static float gAnimSpeed             = 1.0f;

static int gGraphicsHooked    = 0;
static int gDisplayLinkHooked = 0;
static unsigned int gAnimBoostCount = 0;

static void lite_log(const char *msg) {
    if (!msg) return;
    unsigned long len = strlen(msg);
    if (len == 0) return;
    int fd = open("/dev/console", 1 /* O_WRONLY */, 0);
    if (fd >= 0) {
        (void)write(fd, msg, len);
        close(fd);
    }
}

static int lite_env_int(const char *name, int fallback) {
    const char *v = getenv(name);
    if (!v || !*v) return fallback;
    int sign = 1;
    if (*v == '-') { sign = -1; v++; }
    int acc = 0, any = 0;
    while (*v >= '0' && *v <= '9') {
        acc = acc * 10 + (*v - '0');
        v++;
        any = 1;
    }
    return any ? (sign * acc) : fallback;
}

static int lite_responds(void *obj, void *sel) {
    if (!obj || !sel || !gSelRespondsTo) return 0;
    return ((fn_bool1_t)objc_msgSend)(obj, gSelRespondsTo, sel) ? 1 : 0;
}

static int lite_collection_count(void *obj) {
    if (!obj || !lite_responds(obj, gSelCount)) return -1;
    return (int)((fn_uint0_t)objc_msgSend)(obj, gSelCount);
}

/* --- 1. Native iPhone 4 smooth translucency (_graphicsQuality = 10) --- */
static int lite_graphics_quality_ret(void *self, void *cmd) {
    (void)self;
    (void)cmd;
    return gTargetGraphicsQuality;
}

static int lite_adjust_graphics_quality_ret(void *self, void *cmd, int q) {
    (void)self;
    (void)cmd;
    (void)q;
    return gTargetGraphicsQuality;
}

static void lite_apply_graphics_quality_hooks(void) {
    if (gTargetGraphicsQuality != 10) return;

    void *uiDev = objc_getClass("UIDevice");
    if (uiDev) {
        void *m1 = class_getInstanceMethod(uiDev, sel_registerName("_graphicsQuality"));
        if (m1) { method_setImplementation(m1, (void *)lite_graphics_quality_ret); gGraphicsHooked = 1; }
        void *m2 = class_getInstanceMethod(uiDev, sel_registerName("_graphicsQualityIncludingMediumN41:"));
        if (m2) { method_setImplementation(m2, (void *)lite_graphics_quality_ret); gGraphicsHooked = 1; }
        void *m3 = class_getInstanceMethod(uiDev, sel_registerName("_keyboardGraphicsQuality"));
        if (m3) { method_setImplementation(m3, (void *)lite_graphics_quality_ret); gGraphicsHooked = 1; }
    }

    void *bdCls = objc_getClass("_UIBackdropView");
    if (bdCls) {
        void *m4 = class_getClassMethod(bdCls, sel_registerName("adjustGraphicsQualityForAccessibilityIfNeeded:"));
        if (m4) { method_setImplementation(m4, (void *)lite_adjust_graphics_quality_ret); gGraphicsHooked = 1; }
    }
}

/* --- 2. Global CADisplayLink frameInterval cap matching N31_MAX_FPS --- */
static void lite_dl_set_frame_interval(void *self, void *cmd, long interval) {
    if (gMinDisplayLinkDiv > 1 && interval < gMinDisplayLinkDiv) {
        interval = gMinDisplayLinkDiv;
    }
    if (gOrigDLSetFrameInt) {
        gOrigDLSetFrameInt(self, cmd, interval);
    }
}

static void *lite_dl_create(void *self, void *cmd, void *target, void *selector) {
    void *dl = gOrigDLCreate ? gOrigDLCreate(self, cmd, target, selector) : NULL;
    if (dl && gMinDisplayLinkDiv > 1 && gOrigDLSetFrameInt) {
        gOrigDLSetFrameInt(dl, sel_registerName("setFrameInterval:"), gMinDisplayLinkDiv);
    }
    return dl;
}

static void lite_install_displaylink_hooks(void) {
    if (gDisplayLinkHooked || gMinDisplayLinkDiv <= 1) return;
    void *dlCls = objc_getClass("CADisplayLink");
    if (!dlCls) return;
    gDisplayLinkHooked = 1;

    void *mSet = class_getInstanceMethod(dlCls, sel_registerName("setFrameInterval:"));
    if (mSet) {
        gOrigDLSetFrameInt = (fn_void_long_t)method_getImplementation(mSet);
        method_setImplementation(mSet, (void *)lite_dl_set_frame_interval);
    }
    void *mCreate = class_getClassMethod(dlCls, sel_registerName("displayLinkWithTarget:selector:"));
    if (mCreate) {
        gOrigDLCreate = (fn_id2_t)method_getImplementation(mCreate);
        method_setImplementation(mCreate, (void *)lite_dl_create);
    }
}

/* --- 3. Clock icon discrete FPS anti-reflow driver --- */
static long lite_find_ivar_offset(void *cls, const char *const *names) {
    fn_get_ivar_t pGetIv = (fn_get_ivar_t)dlsym((void *)-2, "class_getInstanceVariable");
    fn_ivar_offset_t pGetOff = (fn_ivar_offset_t)dlsym((void *)-2, "ivar_getOffset");
    if (!cls || !pGetIv || !pGetOff) return -1;
    for (int i = 0; names[i]; i++) {
        void *iv = pGetIv(cls, names[i]);
        if (iv) {
            long off = pGetOff(iv);
            if (off >= 4 && off < 1024) return off;
        }
    }
    return -1;
}

static void lite_probe_clock_ivars(void *cls) {
    if (gClockIvarsProbed || !cls) return;
    gClockIvarsProbed = 1;

    static const char *const kSecNames[]  = { "_seconds", "_secondHand", "_secondsHand", "_secondsLayer", NULL };
    static const char *const kMinNames[]  = { "_minutes", "_minuteHand", "_minutesHand", "_minutesLayer", NULL };
    static const char *const kHourNames[] = { "_hours", "_hourHand", "_hoursHand", "_hoursLayer", NULL };

    gOffClockSec  = lite_find_ivar_offset(cls, kSecNames);
    gOffClockMin  = lite_find_ivar_offset(cls, kMinNames);
    gOffClockHour = lite_find_ivar_offset(cls, kHourNames);

    char buf[384];
    int pos = snprintf(
        buf, sizeof(buf),
        "[N31-CLOCK] ivars: sec=%ld min=%ld hour=%ld | list=",
        gOffClockSec, gOffClockMin, gOffClockHour
    );

    fn_copy_ivars_t pCopyIv = (fn_copy_ivars_t)dlsym((void *)-2, "class_copyIvarList");
    fn_ivar_name_t pIvName  = (fn_ivar_name_t)dlsym((void *)-2, "ivar_getName");
    if (pCopyIv && pIvName) {
        unsigned int n = 0;
        void **ivs = pCopyIv(cls, &n);
        if (ivs) {
            for (unsigned int i = 0; i < n && i < 20 && pos < (int)sizeof(buf) - 24; i++) {
                const char *nm = pIvName(ivs[i]);
                if (nm) {
                    pos += snprintf(buf + pos, sizeof(buf) - (size_t)pos, "%s%s", (i > 0 ? "," : ""), nm);
                }
            }
            free(ivs);
        }
    }
    if (pos < (int)sizeof(buf) - 2) {
        buf[pos++] = '\n';
        buf[pos] = '\0';
    }
    lite_log(buf);
}

static void *lite_obj_to_layer(void *obj) {
    if (!obj) return NULL;
    static void *sLayer = NULL;
    if (!sLayer) sLayer = sel_registerName("layer");
    if (lite_responds(obj, sLayer)) {
        return ((fn_id0_t)objc_msgSend)(obj, sLayer);
    }
    return obj;
}

static void lite_register_clock_hand_layer(void *owner, void *layer) {
    if (!layer) return;
    int freeSlot = -1;
    for (int i = 0; i < MAX_CLOCK_HANDS; i++) {
        if (gClockHandLayers[i] == layer) {
            gClockHandOwner[i] = owner;
            return;
        }
        if (!gClockHandLayers[i] && freeSlot < 0) freeSlot = i;
    }
    if (freeSlot >= 0) {
        gClockHandLayers[freeSlot] = layer;
        gClockHandOwner[freeSlot]  = owner;
    }
}

static int lite_is_clock_hand_layer(void *layer) {
    if (!layer) return 0;
    for (int i = 0; i < MAX_CLOCK_HANDS; i++) {
        if (gClockHandLayers[i] == layer) return 1;
    }
    return 0;
}

static unsigned int gClockStrippedAnims = 0;

static void lite_strip_layer_anims_one(void *layer) {
    if (!layer) return;
    static void *sAnimKeys = NULL;
    static void *sRemAnims = NULL;
    if (!sAnimKeys) {
        sAnimKeys = sel_registerName("animationKeys");
        sRemAnims = sel_registerName("removeAllAnimations");
    }
    if (lite_responds(layer, sAnimKeys) && lite_responds(layer, sRemAnims)) {
        void *keys = ((fn_id0_t)objc_msgSend)(layer, sAnimKeys);
        int cnt = lite_collection_count(keys);
        if (cnt > 0) {
            ((fn_void0_t)objc_msgSend)(layer, sRemAnims);
            gClockStrippedAnims += (unsigned int)cnt;
            if (gClockStrippedAnims <= 6) {
                char b[160];
                snprintf(b, sizeof(b), "[N31-CLOCK] stripped %d native CAAnimation(s) on layer=%p (total=%u)\n",
                         cnt, layer, gClockStrippedAnims);
                lite_log(b);
            }
        }
    }
}

static void lite_strip_layer_anims(void *layer) {
    if (!layer) return;
    lite_strip_layer_anims_one(layer);
    static void *sSublayers = NULL;
    if (!sSublayers) sSublayers = sel_registerName("sublayers");
    if (lite_responds(layer, sSublayers)) {
        void *subs = ((fn_id0_t)objc_msgSend)(layer, sSublayers);
        int n = lite_collection_count(subs);
        if (n > 0 && lite_responds(subs, gSelObjAtIdx)) {
            for (int i = 0; i < n && i < 12; i++) {
                void *sub = ((fn_id_uint_t)objc_msgSend)(subs, gSelObjAtIdx, (unsigned int)i);
                if (sub) lite_strip_layer_anims_one(sub);
            }
        }
    }
}

static void lite_clock_register_view_and_hands(void *view) {
    if (!view) return;
    int found = 0, freeSlot = -1;
    for (int i = 0; i < MAX_CLOCK_VIEWS; i++) {
        if (gClockViews[i] == view) { found = 1; break; }
        if (!gClockViews[i] && freeSlot < 0) freeSlot = i;
    }
    if (!found && freeSlot >= 0) {
        gClockViews[freeSlot] = view;
    }

    if (gOffClockSec >= 4) {
        void *secLayer  = lite_obj_to_layer(*(void **)((uint8_t *)view + gOffClockSec));
        void *minLayer  = (gOffClockMin  >= 4) ? lite_obj_to_layer(*(void **)((uint8_t *)view + gOffClockMin))  : NULL;
        void *hourLayer = (gOffClockHour >= 4) ? lite_obj_to_layer(*(void **)((uint8_t *)view + gOffClockHour)) : NULL;
        if (secLayer)  { lite_register_clock_hand_layer(view, secLayer);  lite_strip_layer_anims(secLayer);  }
        if (minLayer)  { lite_register_clock_hand_layer(view, minLayer);  lite_strip_layer_anims(minLayer);  }
        if (hourLayer) { lite_register_clock_hand_layer(view, hourLayer); lite_strip_layer_anims(hourLayer); }
    }
    void *rootLayer = lite_obj_to_layer(view);
    if (rootLayer && rootLayer != view) {
        lite_strip_layer_anims(rootLayer);
    }
}

static int lite_is_homescreen_visible(void) {
    /* 1. If a foreground app covers SpringBoard, pause clock hand updates completely */
    static void *clsUIApp = NULL;
    static void *sShared  = NULL;
    static void *sFront   = NULL;
    if (!clsUIApp) {
        clsUIApp = objc_getClass("UIApplication");
        sShared  = sel_registerName("sharedApplication");
        sFront   = sel_registerName("_accessibilityFrontMostApplication");
    }
    if (clsUIApp) {
        void *app = ((fn_id0_t)objc_msgSend)(clsUIApp, sShared);
        if (app && lite_responds(app, sFront)) {
            if (((fn_id0_t)objc_msgSend)(app, sFront) != NULL) {
                return 0;
            }
        }
    }

    /* 2. If Lock Screen is up, pause clock hand updates */
    static void *clsLSM = NULL;
    static void *sSharedIf = NULL;
    static void *sIsLocked = NULL;
    if (!clsLSM) {
        clsLSM    = objc_getClass("SBLockScreenManager");
        sSharedIf = sel_registerName("sharedInstanceIfExists");
        sIsLocked = sel_registerName("isUILocked");
    }
    if (clsLSM && lite_responds(clsLSM, sSharedIf)) {
        void *lsm = ((fn_id0_t)objc_msgSend)(clsLSM, sSharedIf);
        if (lsm && lite_responds(lsm, sIsLocked) && ((fn_bool0_t)objc_msgSend)(lsm, sIsLocked)) {
            return 0;
        }
    }
    return 1;
}

static void lite_set_layer_rot_z(void *layer, double radians) {
    if (!layer || !gKeyRotZ) return;
    static void *sSetValKP = NULL;
    static void *sNumDbl   = NULL;
    static void *clsNSNum  = NULL;
    if (!sSetValKP) {
        sSetValKP = sel_registerName("setValue:forKeyPath:");
        sNumDbl   = sel_registerName("numberWithDouble:");
        clsNSNum  = objc_getClass("NSNumber");
    }
    if (!clsNSNum || !lite_responds(layer, sSetValKP)) return;

    lite_strip_layer_anims(layer);
    void *num = ((fn_id_dbl_t)objc_msgSend)(clsNSNum, sNumDbl, radians);
    if (num) {
        ((fn_void2_t)objc_msgSend)(layer, sSetValKP, num, gKeyRotZ);
    }
}

static void lite_clock_ensure_rot_key(void) {
    if (gKeyRotZ) return;
    void *clsStr = objc_getClass("NSString");
    if (!clsStr) return;
    void *s = ((fn_id_cstr_t)objc_msgSend)(clsStr, sel_registerName("stringWithUTF8String:"), "transform.rotation.z");
    if (s) {
        gKeyRotZ = ((fn_id0_t)objc_msgSend)(s, sel_registerName("retain"));
    }
}

static void lite_clock_update_view(void *view, int forceMinHour) {
    if (!view) return;
    lite_clock_register_view_and_hands(view);

    static void *sWindow   = NULL;
    static void *sIsHidden = NULL;
    if (!sWindow) {
        sWindow   = sel_registerName("window");
        sIsHidden = sel_registerName("isHidden");
    }
    if (!forceMinHour) {
        if (lite_responds(view, sWindow) && !((fn_id0_t)objc_msgSend)(view, sWindow)) return;
        if (lite_responds(view, sIsHidden) && ((fn_bool0_t)objc_msgSend)(view, sIsHidden)) return;
    }

    struct lite_timeval tv;
    if (gettimeofday(&tv, NULL) != 0) return;
    long sec_epoch = tv.tv_sec;
    struct lite_tm tm_buf;
    memset(&tm_buf, 0, sizeof(tm_buf));
    if (!gFnLocaltimeR || !gFnLocaltimeR(&sec_epoch, &tm_buf)) return;

    if (gOffClockSec >= 4) {
        lite_clock_ensure_rot_key();
        void *clsTx = objc_getClass("CATransaction");
        if (!clsTx || !gKeyRotZ) return;

        void *secObj  = *(void **)((uint8_t *)view + gOffClockSec);
        void *minObj  = (gOffClockMin  >= 4) ? *(void **)((uint8_t *)view + gOffClockMin)  : NULL;
        void *hourObj = (gOffClockHour >= 4) ? *(void **)((uint8_t *)view + gOffClockHour) : NULL;

        void *secLayer  = lite_obj_to_layer(secObj);
        void *minLayer  = lite_obj_to_layer(minObj);
        void *hourLayer = lite_obj_to_layer(hourObj);

        double frac_sec = (double)tm_buf.tm_sec + (double)tv.tv_usec / 1000000.0;
        int eff_fps = (gClockFPS > 0) ? gClockFPS : 1;
        double q_sec = (double)((int)(frac_sec * (double)eff_fps)) / (double)eff_fps;
        const double kTwoPi = 6.28318530717958647692;
        double sec_rad  = (q_sec / 60.0) * kTwoPi;
        double min_rad  = (((double)tm_buf.tm_min + q_sec / 60.0) / 60.0) * kTwoPi;
        double hour_rad = (((double)(tm_buf.tm_hour % 12) + ((double)tm_buf.tm_min + q_sec / 60.0) / 60.0) / 12.0) * kTwoPi;

        ((fn_void0_t)objc_msgSend)(clsTx, sel_registerName("begin"));
        ((fn_void_bool_t)objc_msgSend)(clsTx, sel_registerName("setDisableActions:"), 1);

        if (secLayer) {
            lite_set_layer_rot_z(secLayer, sec_rad);
        }
        if (forceMinHour || tm_buf.tm_sec != gLastMinHourSec) {
            gLastMinHourSec = tm_buf.tm_sec;
            if (minLayer)  lite_set_layer_rot_z(minLayer, min_rad);
            if (hourLayer) lite_set_layer_rot_z(hourLayer, hour_rad);
        }

        ((fn_void0_t)objc_msgSend)(clsTx, sel_registerName("commit"));

        if (secLayer) {
            gClockTickCnt++;
            if (gClockTickCnt == 1) {
                const char *secCls = secObj ? class_getName(object_getClass(secObj)) : "nil";
                char b[160];
                snprintf(b, sizeof(b), "[N31-CLOCK] first %d FPS tick applied (secObj=%s time=%02d:%02d:%02d)\n",
                         gClockFPS, secCls ? secCls : "?", tm_buf.tm_hour, tm_buf.tm_min, tm_buf.tm_sec);
                lite_log(b);
            }
        }
    } else if (gOrigClockUpdateUnan && (forceMinHour || tm_buf.tm_sec != gLastFallbackSec)) {
        gLastFallbackSec = tm_buf.tm_sec;
        void *clsDC = objc_getClass("NSDateComponents");
        if (clsDC) {
            void *c = ((fn_id0_t)objc_msgSend)(((fn_id0_t)objc_msgSend)(clsDC, sel_registerName("alloc")), sel_registerName("init"));
            if (c) {
                ((fn_void_int_t)objc_msgSend)(c, sel_registerName("setHour:"), tm_buf.tm_hour);
                ((fn_void_int_t)objc_msgSend)(c, sel_registerName("setMinute:"), tm_buf.tm_min);
                ((fn_void_int_t)objc_msgSend)(c, sel_registerName("setSecond:"), tm_buf.tm_sec);
                gOrigClockUpdateUnan(view, sel_registerName("_updateUnanimatedWithComponents:"), c);
                ((fn_void0_t)objc_msgSend)(c, sel_registerName("release"));
            }
        }
    }
}

static void lite_clock_on_tick(void *self, void *cmd, void *timer) {
    (void)self;
    (void)cmd;
    (void)timer;

    int anyViews = 0;
    for (int i = 0; i < MAX_CLOCK_VIEWS; i++) {
        if (gClockViews[i]) { anyViews = 1; break; }
    }
    if (!anyViews) return;

    if (!lite_is_homescreen_visible()) {
        gClockWasPausedByApp = 1;
        return;
    }

    int resumed = gClockWasPausedByApp;
    gClockWasPausedByApp = 0;
    if (resumed) {
        char b[144];
        snprintf(b, sizeof(b), "[N31-CLOCK] resumed %d FPS stepping on Home Screen (blocked=%u stripped=%u)\n",
                 gClockFPS, gClockBlockedAnims, gClockStrippedAnims);
        lite_log(b);
    }

    for (int i = 0; i < MAX_CLOCK_VIEWS; i++) {
        if (gClockViews[i]) {
            lite_clock_update_view(gClockViews[i], resumed ? 1 : 0);
        }
    }
}

static void lite_clock_ensure_timer(void) {
    if (gClockFPS <= 0 || gClockFPS >= 60) return;
    if (gClockTimer) return;

    if (!gClockTarget) {
        void *clsObj = objc_getClass("NSObject");
        if (!clsObj) return;
        void *cls = objc_getClass("LiteClockTicker");
        if (!cls) {
            cls = objc_allocateClassPair(clsObj, "LiteClockTicker", 0);
            if (!cls) return;
            class_addMethod(cls, sel_registerName("onClockTick:"), (void *)lite_clock_on_tick, "v@:@");
            objc_registerClassPair(cls);
        }
        gClockTarget = ((fn_id0_t)objc_msgSend)(((fn_id0_t)objc_msgSend)(cls, sel_registerName("alloc")), sel_registerName("init"));
        if (!gClockTarget) return;
    }

    void *clsTimer = objc_getClass("NSTimer");
    if (!clsTimer) return;
    double interval = 1.0 / (double)gClockFPS;
    /* Scheduled on NSDefaultRunLoopMode so touch scrolling automatically yields */
    gClockTimer = ((fn_sched_timer_t)objc_msgSend)(
        clsTimer,
        sel_registerName("scheduledTimerWithTimeInterval:target:selector:userInfo:repeats:"),
        interval, gClockTarget, sel_registerName("onClockTick:"), NULL, (signed char)1
    );
}

static void lite_clock_set_anim(void *self, void *cmd, signed char anim) {
    if (gClockFPS >= 60) {
        if (gOrigClockSetAnim) gOrigClockSetAnim(self, cmd, anim);
        return;
    }

    lite_clock_register_view_and_hands(self);
    /* Always force stock continuous animation OFF */
    if (gOrigClockSetAnim) {
        gOrigClockSetAnim(self, cmd, 0);
    }
    lite_clock_register_view_and_hands(self);
    lite_clock_update_view(self, 1);
    if (gClockFPS > 0) {
        lite_clock_ensure_timer();
    }
}

static void lite_clock_timer_fired(void *self, void *cmd, void *comps, unsigned int flags) {
    lite_clock_register_view_and_hands(self);
    if (gOrigClockTimerFired) {
        gOrigClockTimerFired(self, cmd, comps, flags);
    }
    if (gClockFPS < 60) {
        lite_clock_update_view(self, 1);
        if (gClockFPS > 0) lite_clock_ensure_timer();
    }
}

static void lite_clock_update_unan(void *self, void *cmd, void *comps) {
    lite_clock_register_view_and_hands(self);
    if (gOrigClockUpdateUnan) {
        gOrigClockUpdateUnan(self, cmd, comps);
    }
    if (gClockFPS < 60) {
        lite_clock_register_view_and_hands(self);
        if (gClockFPS > 0) lite_clock_ensure_timer();
    }
}

static void lite_clock_update_state(void *self, void *cmd) {
    lite_clock_register_view_and_hands(self);
    if (gOrigClockUpdateState) {
        gOrigClockUpdateState(self, cmd);
    }
    if (gClockFPS < 60) {
        lite_clock_register_view_and_hands(self);
        if (gClockFPS > 0) lite_clock_ensure_timer();
    }
}

static void lite_clock_did_move_win(void *self, void *cmd) {
    if (gOrigClockDidMoveWin) {
        gOrigClockDidMoveWin(self, cmd);
    }
    if (gClockFPS < 60) {
        lite_clock_register_view_and_hands(self);
        lite_clock_update_view(self, 1);
        if (gClockFPS > 0) lite_clock_ensure_timer();
    }
}

static void lite_clock_set_paused(void *self, void *cmd, signed char paused) {
    lite_clock_register_view_and_hands(self);
    if (gOrigClockSetPaused) {
        gOrigClockSetPaused(self, cmd, paused);
    }
    if (gClockFPS < 60) {
        lite_clock_register_view_and_hands(self);
        if (!paused) {
            lite_clock_update_view(self, 1);
            if (gClockFPS > 0) lite_clock_ensure_timer();
        }
    }
}

static void lite_clock_dealloc(void *self, void *cmd) {
    for (int i = 0; i < MAX_CLOCK_VIEWS; i++) {
        if (gClockViews[i] == self) gClockViews[i] = NULL;
    }
    for (int i = 0; i < MAX_CLOCK_HANDS; i++) {
        if (gClockHandOwner[i] == self) {
            gClockHandLayers[i] = NULL;
            gClockHandOwner[i]  = NULL;
        }
    }
    if (gOrigClockDealloc) {
        gOrigClockDealloc(self, cmd);
    }
}

static void lite_install_clock_hooks(void) {
    if (gClockHooksInstalled || gClockFPS >= 60) return;
    void *clkCls = objc_getClass("SBClockApplicationIconImageView");
    if (!clkCls) return;

    gClockHooksInstalled = 1;
    lite_probe_clock_ivars(clkCls);

    void *mSet = class_getInstanceMethod(clkCls, sel_registerName("_setAnimating:"));
    if (mSet) {
        void *cur = method_getImplementation(mSet);
        if (cur != (void *)lite_clock_set_anim) {
            gOrigClockSetAnim = (fn_void_bool_t)cur;
            method_setImplementation(mSet, (void *)lite_clock_set_anim);
        }
    }

    void *mUnan = class_getInstanceMethod(clkCls, sel_registerName("_updateUnanimatedWithComponents:"));
    if (mUnan) {
        void *cur = method_getImplementation(mUnan);
        if (cur != (void *)lite_clock_update_unan) {
            gOrigClockUpdateUnan = (fn_void1_t)cur;
            method_setImplementation(mUnan, (void *)lite_clock_update_unan);
        }
    }

    void *mFire = class_getInstanceMethod(clkCls, sel_registerName("_timerFiredWithComponents:flags:"));
    if (mFire) {
        void *cur = method_getImplementation(mFire);
        if (cur != (void *)lite_clock_timer_fired) {
            gOrigClockTimerFired = (fn_clock_timer_t)cur;
            method_setImplementation(mFire, (void *)lite_clock_timer_fired);
        }
    }

    void *mState = class_getInstanceMethod(clkCls, sel_registerName("updateAnimatingState"));
    if (mState) {
        void *cur = method_getImplementation(mState);
        if (cur != (void *)lite_clock_update_state) {
            gOrigClockUpdateState = (fn_void0_t)cur;
            method_setImplementation(mState, (void *)lite_clock_update_state);
        }
    }

    void *mWin = class_getInstanceMethod(clkCls, sel_registerName("didMoveToWindow"));
    if (mWin) {
        void *cur = method_getImplementation(mWin);
        if (cur != (void *)lite_clock_did_move_win) {
            gOrigClockDidMoveWin = (fn_void0_t)cur;
            method_setImplementation(mWin, (void *)lite_clock_did_move_win);
        }
    }

    void *mPause = class_getInstanceMethod(clkCls, sel_registerName("setPaused:"));
    if (mPause) {
        void *cur = method_getImplementation(mPause);
        if (cur != (void *)lite_clock_set_paused) {
            gOrigClockSetPaused = (fn_void_bool_t)cur;
            method_setImplementation(mPause, (void *)lite_clock_set_paused);
        }
    }

    void *mDealloc = class_getInstanceMethod(clkCls, sel_registerName("dealloc"));
    if (mDealloc) {
        void *cur = method_getImplementation(mDealloc);
        if (cur != (void *)lite_clock_dealloc) {
            gOrigClockDealloc = (fn_void0_t)cur;
            method_setImplementation(mDealloc, (void *)lite_clock_dealloc);
        }
    }

    char buf[200];
    snprintf(
        buf, sizeof(buf),
        "[N31-CLOCK] installed %d FPS anti-reflow hooks (setAnim=%d unan=%d fire=%d state=%d win=%d pause=%d)\n",
        gClockFPS, gOrigClockSetAnim != NULL, gOrigClockUpdateUnan != NULL,
        gOrigClockTimerFired != NULL, gOrigClockUpdateState != NULL,
        gOrigClockDidMoveWin != NULL, gOrigClockSetPaused != NULL
    );
    lite_log(buf);
}


static void *lite_app_init(void *self, void *cmd) {
    void *res = gOrigAppInit ? gOrigAppInit(self, cmd) : self;
    /* Run strictly after libn31ui's n31_ui_setup_once() */
    lite_apply_graphics_quality_hooks();
    lite_install_displaylink_hooks();
    lite_install_clock_hooks();
    return res;
}

/* --- 4. Safe offline XPC spin silencers --- */
static signed char lite_return_no(void *self, void *cmd) {
    (void)self;
    (void)cmd;
    return 0;
}

static void lite_noop_void0(void *self, void *cmd) {
    (void)self;
    (void)cmd;
}


/* --- 6. CALayer addAnimation:forKey: (blocks clock hand reflow + accelerates UI transitions) --- */
static void lite_addAnimation_forKey(void *self, void *cmd, void *anim, void *key) {
    /* Strictly block native 60 Hz continuous CAAnimations on tracked clock hand layers */
    if (gClockFPS < 60 && lite_is_clock_hand_layer(self)) {
        gClockBlockedAnims++;
        if (gClockBlockedAnims <= 4) {
            const char *ks = (key && gSelUTF8 && lite_responds(key, gSelUTF8))
                ? ((fn_cstr0_t)objc_msgSend)(key, gSelUTF8)
                : "?";
            char b[160];
            snprintf(b, sizeof(b), "[N31-CLOCK] blocked native CAAnimation #%u on hand layer=%p key=%s\n",
                     gClockBlockedAnims, self, ks ? ks : "?");
            lite_log(b);
        }
        return;
    }

    if (anim && gCAAnimCls && gAnimSpeed > 1.05f) {
        if (((fn_bool1_t)objc_msgSend)(anim, gSelIsKindOfClass, gCAAnimCls)) {
            float spd = ((fn_float0_t)objc_msgSend)(anim, gSelSpeed);
            float rep = ((fn_float0_t)objc_msgSend)(anim, gSelRepeatCount);
            if (spd > 0.99f && spd < 1.01f && rep == 0.0f) {
                double dur = ((fn_double0_t)objc_msgSend)(anim, gSelDuration);
                if (dur > 0.12 && dur <= 2.5) {
                    ((fn_set_float_t)objc_msgSend)(anim, gSelSetSpeed, gAnimSpeed);
                    gAnimBoostCount++;
                    if (gAnimBoostCount == 1) {
                        char b[96];
                        snprintf(b, sizeof(b), "[N31-SBPERF] first transition animation accelerated (%.1fx)\n", (double)gAnimSpeed);
                        lite_log(b);
                    }
                }
            }
        }
    }
    if (gOrigAddAnimation) {
        gOrigAddAnimation(self, cmd, anim, key);
    }
}

static void lite_noop_addMotionEffect(void *self, void *cmd, void *effect) {
    (void)self;
    (void)cmd;
    (void)effect;
}

__attribute__((constructor))
static void n31_sb_perf_init(void) {
    gTargetGraphicsQuality = lite_env_int("N31_GRAPHICS_QUALITY", 10);
    gMaxFPS = lite_env_int("N31_MAX_FPS", 30);
    if (gMaxFPS <= 0 || gMaxFPS >= 60) {
        gMaxFPS = 60;
        gMinDisplayLinkDiv = 1;
    } else {
        gMinDisplayLinkDiv = (long)((60 + gMaxFPS - 1) / gMaxFPS);
        if (gMinDisplayLinkDiv < 1) gMinDisplayLinkDiv = 1;
    }

    gClockFPS = lite_env_int("N31_CLOCK_FPS", 15);
    if (gClockFPS < 0) gClockFPS = 0;
    if (gClockFPS > gMaxFPS) gClockFPS = gMaxFPS;

    int spd_x10 = lite_env_int("N31_ANIM_SPEED_X10", 10);
    if (spd_x10 < 10) spd_x10 = 10;
    if (spd_x10 > 60) spd_x10 = 60;
    gAnimSpeed = (float)spd_x10 / 10.0f;

    gFnLocaltimeR = (fn_localtime_r_t)dlsym((void *)-2, "localtime_r");

    gCAAnimCls        = objc_getClass("CAAnimation");
    gSelIsKindOfClass = sel_registerName("isKindOfClass:");
    gSelRespondsTo    = sel_registerName("respondsToSelector:");
    gSelSpeed         = sel_registerName("speed");
    gSelSetSpeed      = sel_registerName("setSpeed:");
    gSelDuration      = sel_registerName("duration");
    gSelRepeatCount   = sel_registerName("repeatCount");
    gSelCount         = sel_registerName("count");
    gSelObjAtIdx      = sel_registerName("objectAtIndex:");
    gSelUTF8          = sel_registerName("UTF8String");

    lite_apply_graphics_quality_hooks();
    lite_install_displaylink_hooks();

    void *uiAppCls = objc_getClass("UIApplication");
    if (uiAppCls) {
        void *mInit = class_getInstanceMethod(uiAppCls, sel_registerName("init"));
        if (mInit) {
            gOrigAppInit = (fn_id0_t)method_getImplementation(mInit);
            method_setImplementation(mInit, (void *)lite_app_init);
        }
    }

    void *caLayerCls = objc_getClass("CALayer");
    int hookedAnim = 0;
    if (caLayerCls) {
        void *m = class_getInstanceMethod(caLayerCls, sel_registerName("addAnimation:forKey:"));
        if (m) {
            gOrigAddAnimation = (fn_add_anim_t)method_getImplementation(m);
            method_setImplementation(m, (void *)lite_addAnimation_forKey);
            hookedAnim = 1;
        }
    }

    void *uiViewCls = objc_getClass("UIView");
    int hookedMotion = 0;
    if (uiViewCls) {
        void *m = class_getInstanceMethod(uiViewCls, sel_registerName("addMotionEffect:"));
        if (m) {
            method_setImplementation(m, (void *)lite_noop_addMotionEffect);
            hookedMotion = 1;
        }
    }

    int hookedOffline = 0;
    void *kvsCls = objc_getClass("NSUbiquitousKeyValueStore");
    if (kvsCls) {
        void *ms = class_getInstanceMethod(kvsCls, sel_registerName("synchronize"));
        if (ms) { method_setImplementation(ms, (void *)lite_return_no); hookedOffline++; }
    }
    void *geoCls = objc_getClass("GEOCountryConfiguration");
    if (geoCls) {
        void *mg = class_getInstanceMethod(geoCls, sel_registerName("updateProvidersForCurrentCountry"));
        if (mg) { method_setImplementation(mg, (void *)lite_noop_void0); hookedOffline++; }
        void *mc = class_getInstanceMethod(geoCls, sel_registerName("updateCountryConfiguration:"));
        if (mc) { method_setImplementation(mc, (void *)lite_noop_void0); hookedOffline++; }
    }

    char buf[224];
    snprintf(
        buf, sizeof(buf),
        "[N31-SBPERF] loaded: gq=%d(hook=%d) maxfps=%d(dlDiv=%ld,dlHook=%d) clock=%dfps anim=%d(%.1fx) motion=%d offline=%d\n",
        gTargetGraphicsQuality, gGraphicsHooked, gMaxFPS, gMinDisplayLinkDiv, gDisplayLinkHooked,
        gClockFPS, hookedAnim, (double)gAnimSpeed, hookedMotion, hookedOffline
    );
    lite_log(buf);
}
