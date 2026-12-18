/* ng_orient.c — libn31bb.dylib, loaded into backboardd (kernel boot-arg n31_bbinj=1,
 * patches/0016) and tccd (patches/0023, tccnosync below).  It serves device orientation the way watchOS 2 expects it from
 * CoreMotion, without locationd.  Kept apart from libn31ui (caprobe + ng_route): loading
 * that whole shim into backboardd cost the boot its watch face (nightG, 2026-12-11).
 * Every symbol comes from dlsym; nothing here links libc. */
#include <stddef.h>
extern void *dlsym(void *, const char *);
extern void *dlopen(const char *, int);
#define RTLD_DEFAULT ((void *)-2)
#define RTLD_NOW 2
#define RS(var, name) var = (__typeof__(var))dlsym(RTLD_DEFAULT, name)
typedef void *id; typedef void *SEL; typedef void *Class; typedef void (*IMP)(void);
static int (*p_open)(const char *, int, ...);
static long (*p_write)(int, const void *, unsigned long);
static id (*p_msg)(void);
static Class (*p_getClass)(const char *);
static SEL (*p_sel)(const char *);
static IMP (*p_replace)(Class, SEL, IMP, const char *);
static void (*p_free)(void *);
static void *(*p_malloc)(unsigned long);
static void (*p_dispatch_async_f)(void *, void *, void (*)(void *));
static void *p_main_q;
#define MSG(ret, ...) ((ret(*)(__VA_ARGS__))p_msg)
#define SELR(n) p_sel(n)
static int g_con = -1;
static char g_lb[256]; static int g_ln;
static void lb_s(const char *s) { while (s && *s && g_ln < (int)sizeof g_lb - 2) g_lb[g_ln++] = *s++; }
static void lb_d(long v) {
    char t[24]; int i = 0; unsigned long u = v < 0 ? (unsigned long)-v : (unsigned long)v;
    if (v < 0) lb_s("-");
    do { t[i++] = (char)('0' + u % 10); u /= 10; } while (u && i < 23);
    while (i) { char c[2] = { t[--i], 0 }; lb_s(c); }
}
static void lb_x(unsigned long v) {
    char t[12]; int i = 0; lb_s("0x");
    do { t[i++] = "0123456789abcdef"[v & 15]; v >>= 4; } while (v && i < 11);
    while (i) { char c[2] = { t[--i], 0 }; lb_s(c); }
}
static void lb_flush(void) { g_lb[g_ln++] = '\n'; if (g_con >= 0 && p_write) p_write(g_con, g_lb, (unsigned long)g_ln); g_ln = 0; }
static void lg(const char *a) { g_ln = 0; lb_s("[NGLR] "); lb_s(a); lb_flush(); }
static void avc_lg(const char *a, long v) { g_ln = 0; lb_s(a); lb_s(" "); lb_d(v); lb_flush(); }
static int has_sub(const char *h, const char *n) {
    for (; h && *h; h++) { const char *a = h, *b = n; while (*a && *b && *a == *b) { a++; b++; } if (!*b) return 1; }
    return 0;
}

/* Device orientation without locationd.
 * watchOS 2 backboardd gets orientation from CoreMotion: -[BKOrientationManager
 * _queue_setOrientationEventsEnabled:] calls -[CMDeviceOrientationManager
 * startDeviceOrientationUpdatesToQueue:mainQueue withHandler:], the handler passes a
 * CMDeviceOrientation to _queue_updateDeviceOrientationFromCoreMotion:, which reads
 * -orientation (backboardd 13V604 0x35c39 / 0x3620d).  CoreMotion answers through
 * locationd, which is not running.  Here the same three CMDeviceOrientationManager
 * methods are served in-process by Apple's own estimator: CoreMotion 13V604 holds the
 * class CLOrientationNotifier uses (new(0x290); ctor 0x2575ef90(this, devtype, b29, b28);
 * feed 0x2575f590(this, &sample.x, &sample); read 0x25761e84(this, &orientation,
 * &timestamp) -> 1 on change; sample = { double t; float x, y, z } in g).  devtype comes
 * from the same platform query and table CLOrientationNotifier::startDetection uses
 * (0x256ee49c, 0x256eeb54, tbb at 0x2575e472); its rate is 25 Hz for devtype != 0,
 * else 10 Hz, decimation 1 (no Apple preferences set).  The rate goes to the
 * accelerometer the way backboardd already sets it: _queue_setUpdateInterval: ->
 * HID "ReportInterval".  Samples come from -[BKAccelerometerInterface handleEvent:],
 * which backboardd calls with every accelerometer IOHIDEvent.  No algorithm is
 * reimplemented; addresses are checked against the method backboardd already calls. */
