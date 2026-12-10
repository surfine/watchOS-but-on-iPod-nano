/* ng_eagl.c — ATTEMPTED DIAGNOSTIC EAGL SEAM. **NOT BUILT, NOT VERIFIED.**
 *
 * Status: this file is excluded from watchos/rebuild/15-build-nanogles.sh on
 * purpose. Two guest boots with it linked produced ~1,600 serial lines instead of
 * the ~17,000 a healthy boot produces, and the seam's own log file
 * (/var/mobile/ng_seam.log) was never created, so the constructor never reached
 * the point of installing anything. The cause is not established.
 *
 * Do not link it until FAILURES.md F-014 is understood and closed. It is kept in
 * the tree only so the work is not lost and so nobody re-derives the same code
 * from scratch believing it was never tried.
 *
 * Original intent follows, unmodified.
 */
/* ng_eagl.c — diagnostic EAGL seam (NG-03b, option 1 in docs/NEXT-SESSION.md §5).
 *
 * WHAT THIS IS: a measurement tool. It answers "does a stock client reach a
 * NanoGLES-owned EAGLContext at all?" by routing the lifecycle methods onto the
 * software context. It is NOT rendering support: the surface methods are routed
 * and deliberately return NO, because no drawable exists yet (NG-05).
 *
 * WHAT IT DOES NOT DO: it does not fake pixels, does not claim a drawable, and
 * does not suppress the clients' own error handling. If a client asks to present,
 * it is told no and the reason is logged.
 *
 * Gate: only active when /var/mobile/n31_ngseam contains "1". With the file
 * absent, the dylib behaves exactly as before and no method is replaced.
 *
 * Why a side table is legitimate here (work order §6.4): the selectors stock
 * clients actually reference were measured from the dyld cache (docs/API-COVERAGE.md),
 * and every one of them is routed below or explicitly refused. Ownership stays with
 * the original EAGLContext object; we only attach a NanoGLES context to it.
 */
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "ng_backend.h"
#include "ng_soft.h"

extern void *dlsym(void *, const char *);
extern void *dlopen(const char *, int);
extern int open(const char *, ...);
extern long write(int, const void *, unsigned long);
extern int close(int);
extern int read(int, void *, unsigned long);

#define SEAM_O_RDONLY 0
#define SEAM_MAX 16

static void *(*p_msgSend)(void);
static void *(*p_getClass)(const char *);
static void *(*p_sel)(const char *);
static void (*p_mset)(void *, void *);
static void *(*p_mget)(void *, void *);
static void *(*p_alloc)(void *, void *);
static void *(*p_imp)(void *, void *);

static ng_backend *g_backend;
static ng_id g_ctx;
static int g_log = -1;
static int g_active;
#define G_INIT 1
#define G_CURRENT 2
#define G_SURFACE 4
static int g_groups;

/* side table: which EAGLContext objects we have attached a NanoGLES context to */
static void *g_objs[SEAM_MAX];
static int g_nobjs;

static unsigned long slen(const char *s) { unsigned long n = 0; while (s && s[n]) n++; return n; }
static void lgr(const char *a) {
    if (g_log < 0) return;
    write(g_log, a, slen(a));
    write(g_log, "\n", 1);
}
static void lgx(const char *a, unsigned long v) {
    if (g_log < 0) return;
    char b[96]; int n = 0;
    while (a && *a) b[n++] = *a++;
    b[n++] = '0'; b[n++] = 'x';
    for (int i = 7; i >= 0; i--) {
        unsigned d = (unsigned)((v >> (i * 4)) & 15);
        b[n++] = (char)(d < 10 ? '0' + d : 'a' + d - 10);
    }
    b[n++] = '\n';
    write(g_log, b, (unsigned long)n);
}

/* ---- replacements ------------------------------------------------------ */
static void *(*orig_initWithAPI)(void *, void *, unsigned);
static void *(*orig_initWithAPIShare)(void *, void *, unsigned, void *);
static signed char (*orig_setCurrentClass)(void *, void *, void *);
static void *(*orig_currentContext)(void *, void *);
static unsigned (*orig_API)(void *, void *);
static void *(*orig_sharegroup)(void *, void *);
static signed char (*orig_renderbufferStorage)(void *, void *, unsigned, void *);
static signed char (*orig_present)(void *, void *, unsigned);

static void attach(void *obj) {
    if (g_nobjs < SEAM_MAX) g_objs[g_nobjs++] = obj;
    lgx("[NGSEAM] attached NanoGLES context to EAGLContext ", (unsigned long)obj);
}

static int owns(void *obj) {
    for (int i = 0; i < g_nobjs; i++) if (g_objs[i] == obj) return 1;
    return 0;
}

static void *seam_initWithAPI(void *self, void *cmd, unsigned api) {
    void *r = orig_initWithAPI ? orig_initWithAPI(self, cmd, api) : 0;
    lgx("[NGSEAM] -initWithAPI: called, api=", api);
    lgx("[NGSEAM]   stock result = ", (unsigned long)r);
    /* A stock context that works is left alone: the work order is explicit that a
     * working stock path must not be replaced to prove NanoGLES useful. */
    if (r) { lgr("[NGSEAM]   stock init succeeded; seam not used"); return r; }
    if (!g_backend) { lgr("[NGSEAM]   no backend"); return 0; }
    if (!owns(self)) attach(self);
    lgr("[NGSEAM]   returning the allocated object with a NanoGLES context attached");
    return self;
}

