/* ng_probe.c — NanoGLES guest probe: typed ABI audit + isolated EAGL/GLES probe.
 *
 * Why this is a separate file and not a patch to caprobe.c
 * -------------------------------------------------------
 * caprobe.c is a 6,146-line diagnostic shim whose built binaries are pinned by
 * 08-regress.py. Growing it would put a pinned baseline at risk (docs/DECISIONS.md
 * D-001). This module is compiled *alongside* caprobe.c into a new, separately
 * named dylib, and it activates only when the guest carries a flag file, so every
 * existing configuration stays bit-for-bit unchanged.
 *
 * Opt-in
 * ------
 * /var/mobile/n31_probe must contain "ngles" (or "ngles:abi" / "ngles:gl" to run
 * one half). rebuild/03-install-shim.sh already writes that file for any
 * `mode=<name>`, so no script changes are needed:
 *
 *     bash rebuild/03-install-shim.sh <img> <dylib> "" mode=ngles
 *
 * What it does, and deliberately does not do
 * ------------------------------------------
 *  - Runs on its own pthread, not the main thread, so thread-local
 *    current-context behaviour is actually exercised rather than assumed.
 *  - Saves the thread's previous current context and restores it; it never
 *    destroys a context it did not create.
 *  - Records dlopen path/result, each symbol address with its dladdr image, the
 *    real init selector used, the init result, the setCurrentContext BOOL, the
 *    currentContext identity on the same thread, and the GL strings/errors.
 *  - Prints the Objective-C type encodings of the private face selectors, taken
 *    from class_copyMethodList (own methods only), because class_getInstanceMethod
 *    can return an inherited method and hide the real owner.
 *  - NEVER reads a return value from PPTCreateFaceOfStyle: (encoding v12@0:4i8 is
 *    void), and NEVER calls _newFaceControllerForFace:withConfiguration: (its
 *    second argument is a Block whose contract is still unknown).
 */
#include <stdint.h>
#include <stddef.h>

/* libSystem symbols the shim already links against, declared by hand because the
 * target toolchain builds without an SDK here (see build-shim-armv7k.sh). */
extern void *dlsym(void *, const char *);
extern void *dlopen(const char *, int);
extern int open(const char *, int, ...);
extern long write(int, const void *, unsigned long);
extern int close(int);
extern int read(int, void *, unsigned long);
extern int usleep(unsigned int);
extern int getpid(void);
extern void *memset(void *, int, unsigned long);

typedef struct ngp_mutex { long opaque[8]; } ngp_mutex;

/* ---- dlsym'ed ObjC runtime -------------------------------------------- */
static void *(*p_dlsym)(void *, const char *);
static void *(*p_dlopen)(const char *, int);
static int (*p_open)(const char *, int, ...);
static long (*p_write)(int, const void *, unsigned long);
static int (*p_close)(int);
static int (*p_read)(int, void *, unsigned long);
static int (*p_pthread_create)(void *, const void *, void *(*)(void *), void *);
static int (*p_usleep)(unsigned int);
static int (*p_getpid)(void);
static void *(*p_memset)(void *, int, unsigned long);

static void *(*p_objc_getClass)(const char *);
static void *(*p_sel_registerName)(const char *);
static const char *(*p_sel_getName)(void *);
static void *(*p_objc_msgSend)(void);
static const char *(*p_class_getName)(void *);
static void **(*p_class_copyMethodList)(void *, unsigned int *);
static const char *(*p_method_getTypeEncoding)(void *);
static void *(*p_method_getName)(void *);
static void (*p_free)(void *);
static int (*p_dladdr)(const void *, void *);

#define RTLD_NOW 2
#define RTLD_DEFAULT ((void *)-2)
#define O_RDONLY 0
#define O_WRONLY 1
#define O_CREAT 0x0200
#define O_TRUNC 0x0400