#define CM_ANCHOR 0x25751efdUL                   /* -[CMDeviceOrientationManager deviceOrientationBlocking] */
static unsigned long g_cm_slide;
static void *g_est;
static void (*g_est_feed)(void *, const float *, const void *);
static int (*g_est_read)(void *, int *, double *);
static void *g_or_block;                           /* handler block, copied */
static volatile int g_or_on, g_or_last;
static id g_bkom;
static double g_or_prev_iv = -1.0, g_or_iv;
static IMP g_bkom_ena_orig, g_acc_he_orig;
static unsigned (*p_ev_type)(void *);
static float (*p_ev_float)(void *, unsigned);   /* IOHIDFloat is float on ILP32 */
static unsigned long long (*p_ev_ts)(void *);
static unsigned long long (*p_abs_time)(void);
static double g_tick_s;
static void *(*p_block_copy)(const void *);
static int g_or_logs;
struct or_sample { double t; float x, y, z; };
static double u64d(unsigned long long v) { return (double)(unsigned)(v >> 32) * 4294967296.0 + (double)(unsigned)v; }  /* no __floatundidf */

static id or_make(int o, double t) {
    Class c = p_getClass("CMDeviceOrientation");
    if (!c) return NULL;
    id x = MSG(id, Class, SEL)(c, SELR("alloc"));
    return MSG(id, id, SEL, int, double)(x, SELR("initWithOrientation:andTimestamp:"), o, t);
}
struct or_post { int o; double t; };
static void or_deliver(void *ctx) {                /* main queue, as backboardd asked */
    struct or_post *pp = ctx;
    void *blk = g_or_block;
    if (g_or_on && blk) {
        id d = or_make(pp->o, pp->t);
        if (d) { ((void (*)(void *, id))(((void **)blk)[3]))(blk, d); MSG(void, id, SEL)(d, SELR("release")); }
    }
    p_free(pp);
}
static void hook_acc_he(id self, SEL cmd, void *ev) {
    ((void (*)(id, SEL, void *))g_acc_he_orig)(self, cmd, ev);
    if (!g_or_on || !g_est || !ev || p_ev_type(ev) != 13 /* kIOHIDEventTypeAccelerometer */) return;
    struct or_sample s;
    s.t = u64d(p_ev_ts(ev)) * g_tick_s;
    s.x = (float)p_ev_float(ev, 13u << 16); s.y = (float)p_ev_float(ev, (13u << 16) | 1); s.z = (float)p_ev_float(ev, (13u << 16) | 2);
    g_est_feed(g_est, &s.x, &s);
    int o = 0; double t = 0;
    if (g_est_read(g_est, &o, &t) == 1) {
        g_or_last = o;
        if (g_or_logs++ < 60) { g_ln = 0; lb_s("[NGLR] orient: estimator -> "); lb_d(o); lb_s(" g=("); lb_d((long)(s.x * 1000)); lb_s(","); lb_d((long)(s.y * 1000)); lb_s(","); lb_d((long)(s.z * 1000)); lb_s(") mg"); lb_flush(); }
        struct or_post *pp = p_malloc(sizeof *pp);
        if (pp) { pp->o = o; pp->t = t; p_dispatch_async_f(p_main_q, pp, or_deliver); }
    }
}
static void or_set_rate(double iv) {
    if (g_bkom) MSG(void, id, SEL, double)(g_bkom, SELR("_queue_setUpdateInterval:"), iv);
}
static void hook_cm_start(id self, SEL cmd, id queue, void *block) {
    g_or_block = block ? p_block_copy(block) : NULL;
    g_or_on = 1;
    if (g_bkom) {
        g_or_prev_iv = MSG(double, id, SEL)(g_bkom, SELR("n31_updateIntervalNoSync"));
        or_set_rate(g_or_iv);
    }
    g_ln = 0; lb_s("[NGLR] orient: start, interval "); lb_d((long)(g_or_iv * 1000)); lb_s(" ms (was "); lb_d((long)(g_or_prev_iv * 1000)); lb_s(")"); lb_flush();
}
static void hook_cm_stop(id self, SEL cmd) {
    g_or_on = 0;
    if (g_bkom && g_or_prev_iv >= 0) or_set_rate(g_or_prev_iv);
    lg("orient: stop");
}
static id hook_cm_blocking(id self, SEL cmd) {
    id d = or_make(g_or_last, u64d(p_abs_time()) * g_tick_s);
    return d ? MSG(id, id, SEL)(d, SELR("autorelease")) : NULL;
}
static void hook_bkom_ena(id self, SEL cmd, signed char on) {
    g_bkom = self;
    ((void (*)(id, SEL, signed char))g_bkom_ena_orig)(self, cmd, on);
}
static long g_bkom_iv_off = -1;
static double hook_bkom_iv_nosync(id self, SEL cmd) { return g_bkom_iv_off >= 0 ? *(double *)((char *)self + g_bkom_iv_off) : -1.0; }
static void install_orient(void) {
    void *cm = dlopen("/System/Library/Frameworks/CoreMotion.framework/CoreMotion", RTLD_NOW);
    IMP (*p_getimp)(Class, SEL); long (*p_ivoff)(void *);
    void *(*p_class_ivars)(Class, unsigned *); const char *(*p_ivname)(void *);
    RS(p_getimp, "class_getMethodImplementation"); RS(p_class_ivars, "class_copyIvarList"); RS(p_ivname, "ivar_getName"); RS(p_ivoff, "ivar_getOffset");
    RS(p_ev_type, "IOHIDEventGetType"); RS(p_ev_float, "IOHIDEventGetFloatValue"); RS(p_ev_ts, "IOHIDEventGetTimeStamp");
    RS(p_abs_time, "mach_absolute_time"); RS(p_block_copy, "_Block_copy");
    int (*p_tb)(unsigned *); RS(p_tb, "mach_timebase_info");
    Class cmm = p_getClass("CMDeviceOrientationManager"), bkom = p_getClass("BKOrientationManager"), acc = p_getClass("BKAccelerometerInterface");
    if (!cm || !cmm || !bkom || !acc || !p_getimp || !p_ev_type || !p_ev_float || !p_ev_ts || !p_abs_time || !p_block_copy || !p_tb || !p_dispatch_async_f || !p_main_q) {
        lg("orient: a class or symbol is missing; NOT installed"); return;
    }
    unsigned tb[2]; p_tb(tb); g_tick_s = (double)tb[0] / (double)tb[1] / 1e9;
    unsigned long imp = (unsigned long)p_getimp(cmm, SELR("deviceOrientationBlocking"));
    g_cm_slide = imp - CM_ANCHOR;
    const unsigned short *feed = (const unsigned short *)(0x2575f590UL + g_cm_slide);
    const unsigned short *rd = (const unsigned short *)(0x25761e84UL + g_cm_slide);
    const unsigned short *ct = (const unsigned short *)(0x2575ef90UL + g_cm_slide);
    if (feed[0] != 0xb5f0 || rd[0] != 0xb5f0 || (ct[0] & 0xff00) != 0xb500) {
        g_ln = 0; lb_s("[NGLR] orient: CoreMotion prologue mismatch, slide "); lb_x(g_cm_slide); lb_s("; NOT installed"); lb_flush(); return;
    }
    void *(*plat)(void) = (void *(*)(void))((0x256ee49cUL + g_cm_slide) | 1);
    int (*devid)(void *) = (int (*)(void *))((0x256eeb54UL + g_cm_slide) | 1);
    int id_ = devid(plat());
    /* CLOrientationNotifier::startDetection tbb, id - 12 for 12..73 (13V604) */
    static const unsigned char tbl[62] = {
        1,1,1,0,0,0,1,1,0,0,0,0,0,0,1,1,1,4,4,4,0,0,0,0,0,2,2,2,4,4,4,4,4,4,4,4,4,0,0,0,0,0,0,0,0,0,0,2,2,4,4,5,5,5,5,0,0,0,0,0,3,3 };
    int dt = (id_ >= 12 && id_ <= 73) ? tbl[id_ - 12] : 0;
    g_or_iv = 1.0 / (dt ? 25.0 : 10.0);
    void (*ctor)(void *, int, int, int) = (void (*)(void *, int, int, int))((0x2575ef90UL + g_cm_slide) | 1);
    void *(*p_new)(unsigned long); RS(p_new, "_Znwm");
    g_est = p_new ? p_new(0x290) : NULL;
    if (!g_est) { lg("orient: operator new missing; NOT installed"); return; }
    ctor(g_est, dt, 0, 0);
    g_est_feed = (void (*)(void *, const float *, const void *))((0x2575f590UL + g_cm_slide) | 1);
    g_est_read = (int (*)(void *, int *, double *))((0x25761e84UL + g_cm_slide) | 1);
    if (p_class_ivars && p_ivname && p_ivoff) {
        unsigned n = 0; void **iv = p_class_ivars(bkom, &n);
        for (unsigned i = 0; iv && i < n; i++) if (has_sub(p_ivname(iv[i]), "pdateInterval")) g_bkom_iv_off = p_ivoff(iv[i]);
        if (iv) p_free(iv);
    }
    p_replace(bkom, SELR("n31_updateIntervalNoSync"), (IMP)hook_bkom_iv_nosync, "d8@0:4");
    g_bkom_ena_orig = p_replace(bkom, SELR("_queue_setOrientationEventsEnabled:"), (IMP)hook_bkom_ena, "v12@0:4c8");
    g_acc_he_orig = p_replace(acc, SELR("handleEvent:"), (IMP)hook_acc_he, "v12@0:4^v8");
    p_replace(cmm, SELR("startDeviceOrientationUpdatesToQueue:withHandler:"), (IMP)hook_cm_start, "v16@0:4@8@?12");
    p_replace(cmm, SELR("stopDeviceOrientationUpdates"), (IMP)hook_cm_stop, "v8@0:4");
    p_replace(cmm, SELR("deviceOrientationBlocking"), (IMP)hook_cm_blocking, "@8@0:4");
    g_ln = 0; lb_s("[NGLR] orient installed: CoreMotion slide "); lb_x(g_cm_slide); lb_s(" device id "); lb_d(id_);
    lb_s(" devtype "); lb_d(dt); lb_s(" rate "); lb_d((long)(1.0 / g_or_iv)); lb_s(" Hz, interval ivar @"); lb_d(g_bkom_iv_off);
    lb_s(" hooks "); lb_d(g_bkom_ena_orig != NULL); lb_d(g_acc_he_orig != NULL); lb_flush();
}

