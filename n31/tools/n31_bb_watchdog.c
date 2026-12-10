/*
 * n31_bb_watchdog.c -- Pure-C backboardd launch-watchdog relaxation for iOS 7.1.2 on iPod nano 7.
 *
 * On single-core ARM Cortex-A5 (342/532 MHz) with 64 MiB DRAM, heavy iOS 7.1.2 apps
 * (Music, Photos, Videos, Preferences) frequently exceed backboardd's default 20s launch
 * watchdog during cold-start paging and are terminated with SIGKILL (8badf00d).
 *
 * Introspects BK* watchdog classes at startup, extends timeout intervals to N31_BB_WATCHDOG_SEC
 * (default 120s), and guards watchdog-fire callbacks with strict Objective-C type-encoding
 * checks for 32-bit ARM ABI safety.
 *
 * Build with upstream ARMv6 stubs (zero external SDK dependencies):
 *   clang -target armv6-apple-ios4.0 -O2 -fno-stack-protector -c n31_bb_watchdog.c -o n31_bb_watchdog.o
 *   <ld_wrap> -arch armv6 -dylib -iphoneos_version_min 3.1 \
 *     -install_name /usr/lib/libn31bb.dylib n31_bb_watchdog.o \
 *     <sdk>/libSystem.B.dylib <sdk>/libobjc.A.dylib -o libn31bb.dylib
 */
#include <stdint.h>
#include <stddef.h>

extern int open(const char *path, int oflag, ...);
extern long write(int fd, const void *buf, unsigned long count);
extern int close(int fd);
extern int snprintf(char *str, unsigned long size, const char *fmt, ...);
extern unsigned long strlen(const char *s);
extern int strcmp(const char *a, const char *b);
extern int strncmp(const char *a, const char *b, unsigned long n);
extern char *getenv(const char *name);
extern void *dlsym(void *handle, const char *symbol);
extern void *calloc(unsigned long count, unsigned long size);
extern void free(void *ptr);

extern void *method_getImplementation(void *m);
extern void *method_setImplementation(void *m, void *imp);
extern const char *method_getTypeEncoding(void *m);
extern void *object_getClass(void *o);
extern const char *class_getName(void *cls);
extern void *class_getSuperclass(void *cls);

typedef int (*fn_objc_getClassList_t)(void **buffer, int bufferCount);
typedef void **(*fn_class_copyMethodList_t)(void *cls, unsigned int *outCount);
typedef void *(*fn_method_getName_t)(void *m);
typedef const char *(*fn_sel_getName_t)(void *sel);

typedef double (*fn_d_0_t)(void *, void *);
typedef double (*fn_d_i_t)(void *, void *, int);
typedef double (*fn_d_id_t)(void *, void *, void *);
typedef float  (*fn_f_0_t)(void *, void *);
typedef float  (*fn_f_i_t)(void *, void *, int);
typedef float  (*fn_f_id_t)(void *, void *, void *);
typedef void   (*fn_v_d_t)(void *, void *, double);
typedef void   (*fn_v_d_id_t)(void *, void *, double, void *);
typedef void   (*fn_v_d_i_t)(void *, void *, double, int);
typedef void   (*fn_v_id_d_t)(void *, void *, void *, double);
typedef void   (*fn_v_i_d_t)(void *, void *, int, double);
typedef void   (*fn_v_i_d_id_t)(void *, void *, int, double, void *);
typedef void   (*fn_v_id_d_id_t)(void *, void *, void *, double, void *);
typedef void   (*fn_v_id_id_d_t)(void *, void *, void *, void *, double);
typedef void * (*fn_id_d_t)(void *, void *, double);
typedef void * (*fn_id_d_id_t)(void *, void *, double, void *);
typedef void * (*fn_id_id_d_t)(void *, void *, void *, double);

#define MAX_BB_HOOKS 48

typedef struct {
    void *cls;
    void *sel;
    void *orig_imp;
    const char *cls_name;
    const char *sel_name;
    int hit_count;
} N31BBHookEntry;

static N31BBHookEntry gHooks[MAX_BB_HOOKS];
static int gHookCount = 0;
static double gWatchdogSec = 120.0;