/* Khronos GLenum values (the specification's numbers, not guesses) */
#define GL_VENDOR 0x1F00
#define GL_RENDERER 0x1F01
#define GL_VERSION 0x1F02
#define GL_SHADING_LANGUAGE_VERSION 0x8B8C
#define GL_VERTEX_SHADER 0x8B31
#define GL_COMPILE_STATUS 0x8B81
#define EAGL_GLES1 1
#define EAGL_GLES2 2

static void *g_gles;
static int g_log = -1;
static int g_con = -1;

static const char *(*p_glGetString)(unsigned int);
static unsigned int (*p_glGetError)(void);
static unsigned int (*p_glCreateShader)(unsigned int);
static void (*p_glShaderSource)(unsigned int, int, const char *const *, const int *);
static void (*p_glCompileShader)(unsigned int);
static void (*p_glGetShaderiv)(unsigned int, unsigned int, int *);
static void (*p_glGetShaderInfoLog)(unsigned int, int, int *, char *);

/* ---- tiny logging ------------------------------------------------------ */
static char lbuf[256];
static int lpos;

static void lg_flush(void)
{
    if (lpos <= 0) return;
    if (lpos < (int)sizeof lbuf - 1) lbuf[lpos++] = '\n';
    if (g_log >= 0 && p_write) p_write(g_log, lbuf, (unsigned long)lpos);
    if (g_con >= 0 && p_write) p_write(g_con, lbuf, (unsigned long)lpos);
    lpos = 0;
}
static void lg_str(const char *a)
{
    while (a && *a && lpos < (int)sizeof lbuf - 2) lbuf[lpos++] = *a++;
}
static void lg_hex(unsigned long v)
{
    static const char hx[] = "0123456789abcdef";
    lg_str("0x");
    for (int i = 7; i >= 0; i--)
        if (lpos < (int)sizeof lbuf - 2) lbuf[lpos++] = hx[(v >> (i * 4)) & 15];
}
static void lg_dec(long v)
{
    char tmp[24];
    int n = 0, neg = v < 0;
    unsigned long u = neg ? (unsigned long)(-v) : (unsigned long)v;
    if (!u) tmp[n++] = '0';
    while (u && n < (int)sizeof tmp - 1) { tmp[n++] = (char)('0' + (u % 10)); u /= 10; }
    if (neg) lg_str("-");
    while (n--) if (lpos < (int)sizeof lbuf - 2) lbuf[lpos++] = tmp[n];
}
static void lg_kv(const char *k, const char *v) { lg_str(k); lg_str(v ? v : "(null)"); lg_flush(); }
static void lg_kh(const char *k, unsigned long v) { lg_str(k); lg_hex(v); lg_flush(); }
static void lg_kd(const char *k, long v) { lg_str(k); lg_dec(v); lg_flush(); }

/* ---- flag file --------------------------------------------------------- */
static int flag_mode(char *out, int cap)
{
    static const char *paths[2] = {"/var/mobile/n31_probe", "/private/var/mobile/n31_probe"};
    for (int i = 0; i < 2; i++) {
        int fd = p_open ? p_open(paths[i], O_RDONLY) : -1;
        if (fd < 0) continue;
        char b[64];
        long n = p_read ? (long)p_read(fd, b, sizeof b - 1) : -1;
        if (p_close) p_close(fd);
        if (n <= 0) continue;
        b[n] = 0;
        int k = 0;
        while (k < n && b[k] != '\n' && b[k] != '\r' && k < cap - 1) { out[k] = b[k]; k++; }
        out[k] = 0;
        return 1;
    }
    out[0] = 0;
    return 0;
}

/* ---- dladdr image name ------------------------------------------------- */
typedef struct {
    const char *dli_fname;
    void *dli_fbase;
    const char *dli_sname;
    void *dli_saddr;
} ngp_dl_info;

static void log_symbol(const char *what, void *sym)
{
    lg_str("[NGP] "); lg_str(what); lg_str(" = "); lg_hex((unsigned long)sym);
    if (sym && p_dladdr) {
        ngp_dl_info di;
        p_memset(&di, 0, sizeof di);
        if (p_dladdr(sym, &di) && di.dli_fname) {
            lg_str("  in "); lg_str(di.dli_fname);
        } else {
            lg_str("  in (no image)");
        }
    }
    lg_flush();
}