/* tccd without a companion (D-015, F-026).  A watch's tccd syncs permission records with the
 * paired iPhone through CompanionSync/IDS; a standalone nano has no iPhone and identityservicesd
 * and nanoregistryd are parked, so tccd, launchd and the asking client spin (ci7-ci9: a third of
 * the CPU each, boot never done).  Answer the way tccd itself does when "syncing is not enabled
 * (probably not paired ...)": never start the sync store, report syncing off.  Lookups in the
 * local TCC.db are untouched.  Kernel patch 0023 loads this library into tccd. */
static unsigned g_tns_n[4];
static void tns_log(const char *what, int i) {
    if (++g_tns_n[i] <= 3) { g_ln = 0; lb_s("[NGLR] tccnosync "); lb_s(what); lb_s(" #"); lb_d(g_tns_n[i]); lb_flush(); }
}
static void hook_tns_begin(id self, SEL cmd) { (void)self; (void)cmd; tns_log("_beginSyncInitialization skipped", 0); }
static void hook_tns_enable(id self, SEL cmd) { (void)self; (void)cmd; tns_log("enableSyncing skipped", 1); }
static signed char hook_tns_enabled(id self, SEL cmd) { (void)self; (void)cmd; tns_log("isSyncingEnabled -> NO", 2); return 0; }
static IMP g_tns_ids_init_o;
static id hook_tns_ids_init(id self, SEL cmd) { tns_log("TCCDIdsMessageController init", 3); return ((id (*)(id, SEL))g_tns_ids_init_o)(self, cmd); }
static void install_tccnosync(void) {
    Class c = p_getClass("TCCDCompanionSyncController");
    if (!c) { lg("tccnosync: no TCCDCompanionSyncController; NOT installed"); return; }
    p_replace(c, SELR("_beginSyncInitialization"), (IMP)hook_tns_begin, "v8@0:4");
    p_replace(c, SELR("enableSyncing"), (IMP)hook_tns_enable, "v8@0:4");
    p_replace(c, SELR("isSyncingEnabled"), (IMP)hook_tns_enabled, "B8@0:4");
    Class m = p_getClass("TCCDIdsMessageController");
    if (m) g_tns_ids_init_o = p_replace(m, SELR("init"), (IMP)hook_tns_ids_init, "@8@0:4");
    lg("tccnosync installed (no companion sync)");
}