static void bb_log(const char *msg) {
    if (!msg) return;
    unsigned long len = strlen(msg);
    if (len == 0) return;
    int fd = open("/dev/console", 1 /* O_WRONLY */, 0);
    if (fd >= 0) {
        (void)write(fd, msg, len);
        close(fd);
    }
}

static char to_lower_ascii(char c) {
    return (c >= 'A' && c <= 'Z') ? (char)(c + ('a' - 'A')) : c;
}

static int ci_contains(const char *hay, const char *needle) {
    if (!hay || !needle || !*needle) return 0;
    for (const char *p = hay; *p; p++) {
        const char *h = p;
        const char *n = needle;
        while (*h && *n && to_lower_ascii(*h) == to_lower_ascii(*n)) {
            h++;
            n++;
        }
        if (!*n) return 1;
    }
    return 0;
}

static int bb_env_int(const char *name, int fallback) {
    const char *v = getenv(name);
    if (!v || !*v) return fallback;
    int acc = 0, any = 0;
    while (*v >= '0' && *v <= '9') {
        acc = acc * 10 + (*v - '0');
        v++;
        any = 1;
    }
    return any ? acc : fallback;
}

static void normalize_type_encoding(const char *src, char *dst, int cap) {
    int out = 0;
    if (!src || cap <= 1) {
        if (cap > 0) dst[0] = '\0';
        return;
    }
    while (*src && out < cap - 1) {
        char c = *src;
        if (c == '"') {
            src++;
            while (*src && *src != '"') src++;
            if (*src == '"') src++;
            continue;
        }
        if ((c >= '0' && c <= '9') || c == 'r' || c == 'n' || c == 'N' ||
            c == 'o' || c == 'O' || c == 'R' || c == 'V') {
            src++;
            continue;
        }
        dst[out++] = c;
        src++;
    }
    dst[out] = '\0';
}

static N31BBHookEntry *find_hook_entry(void *self, void *cmd) {
    void *cls = self ? object_getClass(self) : NULL;
    while (cls) {
        for (int i = 0; i < gHookCount; i++) {
            if (gHooks[i].cls == cls && gHooks[i].sel == cmd) return &gHooks[i];
        }
        cls = class_getSuperclass(cls);
    }
    for (int i = 0; i < gHookCount; i++) {
        if (gHooks[i].sel == cmd) return &gHooks[i];
    }
    return NULL;
}

static int register_hook(void *cls, void *m, void *sel, const char *cls_name, const char *sel_name, void *new_imp) {
    if (gHookCount >= MAX_BB_HOOKS) return 0;
    void *orig = method_getImplementation(m);
    if (!orig) return 0;
    gHooks[gHookCount].cls = cls;
    gHooks[gHookCount].sel = sel;
    gHooks[gHookCount].orig_imp = orig;
    gHooks[gHookCount].cls_name = cls_name;
    gHooks[gHookCount].sel_name = sel_name;
    gHooks[gHookCount].hit_count = 0;
    gHookCount++;
    method_setImplementation(m, new_imp);
    return 1;
}

static double bump_timeout(N31BBHookEntry *e, double val) {
    if (val > 0.0 && val < gWatchdogSec) {
        if (e && e->hit_count < 6) {
            e->hit_count++;
            char buf[200];
            snprintf(buf, sizeof(buf), "[N31-BB] extended -[%s %s]: %.1fs -> %.1fs\n",
                     e->cls_name, e->sel_name, val, gWatchdogSec);
            bb_log(buf);
        }
        return gWatchdogSec;
    }
    return val;
}