/* ---- typed face ABI audit --------------------------------------------- */
static const char *const k_face_sels[] = {
    "PPTCreateFaceOfStyle:",
    "PPTFaceStyleForPPTFaceName:",
    "PPTFaceIndexForPPTFaceName:",
    "PPTFaceIndexForFaceStyle:",
    "PPTCurrentFaceStyle",
    "_selectFaceFromLibrary:",
    "_newFaceControllerForFace:withConfiguration:",
};
#define N_FACE_SELS (sizeof k_face_sels / sizeof k_face_sels[0])

#define NGP_MAX_CLASSES 20000
static void *g_classes[NGP_MAX_CLASSES];

static int str_eq(const char *a, const char *b)
{
    if (!a || !b) return 0;
    while (*a && *b) { if (*a != *b) return 0; a++; b++; }
    return *a == 0 && *b == 0;
}

static void abi_audit(void)
{
    lg_str("[NGP] ---- ObjC encoding audit (read-only; no method is invoked)"); lg_flush();
    void *fn = p_dlsym ? p_dlsym(RTLD_DEFAULT, "objc_getClassList") : 0;
    if (!fn) { lg_str("[NGP] objc_getClassList missing"); lg_flush(); return; }
    typedef int (*classlist_fn)(void **, int);
    classlist_fn getlist = (classlist_fn)fn;

    int n = getlist(0, 0);
    lg_kd("[NGP] class count ", n);
    if (n <= 0) return;
    if (n > NGP_MAX_CLASSES) n = NGP_MAX_CLASSES;
    int got = getlist(g_classes, n);
    lg_kd("[NGP] classes enumerated ", got);

    int found = 0;
    for (int i = 0; i < got; i++) {
        void *cls = g_classes[i];
        if (!cls || !p_class_copyMethodList) continue;
        unsigned int count = 0;
        void **methods = p_class_copyMethodList(cls, &count);
        if (!methods) continue;
        for (unsigned int k = 0; k < count; k++) {
            void *mname = p_method_getName ? p_method_getName(methods[k]) : 0;
            const char *name = (mname && p_sel_getName) ? p_sel_getName(mname) : 0;
            if (!name) continue;
            for (unsigned int s = 0; s < N_FACE_SELS; s++) {
                if (!str_eq(name, k_face_sels[s])) continue;
                const char *enc = p_method_getTypeEncoding ? p_method_getTypeEncoding(methods[k]) : 0;
                const char *cn = p_class_getName ? p_class_getName(cls) : 0;
                lg_str("[NGP] ABI "); lg_str(cn ? cn : "?");
                lg_str(" "); lg_str(name);
                lg_str(" enc="); lg_str(enc ? enc : "(null)");
                lg_flush();
                found++;
            }
        }
        if (p_free) p_free(methods);
    }
    lg_kd("[NGP] ABI methods found ", found);
}

/* ---- isolated EAGL / GLES probe --------------------------------------- */
static void *msg_id(void *obj, const char *sel)
{
    typedef void *(*fn)(void *, void *, ...);
    if (!obj || !p_objc_msgSend || !p_sel_registerName) return 0;
    return ((fn)p_objc_msgSend)(obj, p_sel_registerName(sel));
}