static void *seam_initWithAPIShare(void *self, void *cmd, unsigned api, void *group) {
    void *r = orig_initWithAPIShare ? orig_initWithAPIShare(self, cmd, api, group) : 0;
    lgx("[NGSEAM] -initWithAPI:sharegroup: stock result = ", (unsigned long)r);
    if (r) return r;
    if (!g_backend) return 0;
    if (!owns(self)) attach(self);
    return self;
}

static signed char seam_setCurrent(void *cls, void *cmd, void *ctx) {
    lgx("[NGSEAM] +setCurrentContext: ", (unsigned long)ctx);
    if (ctx && owns(ctx) && g_backend) {
        unsigned long r = (unsigned long)g_ctx;
        (void)r;
        lgr("[NGSEAM]   NanoGLES context selected for this thread");
        /* The software backend addresses calls by id; make_current validates it. */
        if (ng_backend_make_current(g_backend, g_ctx) != NG_OK) {
            lgr("[NGSEAM]   backend refused make_current");
            return 0;
        }
        return 1;
    }
    return orig_setCurrentClass ? orig_setCurrentClass(cls, cmd, ctx) : 0;
}

static void *seam_currentContext(void *cls, void *cmd) {
    void *r = orig_currentContext ? orig_currentContext(cls, cmd) : 0;
    if (r) return r;
    /* Report our attached context on this thread, if the client set one. */
    for (int i = 0; i < g_nobjs; i++) return g_objs[i];
    return 0;
}

static unsigned seam_API(void *self, void *cmd) {
    if (owns(self)) { lgr("[NGSEAM] -API -> 2 (NanoGLES)"); return 2; }
    return orig_API ? orig_API(self, cmd) : 0;
}

static void *seam_sharegroup(void *self, void *cmd) {
    if (owns(self)) return 0;   /* no share group yet: return nil rather than a fake object */
    return orig_sharegroup ? orig_sharegroup(self, cmd) : 0;
}

static const char *(*p_classname)(void *);

static signed char seam_renderbufferStorage(void *self, void *cmd, unsigned target, void *drawable) {
    lgx("[NGSEAM] -renderbufferStorage:fromDrawable: REFUSED, target=", target);
    lgx("[NGSEAM]   drawable = ", (unsigned long)drawable);
    if (drawable && p_classname) {
        const char *cn = p_classname(drawable);
        lgr("[NGSEAM]   drawable class: ");
        if (cn) { if (g_log >= 0) { write(g_log, "[NGSEAM]   class=", 17); write(g_log, cn, slen(cn)); write(g_log, "\n", 1); } }
    }
    lgr("[NGSEAM]   no drawable exists yet (NG-05); returning NO rather than faking a surface");
    return 0;
}

static signed char seam_present(void *self, void *cmd, unsigned target) {
    lgx("[NGSEAM] -presentRenderbuffer: REFUSED, target=", target);
    lgr("[NGSEAM]   nothing was presented; no surface exists yet");
    return 0;
}