extern unsigned sleep(unsigned);
extern int access(const char *, int);
extern int unlink(const char *);
extern int rename(const char *, const char *);
extern int kill(int, int);
extern int strcmp(const char *, const char *);

typedef void *(*ld_alloc_t)(int);
typedef int (*ld_insert_t)(void *, void *, const char *);
typedef void *(*ld_str_t)(const char *);
typedef void *(*ld_bool_t)(int);
typedef int (*ld_arr_t)(void *, void *, unsigned long);
typedef void *(*ld_msg_t)(void *);
static void *root_make_job(ld_alloc_t A, ld_insert_t I, ld_str_t S, ld_bool_t B, ld_arr_t AR,
                           const char *label, const char *prog, const char *const *svcs, int n) {
    void *job = A(1);
    I(job, S(label), "Label");
    I(job, S("mobile"), "UserName");
    void *args = A(2);
    AR(args, S(prog), 0);
    I(job, args, "ProgramArguments");
    void *ms = A(1);
    for (int i = 0; i < n; i++) I(ms, B(1), svcs[i]);
    I(job, ms, "MachServices");
    return job;
}
static void *root_trigger_thread(void *x) {
    (void)x;
    unlink("/tmp/n31_tcc_on");
    unlink("/tmp/n31_tcc_ready");
    for (;;) {
        if (access("/tmp/n31_tcc_on", 0) == 0) break;
        sleep(1);
    }
    ld_alloc_t A = (ld_alloc_t)dlsym(RTLD_DEFAULT, "launch_data_alloc");
    ld_insert_t I = (ld_insert_t)dlsym(RTLD_DEFAULT, "launch_data_dict_insert");
    ld_str_t S = (ld_str_t)dlsym(RTLD_DEFAULT, "launch_data_new_string");
    ld_bool_t B = (ld_bool_t)dlsym(RTLD_DEFAULT, "launch_data_new_bool");
    ld_arr_t AR = (ld_arr_t)dlsym(RTLD_DEFAULT, "launch_data_array_set_index");
    ld_msg_t L = (ld_msg_t)dlsym(RTLD_DEFAULT, "launch_msg");
    if (!A || !I || !S || !B || !AR || !L) return 0;
    static const char *tccd_svcs[] = {"com.apple.tccd", "com.apple.pairedsync.tccd",
        "com.apple.private.alloy.tccd.msg-idswake", "com.apple.private.alloy.tccd.sync-idswake"};
    static const char *assetsd_svcs[] = {"com.apple.assetsd.cacheDelete", "com.apple.assetsd.changehub",
        "com.apple.assetsd.keepDaemonAlive", "com.apple.assetsd.messagingServer",
        "com.apple.assetsd.notificationServer", "com.apple.PersistentURLTranslator.Gatekeeper"};
    void *msg = A(1);
    void *jobs = A(2);
    AR(jobs, root_make_job(A, I, S, B, AR, "com.apple.tccd",
        "/System/Library/PrivateFrameworks/TCC.framework/tccd", tccd_svcs, 4), 0);
    AR(jobs, root_make_job(A, I, S, B, AR, "com.apple.assetsd",
        "/System/Library/Frameworks/AssetsLibrary.framework/Support/assetsd", assetsd_svcs, 6), 1);
    I(msg, jobs, "SubmitJob");
    L(msg);
    const char *labels[2] = {"com.apple.tccd", "com.apple.assetsd"};
    for (int i = 0; i < 2; i++) {
        void *m = A(1);
        I(m, S(labels[i]), "StartJob");
        L(m);
    }
    sleep(3); /* let tccd/assetsd finish checking in before Calendar imports */
    {
        int fd = p_open ? p_open("/tmp/n31_tcc_ready", 0x601, 0644) : -1;
        if (fd >= 0 && p_write) p_write(fd, "1", 1);
    }
    return 0;
}
static void start_root_trigger(void) {
    typedef unsigned long pt_t;
    int (*pc)(pt_t *, void *, void *(*)(void *), void *) = (int (*)(pt_t *, void *, void *(*)(void *), void *))dlsym(RTLD_DEFAULT, "pthread_create");
    int (*pd)(pt_t) = (int (*)(pt_t))dlsym(RTLD_DEFAULT, "pthread_detach");
    pt_t th = 0;
    if (pc) pc(&th, 0, root_trigger_thread, 0);
    if (pd) pd(th);
}