static void probe_api(int api, const char *label)
{
    lg_str("[NGP] ---- EAGL probe api="); lg_dec(api); lg_str(" ("); lg_str(label); lg_str(")");
    lg_flush();

    void *ecls = p_objc_getClass ? p_objc_getClass("EAGLContext") : 0;
    if (!ecls) { lg_str("[NGP] EAGLContext class missing"); lg_flush(); return; }

    typedef void *(*alloc_fn)(void *, void *, ...);
    typedef void *(*init_api_fn)(void *, void *, int);
    typedef signed char (*setcur_fn)(void *, void *, void *);
    typedef int (*int_fn)(void *, void *);
    typedef void *(*ptr_fn)(void *, void *);

    void *prev = msg_id(ecls, "currentContext");
    lg_str("[NGP] prior currentContext = "); lg_hex((unsigned long)prev); lg_flush();

    void *obj = ((alloc_fn)p_objc_msgSend)(ecls, p_sel_registerName("alloc"));
    lg_str("[NGP] alloc -> "); lg_hex((unsigned long)obj); lg_flush();
    if (!obj) return;

    /* The selector actually used is recorded, never assumed. */
    void *inst = ((init_api_fn)p_objc_msgSend)(obj, p_sel_registerName("initWithAPI:"), api);
    lg_str("[NGP] initWithAPI:"); lg_dec(api); lg_str(" -> "); lg_hex((unsigned long)inst);
    lg_flush();
    if (!inst) {
        lg_str("[NGP] context init returned nil; nothing further can be asked for this API");
        lg_flush();
        return;
    }

    signed char ok = ((setcur_fn)p_objc_msgSend)(ecls, p_sel_registerName("setCurrentContext:"), inst);
    lg_str("[NGP] setCurrentContext: BOOL = "); lg_dec(ok ? 1 : 0); lg_flush();

    void *now = msg_id(ecls, "currentContext");
    lg_str("[NGP] currentContext on this thread = "); lg_hex((unsigned long)now);
    lg_str(" matches="); lg_dec(now == inst ? 1 : 0); lg_flush();

    if (!p_objc_msgSend) return;
    lg_kd("[NGP] -API = ", ((int_fn)p_objc_msgSend)(inst, p_sel_registerName("API")));
    lg_kh("[NGP] -sharegroup = ", (unsigned long)((ptr_fn)p_objc_msgSend)(inst, p_sel_registerName("sharegroup")));

    if (p_glGetString) {
        lg_kv("[NGP] GL_VERSION ", p_glGetString(GL_VERSION));
        lg_kv("[NGP] GL_VENDOR ", p_glGetString(GL_VENDOR));
        lg_kv("[NGP] GL_RENDERER ", p_glGetString(GL_RENDERER));
        lg_kv("[NGP] GL_SHADING_LANGUAGE_VERSION ", p_glGetString(GL_SHADING_LANGUAGE_VERSION));
    } else {
        lg_str("[NGP] glGetString not resolved"); lg_flush();
    }
    if (p_glGetError) lg_kh("[NGP] glGetError = ", (unsigned long)p_glGetError());

    if (p_glCreateShader) {
        unsigned int sh = p_glCreateShader(GL_VERTEX_SHADER);
        lg_kh("[NGP] glCreateShader(VERTEX) = ", (unsigned long)sh);
        if (sh && p_glShaderSource && p_glCompileShader && p_glGetShaderiv) {
            /* A syntactically valid ES 1.00 vertex shader: if the stack can
             * compile anything at all, it must compile this. */
            static const char src[] =
                "attribute vec2 a_position;\n"
                "void main() { gl_Position = vec4(a_position, 0.0, 1.0); }\n";
            static const int len = (int)sizeof src - 1;
            const char *sp = src;
            p_glShaderSource(sh, 1, &sp, &len);
            p_glCompileShader(sh);
            int st = -1;
            p_glGetShaderiv(sh, GL_COMPILE_STATUS, &st);
            lg_kd("[NGP] COMPILE_STATUS = ", st);
            if (st != 1 && p_glGetShaderInfoLog) {
                char lg[256];
                int n = 0;
                lg[0] = 0;
                p_glGetShaderInfoLog(sh, (int)sizeof lg - 1, &n, lg);
                lg[sizeof lg - 1] = 0;
                lg_kv("[NGP] compile log: ", lg);
            }
        }
        if (p_glGetError) lg_kh("[NGP] glGetError after shader = ", (unsigned long)p_glGetError());
    } else {
        lg_str("[NGP] glCreateShader not resolved"); lg_flush();
    }

    /* Restore. Clearing when there was nothing before is the safe direction:
     * destroying a context this probe did not create would not be. */
    if (prev) {
        ((setcur_fn)p_objc_msgSend)(ecls, p_sel_registerName("setCurrentContext:"), prev);
        lg_str("[NGP] restored the previous context"); lg_flush();
    } else {
        ((setcur_fn)p_objc_msgSend)(ecls, p_sel_registerName("setCurrentContext:"), 0);
        lg_str("[NGP] cleared the current context (there was none before)"); lg_flush();
    }
}