static double hook_d_0(void *self, void *cmd) {
    N31BBHookEntry *e = find_hook_entry(self, cmd);
    double r = (e && e->orig_imp) ? ((fn_d_0_t)e->orig_imp)(self, cmd) : gWatchdogSec;
    return bump_timeout(e, r);
}
static double hook_d_i(void *self, void *cmd, int a0) {
    N31BBHookEntry *e = find_hook_entry(self, cmd);
    double r = (e && e->orig_imp) ? ((fn_d_i_t)e->orig_imp)(self, cmd, a0) : gWatchdogSec;
    return bump_timeout(e, r);
}
static double hook_d_id(void *self, void *cmd, void *a0) {
    N31BBHookEntry *e = find_hook_entry(self, cmd);
    double r = (e && e->orig_imp) ? ((fn_d_id_t)e->orig_imp)(self, cmd, a0) : gWatchdogSec;
    return bump_timeout(e, r);
}
static float hook_f_0(void *self, void *cmd) {
    N31BBHookEntry *e = find_hook_entry(self, cmd);
    float r = (e && e->orig_imp) ? ((fn_f_0_t)e->orig_imp)(self, cmd) : (float)gWatchdogSec;
    return (float)bump_timeout(e, (double)r);
}
static float hook_f_i(void *self, void *cmd, int a0) {
    N31BBHookEntry *e = find_hook_entry(self, cmd);
    float r = (e && e->orig_imp) ? ((fn_f_i_t)e->orig_imp)(self, cmd, a0) : (float)gWatchdogSec;
    return (float)bump_timeout(e, (double)r);
}
static float hook_f_id(void *self, void *cmd, void *a0) {
    N31BBHookEntry *e = find_hook_entry(self, cmd);
    float r = (e && e->orig_imp) ? ((fn_f_id_t)e->orig_imp)(self, cmd, a0) : (float)gWatchdogSec;
    return (float)bump_timeout(e, (double)r);
}

static void hook_v_d(void *self, void *cmd, double t) {
    N31BBHookEntry *e = find_hook_entry(self, cmd);
    t = bump_timeout(e, t);
    if (e && e->orig_imp) ((fn_v_d_t)e->orig_imp)(self, cmd, t);
}
static void hook_v_d_id(void *self, void *cmd, double t, void *a1) {
    N31BBHookEntry *e = find_hook_entry(self, cmd);
    t = bump_timeout(e, t);
    if (e && e->orig_imp) ((fn_v_d_id_t)e->orig_imp)(self, cmd, t, a1);
}
static void hook_v_d_i(void *self, void *cmd, double t, int a1) {
    N31BBHookEntry *e = find_hook_entry(self, cmd);
    t = bump_timeout(e, t);
    if (e && e->orig_imp) ((fn_v_d_i_t)e->orig_imp)(self, cmd, t, a1);
}
static void hook_v_id_d(void *self, void *cmd, void *a0, double t) {
    N31BBHookEntry *e = find_hook_entry(self, cmd);
    t = bump_timeout(e, t);
    if (e && e->orig_imp) ((fn_v_id_d_t)e->orig_imp)(self, cmd, a0, t);
}
static void hook_v_i_d(void *self, void *cmd, int a0, double t) {
    N31BBHookEntry *e = find_hook_entry(self, cmd);
    t = bump_timeout(e, t);
    if (e && e->orig_imp) ((fn_v_i_d_t)e->orig_imp)(self, cmd, a0, t);
}
static void hook_v_i_d_id(void *self, void *cmd, int a0, double t, void *a2) {
    N31BBHookEntry *e = find_hook_entry(self, cmd);
    t = bump_timeout(e, t);
    if (e && e->orig_imp) ((fn_v_i_d_id_t)e->orig_imp)(self, cmd, a0, t, a2);
}
static void hook_v_id_d_id(void *self, void *cmd, void *a0, double t, void *a2) {
    N31BBHookEntry *e = find_hook_entry(self, cmd);
    t = bump_timeout(e, t);
    if (e && e->orig_imp) ((fn_v_id_d_id_t)e->orig_imp)(self, cmd, a0, t, a2);
}
static void hook_v_id_id_d(void *self, void *cmd, void *a0, void *a1, double t) {
    N31BBHookEntry *e = find_hook_entry(self, cmd);
    t = bump_timeout(e, t);
    if (e && e->orig_imp) ((fn_v_id_id_d_t)e->orig_imp)(self, cmd, a0, a1, t);
}
static void *hook_id_d(void *self, void *cmd, double t) {
    N31BBHookEntry *e = find_hook_entry(self, cmd);
    t = bump_timeout(e, t);
    return (e && e->orig_imp) ? ((fn_id_d_t)e->orig_imp)(self, cmd, t) : self;
}
static void *hook_id_d_id(void *self, void *cmd, double t, void *a1) {
    N31BBHookEntry *e = find_hook_entry(self, cmd);
    t = bump_timeout(e, t);
    return (e && e->orig_imp) ? ((fn_id_d_id_t)e->orig_imp)(self, cmd, t, a1) : self;
}
static void *hook_id_id_d(void *self, void *cmd, void *a0, double t) {
    N31BBHookEntry *e = find_hook_entry(self, cmd);
    t = bump_timeout(e, t);
    return (e && e->orig_imp) ? ((fn_id_id_d_t)e->orig_imp)(self, cmd, a0, t) : self;
}