/* AudioToolbox's in-mediaserverd RPCs (AQClient_Prime and friends) wait GetMediaServerRPCTimeout()
 * ms, a private global that defaults to 9000; past it _ReportRPCTimeout() declares mediaserverd
 * deadlocked and abort()s it, and every AVPlayer item fails with AVErrorMediaServicesWereReset.
 * Priming the first local track here (codec bundle load and decode under paging) takes longer
 * than 9 s. No preference sets this value, so find the getter by its code and give the global
 * 8x the stock value, like the other watchdogs this port scales by 8. */
struct n31_dlinfo { const char *fname; void *fbase; const char *sname; void *saddr; };
static void msd_scale_rpc_timeout(void) {
    int (*da)(const void *, struct n31_dlinfo *) = (int (*)(const void *, struct n31_dlinfo *))dlsym(RTLD_DEFAULT, "dladdr");
    void *aqp = dlsym(RTLD_DEFAULT, "AudioQueuePrime");
    struct n31_dlinfo di = { 0, 0, 0, 0 };
    if (!da || !aqp || !da(aqp, &di) || !di.fbase) { avc_lg("[N31] AQ rpc timeout: AudioToolbox not found", 0); return; }
    const unsigned char *mh = (const unsigned char *)di.fbase;
    unsigned ncmds = *(const unsigned *)(mh + 16), off = 28;
    unsigned long text_vm = 0, sect_addr = 0, sect_size = 0;
    for (unsigned c = 0; c < ncmds && c < 128; c++) {
        unsigned cmd = *(const unsigned *)(mh + off), sz = *(const unsigned *)(mh + off + 4);
        if (cmd == 1 /* LC_SEGMENT */ && !strcmp((const char *)(mh + off + 8), "__TEXT")) {
            text_vm = *(const unsigned *)(mh + off + 24);
            unsigned ns = *(const unsigned *)(mh + off + 48);
            for (unsigned i = 0; i < ns; i++) {
                const unsigned char *sc = mh + off + 56 + i * 68;
                if (!strcmp((const char *)sc, "__text")) { sect_addr = *(const unsigned *)(sc + 32); sect_size = *(const unsigned *)(sc + 36); }
            }
        }
        off += sz;
    }
    if (!sect_size) { avc_lg("[N31] AQ rpc timeout: no __text", 0); return; }
    /* add r1,pc; ldr r0,[r1]; cmp.w r0,#-1; itt le; movwle r0,#9000; strle r0,[r1]; bx lr */
    static const unsigned char tail[18] = { 0x79,0x44,0x08,0x68,0xb0,0xf1,0xff,0x3f,0xdc,0xbf,0x42,0xf2,0x28,0x30,0x08,0x60,0x70,0x47 };
    const unsigned char *t = (const unsigned char *)((unsigned long)mh + (sect_addr - text_vm));
    int hits = 0; volatile int *g = 0;
    for (unsigned long i = 8; i + 18 <= sect_size; i += 2) {
        unsigned k = 0;
        while (k < 18 && t[i + k] == tail[k]) k++;
        if (k < 18) continue;
        const unsigned short *w = (const unsigned short *)(t + i - 8);
        if ((w[0] & 0xfbf0) != 0xf240 || ((w[1] >> 8) & 15) != 1 || (w[2] & 0xfbf0) != 0xf2c0 || ((w[3] >> 8) & 15) != 1) continue;
        unsigned lo = ((w[0] & 15) << 12) | (((w[0] >> 10) & 1) << 11) | (((w[1] >> 12) & 7) << 8) | (w[1] & 255);
        unsigned hi = ((w[2] & 15) << 12) | (((w[2] >> 10) & 1) << 11) | (((w[3] >> 12) & 7) << 8) | (w[3] & 255);
        g = (volatile int *)((unsigned long)(t + i) + 4 + (lo | (hi << 16)));
        hits++;
    }
    if (hits != 1) { avc_lg("[N31] AQ rpc timeout: getter matches", hits); return; }
    int was = *g;
    *g = 72000;
    avc_lg("[N31] AQ rpc timeout ms 72000, was", was);
}
__attribute__((constructor)) static void ng_orient_init(void) {
    RS(p_open, "open"); RS(p_write, "write");
    const char *(*gp)(void) = (const char *(*)(void))dlsym(RTLD_DEFAULT, "getprogname");
    const char *pn = gp ? gp() : NULL;
    if (pn && strcmp(pn, "powerd") == 0) { start_root_trigger(); return; }
    int is_tccd = pn && pn[0] == 't' && pn[1] == 'c' && pn[2] == 'c' && pn[3] == 'd' && !pn[4];
    int is_msd = pn && has_sub(pn, "mediaserverd");
    if (!pn || !p_open || !(is_tccd || is_msd || has_sub(pn, "backboardd"))) return;
    g_con = p_open("/dev/console", 1 /* O_WRONLY */, 0);
    /* mediaserverd (kernel 0038 inserts this library when n31_avc=1): AVPlayer decodes here,
     * so the avc1 decoder for the H.264 engine registers here (ng_avc.c) */
    if (is_msd) msd_scale_rpc_timeout();
    if (is_msd) { extern int ng_avc_register(void (*)(const char *, long)); ng_avc_register(avc_lg); return; }
    RS(p_getClass, "objc_getClass"); RS(p_sel, "sel_registerName"); RS(p_msg, "objc_msgSend");
    RS(p_replace, "class_replaceMethod"); RS(p_free, "free"); RS(p_malloc, "malloc");
    if (is_tccd) { if (p_getClass && p_sel && p_msg && p_replace) install_tccnosync(); else lg("tccnosync: objc symbol missing"); return; }
    RS(p_dispatch_async_f, "dispatch_async_f"); p_main_q = dlsym(RTLD_DEFAULT, "_dispatch_main_q");
    if (!p_getClass || !p_sel || !p_msg || !p_replace || !p_free || !p_malloc) { lg("orient: objc/libc symbol missing; NOT installed"); return; }
    install_orient();
}