/* ---- EAGL API surface audit (NG-03b) ----------------------------------
 * The seam decision in work order §6.4 depends on knowing exactly which methods
 * a client can call on an EAGLContext. This lists them from the runtime itself
 * rather than from a header, so inherited-vs-own is visible and nothing is
 * assumed. It only reads the method lists; no method is invoked. */
static void surface_audit(const char *clsname)
{
    if (!p_objc_getClass || !p_class_copyMethodList) return;
    void *cls = p_objc_getClass(clsname);
    lg_str("[NGP] class "); lg_str(clsname); lg_str(" -> ");
    lg_str(cls ? "present" : "MISSING"); lg_flush();
    if (!cls) return;

    unsigned int count = 0;
    void **methods = p_class_copyMethodList(cls, &count);
    lg_str("[NGP]   own instance methods = "); lg_dec((long)count); lg_flush();
    if (!methods) return;
    for (unsigned int i = 0; i < count; i++) {
        void *mn = p_method_getName ? p_method_getName(methods[i]) : 0;
        const char *name = (mn && p_sel_getName) ? p_sel_getName(mn) : 0;
        const char *enc = p_method_getTypeEncoding ? p_method_getTypeEncoding(methods[i]) : 0;
        lg_str("[NGP]   "); lg_str(clsname); lg_str(" "); lg_str(name ? name : "?");
        lg_str(" enc="); lg_str(enc ? enc : "(null)");
        lg_flush();
    }
    if (p_free) p_free(methods);
}

/* ---- IOKit reachability probe (NG-01b) --------------------------------
 * initWithAPI: returns nil for both API versions (F-001 UPDATE). The next
 * question is whether that is because the accelerator service cannot be reached
 * at all, or because the GL stack's own logic fails after a successful open.
 * This opens the service directly and logs the kern_return_t at each step; it
 * does NOT submit any command and does not touch the display. */
static void iokit_probe(void)
{
    lg_str("[NGP] ---- IOKit reachability (no command is submitted)"); lg_flush();
    if (!p_dlsym) return;
    unsigned (*matching)(const char *);
    unsigned (*getsvc)(unsigned, unsigned);
    int (*svcopen)(unsigned, unsigned, unsigned, unsigned *);
    unsigned (*taskself)(void);

    matching = (unsigned (*)(const char *))p_dlsym(RTLD_DEFAULT, "IOServiceMatching");
    getsvc = (unsigned (*)(unsigned, unsigned))p_dlsym(RTLD_DEFAULT, "IOServiceGetMatchingService");
    svcopen = (int (*)(unsigned, unsigned, unsigned, unsigned *))p_dlsym(RTLD_DEFAULT, "IOServiceOpen");
    taskself = (unsigned (*)(void))p_dlsym(RTLD_DEFAULT, "mach_task_self");
    if (!taskself) taskself = (unsigned (*)(void))p_dlsym(RTLD_DEFAULT, "mach_task_self_");
    if (!matching || !getsvc || !svcopen || !taskself) {
        lg_str("[NGP] IOKit entry points missing"); lg_flush();
        return;
    }
    lg_kh("[NGP] mach_task_self = ", (unsigned long)taskself());

    /* The kernel-side service the emulator registers, plus the names the stock
     * GL stack looks for. A zero here is a real observation about the namespace,
     * not a failure of this probe. */
    static const char *names[4] = {"AppleMBXDevice", "IOAcceleratorES",
                                   "IOAcceleratorESLegacy", "IOAccelerator"};
    for (int i = 0; i < 4; i++) {
        unsigned dict = matching(names[i]);
        lg_str("[NGP] IOServiceMatching("); lg_str(names[i]); lg_str(") -> ");
        lg_hex((unsigned long)dict); lg_flush();
        if (!dict) continue;
        unsigned svc = getsvc(0, dict);
        lg_str("[NGP]   service -> "); lg_hex((unsigned long)svc); lg_flush();
        if (!svc) continue;
        for (unsigned type = 0; type < 3; type++) {
            unsigned conn = 0;
            int kr = svcopen(svc, taskself(), type, &conn);
            lg_str("[NGP]   IOServiceOpen type="); lg_dec((long)type);
            lg_str(" kr="); lg_dec(kr);
            lg_str(" conn="); lg_hex((unsigned long)conn); lg_flush();
            /* No IOConnectCall* is issued on purpose: this probe only answers
             * "is the service reachable", it never drives the GPU. */
        }
    }
    lg_str("[NGP] ---- IOKit probe done"); lg_flush();
}