static void hook_suppress_v0(void *self, void *cmd) {
    N31BBHookEntry *e = find_hook_entry(self, cmd);
    if (e && e->hit_count < 8) {
        e->hit_count++;
        char buf[192];
        snprintf(buf, sizeof(buf), "[N31-BB] suppressed watchdog fire -[%s %s]\n", e->cls_name, e->sel_name);
        bb_log(buf);
    }
}
static void hook_suppress_v1(void *self, void *cmd, void *a0) {
    (void)a0;
    hook_suppress_v0(self, cmd);
}

static int is_target_bk_class(const char *name) {
    if (!name || strncmp(name, "BK", 2) != 0) return 0;
    if (strncmp(name, "BKHID", 5) == 0) return 0;
    if (strncmp(name, "BKDisplay", 9) == 0) return 0;
    if (strncmp(name, "BKSystemAppSentinel", 19) == 0) return 0;
    if (strncmp(name, "BKTouch", 7) == 0) return 0;
    return 1;
}

static int is_watchdog_selector(const char *sel) {
    if (!sel) return 0;
    return ci_contains(sel, "watchdog") ||
           ci_contains(sel, "launchtimer") ||
           ci_contains(sel, "launchtimeout") ||
           ci_contains(sel, "failedtolaunch");
}

static int is_fire_selector(const char *sel) {
    return ci_contains(sel, "fired") ||
           ci_contains(sel, "expired") ||
           ci_contains(sel, "timedout") ||
           ci_contains(sel, "failedtolaunch");
}

static void *choose_trampoline(const char *sel_name, const char *norm_types) {
    if (ci_contains(sel_name, "interval") || ci_contains(sel_name, "timeout") ||
        ci_contains(sel_name, "duration") || ci_contains(sel_name, "time") ||
        ci_contains(sel_name, "remaining")) {
        if (strcmp(norm_types, "d@:") == 0) return (void *)hook_d_0;
        if (strcmp(norm_types, "d@:i") == 0 || strcmp(norm_types, "d@:I") == 0 ||
            strcmp(norm_types, "d@:l") == 0 || strcmp(norm_types, "d@:L") == 0 ||
            strcmp(norm_types, "d@:c") == 0 || strcmp(norm_types, "d@:B") == 0)
            return (void *)hook_d_i;
        if (strcmp(norm_types, "d@:@") == 0) return (void *)hook_d_id;
        if (strcmp(norm_types, "f@:") == 0) return (void *)hook_f_0;
        if (strcmp(norm_types, "f@:i") == 0 || strcmp(norm_types, "f@:I") == 0 ||
            strcmp(norm_types, "f@:l") == 0 || strcmp(norm_types, "f@:L") == 0)
            return (void *)hook_f_i;
        if (strcmp(norm_types, "f@:@") == 0) return (void *)hook_f_id;
    }

    if (strcmp(norm_types, "v@:d") == 0) return (void *)hook_v_d;
    if (strcmp(norm_types, "v@:d@") == 0) return (void *)hook_v_d_id;
    if (strcmp(norm_types, "v@:di") == 0 || strcmp(norm_types, "v@:dI") == 0 ||
        strcmp(norm_types, "v@:dc") == 0 || strcmp(norm_types, "v@:dB") == 0)
        return (void *)hook_v_d_i;
    if (strcmp(norm_types, "v@:@d") == 0) return (void *)hook_v_id_d;
    if (strcmp(norm_types, "v@:id") == 0 || strcmp(norm_types, "v@:Id") == 0 ||
        strcmp(norm_types, "v@:ld") == 0 || strcmp(norm_types, "v@:Ld") == 0 ||
        strcmp(norm_types, "v@:cd") == 0 || strcmp(norm_types, "v@:Bd") == 0)
        return (void *)hook_v_i_d;
    if (strcmp(norm_types, "v@:id@") == 0 || strcmp(norm_types, "v@:Id@") == 0)
        return (void *)hook_v_i_d_id;
    if (strcmp(norm_types, "v@:@d@") == 0) return (void *)hook_v_id_d_id;
    if (strcmp(norm_types, "v@:@@d") == 0) return (void *)hook_v_id_id_d;
    if (strcmp(norm_types, "@@:d") == 0) return (void *)hook_id_d;
    if (strcmp(norm_types, "@@:d@") == 0) return (void *)hook_id_d_id;
    if (strcmp(norm_types, "@@:@d") == 0) return (void *)hook_id_id_d;

    if (is_fire_selector(sel_name)) {
        if (strcmp(norm_types, "v@:") == 0) return (void *)hook_suppress_v0;
        if (strcmp(norm_types, "v@:@") == 0 || strcmp(norm_types, "v@:i") == 0 ||
            strcmp(norm_types, "v@:I") == 0 || strcmp(norm_types, "v@:c") == 0)
            return (void *)hook_suppress_v1;
    }
    return NULL;
}