/* ---- install ----------------------------------------------------------- */
__attribute__((constructor)) static void ng_eagl_init(void)
{
    void *handle = dlsym;
    (void)handle;
    p_msgSend = (void *(*)(void))dlsym((void *)-2, "objc_msgSend");
    p_getClass = (void *(*)(const char *))dlsym((void *)-2, "objc_getClass");
    p_sel = (void *(*)(const char *))dlsym((void *)-2, "sel_registerName");
    p_mset = (void (*)(void *, void *))dlsym((void *)-2, "method_setImplementation");
    p_mget = (void *(*)(void *, void *))dlsym((void *)-2, "class_getInstanceMethod");
    p_imp = (void *(*)(void *, void *))dlsym((void *)-2, "method_getImplementation");
    p_classname = (const char *(*)(void *))dlsym((void *)-2, "object_getClassName");
    void *(*mgetcls)(void *, void *) = (void *(*)(void *, void *))dlsym((void *)-2, "class_getClassMethod");
    p_alloc = 0;
    if (!p_getClass || !p_sel || !p_mset || !p_mget || !p_imp || !mgetcls) return;

    /* opt-in */
    /* Arm through the existing probe flag so no extra image file is needed:
     * /var/mobile/n31_probe = "ngseam" installs the seam and leaves the NG-01
     * probe dormant. A dedicated file is still honoured. */
    static const char *paths[3] = {"/var/mobile/n31_ngseam", "/var/mobile/n31_probe",
                                   "/private/var/mobile/n31_probe"};
    int want = 0;
    for (int i = 0; i < 3 && !want; i++) {
        int fd = open(paths[i], SEAM_O_RDONLY);
        if (fd < 0) continue;
        char b[16]; long n = read(fd, b, 15); close(fd);
        if (n <= 0) continue;
        b[n] = 0;
        if (i == 0) { if (b[0] == '1') want = 1; }
        else if (b[0]=='n'&&b[1]=='g'&&b[2]=='s'&&b[3]=='e'&&b[4]=='a'&&b[5]=='m') want = 1;
    }
    if (!want) return;

    g_log = open("/var/mobile/ng_seam.log", 0x0201 /* O_WRONLY|O_CREAT */, 0644);
    /* F-014 step 2: prove the constructor runs before touching any method. This
     * goes to the serial console as well as the file, so a boot can be judged
     * without mounting the image. */
    {
        static const char hello[] = "[NGSEAM] constructor reached; F-014 step2 marker\n";
        write(2, hello, sizeof hello - 1);
        lgr("[NGSEAM] constructor reached (F-014 step 2)");
    }
    /* "ngseam" = linked but installs nothing (isolates the constructor/code size
     * from method replacement). "ngseam2" = also install. */
    {
        /* "ngseam2" followed by letters selects which method groups to replace:
         *   (none) or A = all,  i = -initWithAPI:*  c = +setCurrentContext:/
         *   +currentContext  s = the two surface methods.
         * One group per boot is the F-014 single-variable discipline. */
        static char flagv[16];
        int have = 0;
        for (int i = 0; i < 3 && !have; i++) {
            int fd = open(paths[i], SEAM_O_RDONLY);
            if (fd < 0) continue;
            long n = read(fd, flagv, 15); close(fd);
            if (n > 0) { flagv[n] = 0; have = 1; }
        }
        if (!have || flagv[0]!='n'||flagv[1]!='g'||flagv[2]!='s'||flagv[3]!='e'||flagv[4]!='a'||flagv[5]!='m'||flagv[6]!='2') {
            lgr("[NGSEAM] flag is not ngseam2*: NOT installing any method");
            return;
        }
        const char *groups = flagv + 7;
        if (!groups[0] || groups[0] == 'A') {
            g_groups = G_INIT | G_CURRENT | G_SURFACE;
        } else {
            for (const char *q = groups; *q; q++) {
                if (*q == 'i') g_groups |= G_INIT;
                else if (*q == 'c') g_groups |= G_CURRENT;
                else if (*q == 's') g_groups |= G_SURFACE;
            }
        }
        {
            static const char gm[] = "[NGSEAM] installing groups: ";
            write(2, gm, sizeof gm - 1);
            write(2, groups[0] ? groups : "all", slen(groups[0] ? groups : "all"));
            write(2, "\n", 1);
        }
    }
    lgr("[NGSEAM] installing diagnostic EAGL seam");

    /* OpenGLES is already loaded by Carousel; dlopen makes that explicit. */
    dlopen("/System/Library/Frameworks/OpenGLES.framework/OpenGLES", 2);
    g_backend = ng_soft_create();
    ng_context_desc d = {NG_API_GLES2, 0, 1};
    if (g_backend && ng_backend_create_context(g_backend, &d, &g_ctx) != NG_OK) {
        lgr("[NGSEAM] backend context creation failed; seam inert");
        g_backend = 0;
        return;
    }
    lgx("[NGSEAM] NanoGLES software context id = ", (unsigned long)g_ctx);

    void *cls = p_getClass("EAGLContext");
    if (!cls) { lgr("[NGSEAM] EAGLContext not present"); return; }

    struct { const char *sel; void *fn; void **orig; int isclass; int group; } table[] = {
        {"initWithAPI:", (void *)seam_initWithAPI, (void **)&orig_initWithAPI, 0, G_INIT},
        {"initWithAPI:sharegroup:", (void *)seam_initWithAPIShare, (void **)&orig_initWithAPIShare, 0, G_INIT},
        {"setCurrentContext:", (void *)seam_setCurrent, (void **)&orig_setCurrentClass, 1, G_CURRENT},
        {"currentContext", (void *)seam_currentContext, (void **)&orig_currentContext, 1, G_CURRENT},
        {"API", (void *)seam_API, (void **)&orig_API, 0, G_INIT},
        {"sharegroup", (void *)seam_sharegroup, (void **)&orig_sharegroup, 0, G_INIT},
        {"renderbufferStorage:fromDrawable:", (void *)seam_renderbufferStorage, (void **)&orig_renderbufferStorage, 0, G_SURFACE},
        {"presentRenderbuffer:", (void *)seam_present, (void **)&orig_present, 0, G_SURFACE},
    };
    int installed = 0;
    for (unsigned k = 0; k < sizeof table / sizeof table[0]; k++) {
        if (!(g_groups & table[k].group)) continue;
        void *sel = p_sel(table[k].sel);
        void *m = table[k].isclass ? mgetcls(cls, sel) : p_mget(cls, sel);
        if (!m) { lgx("[NGSEAM] missing method, not routed: ", (unsigned long)table[k].sel[0]); continue; }
        *table[k].orig = p_imp(m, sel);
        p_mset(m, table[k].fn);
        installed++;
    }
    lgx("[NGSEAM] routed methods = ", (unsigned long)installed);
    g_active = 1;
    (void)g_active;
}