/* Declared here rather than included: the self-test links the portable core into
 * this dylib, and the probe only needs the entry point. */
extern int ng_guest_selftest(char *out, unsigned long cap);

static void *probe_thread(void *arg)
{
    (void)arg;
    /* Let the UI reach steady state: a probe run during launch says nothing
     * about a system that is actually up. */
    if (p_usleep) p_usleep(90u * 1000u * 1000u);

    char mode[64];
    int have = flag_mode(mode, sizeof mode);
    lg_str("[NGP] mode = "); lg_str(have ? mode : "(none)"); lg_flush();

    int do_abi = 1, do_gl = 1;
    if (have && mode[5] == 'a') do_gl = 0;
    if (have && mode[5] == 'g') do_abi = 0;

    if (do_abi) { surface_audit("EAGLContext"); surface_audit("CAEAGLLayer"); abi_audit(); }
    if (do_gl) iokit_probe();

    if (do_gl) {
        g_gles = p_dlopen ? p_dlopen("/System/Library/Frameworks/OpenGLES.framework/OpenGLES", RTLD_NOW) : 0;
        lg_str("[NGP] dlopen OpenGLES.framework/OpenGLES -> ");
        lg_str(g_gles ? "ok" : "null"); lg_flush();
        if (!g_gles && p_dlopen) {
            g_gles = p_dlopen("/System/Library/Frameworks/OpenGLES.framework/GLEngine.bundle/GLEngine", RTLD_NOW);
            lg_str("[NGP] dlopen GLEngine -> "); lg_str(g_gles ? "ok" : "null"); lg_flush();
        }
        if (g_gles && p_dlsym) {
            p_glGetString = (const char *(*)(unsigned int))p_dlsym(g_gles, "glGetString");
            p_glGetError = (unsigned int (*)(void))p_dlsym(g_gles, "glGetError");
            p_glCreateShader = (unsigned int (*)(unsigned int))p_dlsym(g_gles, "glCreateShader");
            p_glShaderSource = (void (*)(unsigned int, int, const char *const *, const int *))p_dlsym(g_gles, "glShaderSource");
            p_glCompileShader = (void (*)(unsigned int))p_dlsym(g_gles, "glCompileShader");
            p_glGetShaderiv = (void (*)(unsigned int, unsigned int, int *))p_dlsym(g_gles, "glGetShaderiv");
            p_glGetShaderInfoLog = (void (*)(unsigned int, int, int *, char *))p_dlsym(g_gles, "glGetShaderInfoLog");
            log_symbol("glGetString", (void *)p_glGetString);
            log_symbol("glCreateShader", (void *)p_glCreateShader);
            log_symbol("glCompileShader", (void *)p_glCompileShader);
            probe_api(EAGL_GLES2, "GLES2");
            probe_api(EAGL_GLES1, "GLES1");
        } else {
            lg_str("[NGP] OpenGLES could not be opened; no GL probe possible"); lg_flush();
        }
    }

    /* Run the NanoGLES software path on this very architecture. This is the
     * work-order §15.1 feasibility deliverable: our own code, compiled for
     * armv7k, producing real pixels inside the guest. */
    {
        static char st[256];
        st[0] = 0;
        int bad = ng_guest_selftest(st, sizeof st - 1);
        st[sizeof st - 1] = 0;
        lg_kd("[NGP] ---- NanoGLES self-test failures ", bad);
        lg_str("[NGP] "); lg_str(st); lg_flush();
    }

    lg_str("[NGP] ---- probe complete"); lg_flush();
    if (g_log >= 0 && p_close) { p_close(g_log); g_log = -1; }
    return 0;
}