__attribute__((constructor))
static void n31_bb_watchdog_init(void) {
    int sec = bb_env_int("N31_BB_WATCHDOG_SEC", 120);
    if (sec < 30) sec = 30;
    if (sec > 600) sec = 600;
    gWatchdogSec = (double)sec;

    fn_objc_getClassList_t p_getClassList =
        (fn_objc_getClassList_t)dlsym((void *)-2, "objc_getClassList");
    fn_class_copyMethodList_t p_copyMethodList =
        (fn_class_copyMethodList_t)dlsym((void *)-2, "class_copyMethodList");
    fn_method_getName_t p_methodGetName =
        (fn_method_getName_t)dlsym((void *)-2, "method_getName");
    fn_sel_getName_t p_selGetName =
        (fn_sel_getName_t)dlsym((void *)-2, "sel_getName");

    if (!p_getClassList || !p_copyMethodList || !p_methodGetName || !p_selGetName) {
        bb_log("[N31-BB] reflection symbols unavailable; watchdog relaxation skipped\n");
        return;
    }

    int count = p_getClassList(NULL, 0);
    if (count <= 0) return;

    void **classes = (void **)calloc((unsigned long)count, sizeof(void *));
    if (!classes) return;

    count = p_getClassList(classes, count);
    int scanned_bk = 0, found_methods = 0;

    for (int i = 0; i < count; i++) {
        void *cls = classes[i];
        const char *cls_name = class_getName(cls);
        if (!is_target_bk_class(cls_name)) continue;
        scanned_bk++;

        unsigned int mcount = 0;
        void **mlist = p_copyMethodList(cls, &mcount);
        if (!mlist) continue;

        for (unsigned int j = 0; j < mcount; j++) {
            void *m = mlist[j];
            void *sel = p_methodGetName(m);
            const char *sel_name = sel ? p_selGetName(sel) : NULL;
            if (!is_watchdog_selector(sel_name)) continue;

            found_methods++;
            const char *raw_types = method_getTypeEncoding(m);
            char norm[64];
            normalize_type_encoding(raw_types ? raw_types : "", norm, sizeof(norm));

            void *tramp = choose_trampoline(sel_name, norm);
            if (tramp) {
                (void)register_hook(cls, m, sel, cls_name, sel_name, tramp);
            }
        }
        free(mlist);
    }

    free(classes);

    char summary[160];
    snprintf(summary, sizeof(summary),
             "[N31-BB] watchdog relaxation active: timeout=%ds bk_classes=%d matched=%d hooked=%d\n",
             sec, scanned_bk, found_methods, gHookCount);
    bb_log(summary);
}
