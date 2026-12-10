/* Inserted into 8.2 Sightglass.
 * -[SKUIApplication init] blocks inside +[AVSystemController sharedAVSystemController]
 * waiting on mediaserverd. Returning nil makes init itself return nil, so run is
 * never called. Return a dummy that answers the two getters init calls next. */
typedef void *(*n31_imp)(void *, void *, ...);
typedef void *n31_class;
typedef void *n31_sel;
typedef void *n31_id;

static int (*p_open)(const char *, int, ...);
static long (*p_write)(int, const void *, unsigned long);
static int (*p_close)(int);

static void logl(const char *s)
{
    unsigned long n = 0;
    int fd;
    if (!p_write)
        return;
    while (s[n])
        n++;
    /* launchd already attached StandardErrorPath to fd 2. */
    p_write(2, s, n);
    if (!p_open || !p_close)
        return;
    fd = p_open("/private/var/logs/sgav.txt", 0x209, 0644);
    if (fd >= 0) {
        p_write(fd, s, n);
        p_close(fd);
    }
}

static n31_id getvol(n31_id self, n31_sel sel, float *vol, n31_id *name)
{
    (void)self;
    (void)sel;
    if (vol)
        *vol = 0.f;
    if (name)
        *name = 0;
    logl("sgav vol\n");
    return (n31_id)1;
}

static n31_id getmuted(n31_id self, n31_sel sel, signed char *muted)
{
    (void)self;
    (void)sel;
    if (muted)
        *muted = 0;
    logl("sgav muted\n");
    return (n31_id)1;
}

static n31_id g_dummy;
static n31_imp g_orig_run;

static n31_id shared_av(n31_id self, n31_sel sel)
{
    (void)self;
    (void)sel;
    logl("sgav shared\n");
    return g_dummy;
}

static n31_id hooked_run(n31_id self, n31_sel sel)
{
    logl("sgav run\n");
    if (!g_orig_run)
        return self;
    return g_orig_run(self, sel);
}

__attribute__((constructor))
static void n31_av_init(void)
{
    void *objc;
    n31_class av, ns, stub, sk;
    void *method;
    n31_class (*getClass)(const char *);
    n31_sel (*selreg)(const char *);
    n31_class (*allocate)(n31_class, const char *, unsigned long);
    void (*regpair)(n31_class);
    int (*addMethod)(n31_class, n31_sel, n31_imp, const char *);
    void *(*getClassMethod)(n31_class, n31_sel);
    void *(*getInstMethod)(n31_class, n31_sel);
    n31_imp (*setImp)(void *, n31_imp);
    n31_id (*msgSend)(n31_id, n31_sel, ...);

    extern void *dlopen(const char *, int);
    extern void *dlsym(void *, const char *);
    extern int open(const char *, int, ...);
    extern long write(int, const void *, unsigned long);
    extern int close(int);

    p_open = open;
    p_write = write;
    p_close = close;
    logl("sgav ctor\n");

    objc = dlopen("/usr/lib/libobjc.A.dylib", 1);
    if (!objc) {
        logl("sgav no objc\n");
        return;
    }
    getClass = dlsym(objc, "objc_getClass");
    selreg = dlsym(objc, "sel_registerName");
    allocate = dlsym(objc, "objc_allocateClassPair");
    regpair = dlsym(objc, "objc_registerClassPair");
    addMethod = dlsym(objc, "class_addMethod");
    getClassMethod = dlsym(objc, "class_getClassMethod");
    getInstMethod = dlsym(objc, "class_getInstanceMethod");
    setImp = dlsym(objc, "method_setImplementation");
    msgSend = dlsym(objc, "objc_msgSend");
    if (!getClass || !selreg || !allocate || !regpair || !addMethod ||
        !getClassMethod || !getInstMethod || !setImp || !msgSend) {
        logl("sgav missing objc sym\n");
        return;
    }

    logl("sgav dlopen celestial\n");
    dlopen("/System/Library/PrivateFrameworks/Celestial.framework/Celestial", 1);
    logl("sgav dlopen skank\n");
    dlopen("/System/Library/PrivateFrameworks/SkankKit.framework/SkankKit", 1);

    ns = getClass("NSObject");
    av = getClass("AVSystemController");
    if (!ns || !av) {
        logl(!ns ? "sgav no NSObject\n" : "sgav class missing\n");
        return;
    }
    stub = allocate(ns, "N31AVStub", 0);
    if (!stub) {
        logl("sgav alloc class failed\n");
        return;
    }
    addMethod(stub, selreg("getActiveCategoryVolume:andName:"), (n31_imp)getvol, "c16@0:4^f8^@12");
    addMethod(stub, selreg("getActiveCategoryMuted:"), (n31_imp)getmuted, "c12@0:4^c8");
    regpair(stub);
    g_dummy = msgSend(msgSend((n31_id)stub, selreg("alloc")), selreg("init"));
    if (!g_dummy) {
        logl("sgav dummy nil\n");
        return;
    }
    method = getClassMethod(av, selreg("sharedAVSystemController"));
    if (!method) {
        logl("sgav no class method\n");
        return;
    }
    setImp(method, (n31_imp)shared_av);
    logl("sgav hooked sharedAVSystemController\n");

    sk = getClass("SKUIApplication");
    method = sk ? getInstMethod(sk, selreg("run")) : 0;
    if (!method) {
        logl("sgav no run\n");
        return;
    }
    g_orig_run = setImp(method, (n31_imp)hooked_run);
    logl("sgav hooked run\n");
}