/* ---- constructor ------------------------------------------------------- */
__attribute__((constructor)) static void ng_probe_init(void)
{
    p_dlsym = dlsym;

    p_dlopen = (void *(*)(const char *, int))p_dlsym(RTLD_DEFAULT, "dlopen");
    p_open = (int (*)(const char *, int, ...))p_dlsym(RTLD_DEFAULT, "open");
    p_write = (long (*)(int, const void *, unsigned long))p_dlsym(RTLD_DEFAULT, "write");
    p_close = (int (*)(int))p_dlsym(RTLD_DEFAULT, "close");
    p_read = (int (*)(int, void *, unsigned long))p_dlsym(RTLD_DEFAULT, "read");
    p_pthread_create = (int (*)(void *, const void *, void *(*)(void *), void *))p_dlsym(RTLD_DEFAULT, "pthread_create");
    p_usleep = (int (*)(unsigned int))p_dlsym(RTLD_DEFAULT, "usleep");
    p_getpid = (int (*)(void))p_dlsym(RTLD_DEFAULT, "getpid");
    p_memset = (void *(*)(void *, int, unsigned long))p_dlsym(RTLD_DEFAULT, "memset");
    p_objc_getClass = (void *(*)(const char *))p_dlsym(RTLD_DEFAULT, "objc_getClass");
    p_sel_registerName = (void *(*)(const char *))p_dlsym(RTLD_DEFAULT, "sel_registerName");
    p_sel_getName = (const char *(*)(void *))p_dlsym(RTLD_DEFAULT, "sel_getName");
    p_objc_msgSend = (void *(*)(void))p_dlsym(RTLD_DEFAULT, "objc_msgSend");
    p_class_getName = (const char *(*)(void *))p_dlsym(RTLD_DEFAULT, "class_getName");
    p_class_copyMethodList = (void **(*)(void *, unsigned int *))p_dlsym(RTLD_DEFAULT, "class_copyMethodList");
    p_method_getTypeEncoding = (const char *(*)(void *))p_dlsym(RTLD_DEFAULT, "method_getTypeEncoding");
    p_method_getName = (void *(*)(void *))p_dlsym(RTLD_DEFAULT, "method_getName");
    p_free = (void (*)(void *))p_dlsym(RTLD_DEFAULT, "free");
    p_dladdr = (int (*)(const void *, void *))p_dlsym(RTLD_DEFAULT, "dladdr");

    if (!p_open || !p_write) return;

    /* Opt-in. With no flag file this constructor does nothing at all. */
    char mode[64];
    if (!flag_mode(mode, sizeof mode)) return;
    if (mode[0] != 'n' || mode[1] != 'g' || mode[2] != 'l' || mode[3] != 'e' || mode[4] != 's')
        return;

    g_log = p_open("/var/mobile/ng_probe.log", O_WRONLY | O_CREAT | O_TRUNC, 0644);
    g_con = p_open("/dev/console", O_WRONLY, 0);
    lg_kd("[NGP] ng_probe active, pid ", p_getpid ? p_getpid() : -1);

    if (p_pthread_create) {
        unsigned long tid[4] = {0, 0, 0, 0};
        p_pthread_create(tid, 0, probe_thread, 0);
    }
}
