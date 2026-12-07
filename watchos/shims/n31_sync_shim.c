/*
 * n31_sync_shim.c -> /usr/lib/libn31sync.dylib
 *
 * Tier 2 device-side disguise & USB sync shim for watchOS 2.1 on iPod nano 7G:
 *   1. Interposes MGCopyAnswer inside lockdownd.watch so USB Host (Finder /
 *      AMPDeviceDiscoveryAgent / iTunes) sees DeviceClass="iPod",
 *      ProductType="iPod7,1", WatchCompanionCapability=false.
 *   2. Swizzles ATDeviceSettings & ATDeviceService inside atc so AirTraffic
 *      starts ATLockdownListener("com.apple.atc" / "com.apple.atc2") for USB
 *      sync instead of Bluetooth-only Companion IDS, and disables Grappa/FairPlay.
 */
#include <stdint.h>

extern void *dlopen(const char *, int);
extern void *dlsym(void *, const char *);
extern void *MGCopyAnswer(void *prop);

typedef struct {
    const void *replacement;
    const void *replacee;
} dyld_interpose_t;

#define DYLD_INTERPOSE(_replacement, _replacee) \
    __attribute__((used)) static const dyld_interpose_t _interpose_##_replacee \
    __attribute__((section("__DATA,__interpose"))) = { \
        (const void *)(unsigned long)&_replacement, \
        (const void *)(unsigned long)&_replacee \
    };

static void *(*p_CFStringCreateWithCString)(void *, const char *, uint32_t);
static int (*p_CFStringCompare)(void *, void *, unsigned long);
static void (*p_CFRelease)(void *);
static void **p_kCFBooleanFalse;
static const char *(*p_getprogname)(void);

static void *(*p_objc_getClass)(const char *);
static void *(*p_sel_registerName)(const char *);
static void *(*p_class_getInstanceMethod)(void *, void *);
static void *(*p_method_getImplementation)(void *);
static void *(*p_method_setImplementation)(void *, void *);
static void *(*p_objc_msgSend)(void *, void *, ...);

static void *g_kDeviceClass;
static void *g_kProductType;
static void *g_kWatchCap;
static void *g_kSupportsWifi;
static void *g_vIPod;
static void *g_vProductType;
static int g_is_lockdownd = -1;

static void ensure_cf(void)
{
    static int inited = 0;
    if (inited) return;
    inited = 1;
    void *hcf = dlopen("/System/Library/Frameworks/CoreFoundation.framework/CoreFoundation", 2);
    p_CFStringCreateWithCString = dlsym(hcf ? hcf : (void *)-2, "CFStringCreateWithCString");
    p_CFStringCompare = dlsym(hcf ? hcf : (void *)-2, "CFStringCompare");
    p_CFRelease = dlsym(hcf ? hcf : (void *)-2, "CFRelease");
    p_kCFBooleanFalse = dlsym(hcf ? hcf : (void *)-2, "kCFBooleanFalse");
    p_getprogname = dlsym((void *)-2, "getprogname");
    if (p_CFStringCreateWithCString) {
        g_kDeviceClass = p_CFStringCreateWithCString(0, "DeviceClass", 0x08000100u);
        g_kProductType = p_CFStringCreateWithCString(0, "ProductType", 0x08000100u);
        g_kWatchCap = p_CFStringCreateWithCString(0, "WatchCompanionCapability", 0x08000100u);
        g_kSupportsWifi = p_CFStringCreateWithCString(0, "SupportsWifi", 0x08000100u);
        g_vIPod = p_CFStringCreateWithCString(0, "iPod", 0x08000100u);
        g_vProductType = p_CFStringCreateWithCString(0, "iPod7,1", 0x08000100u);
    }
    if (p_getprogname) {
        const char *pn = p_getprogname();
        if (pn && pn[0] == 'l' && pn[1] == 'o' && pn[2] == 'c' && pn[3] == 'k') {
            g_is_lockdownd = 1;
        } else {
            g_is_lockdownd = 0;
        }
    }
}

static int cfstr_eq(void *a, void *b)
{
    return (a && b && p_CFStringCompare) ? (p_CFStringCompare(a, b, 0) == 0) : 0;
}

static void *hook_MGCopyAnswer(void *prop)
{
    ensure_cf();
    if (g_is_lockdownd == 1 && prop) {
        if (cfstr_eq(prop, g_kDeviceClass) && g_vIPod) {
            return p_CFStringCreateWithCString(0, "iPod", 0x08000100u);
        }
        if (cfstr_eq(prop, g_kProductType) && g_vProductType) {
            return p_CFStringCreateWithCString(0, "iPod7,1", 0x08000100u);
        }
        if ((cfstr_eq(prop, g_kWatchCap) || cfstr_eq(prop, g_kSupportsWifi)) && p_kCFBooleanFalse) {
            return *p_kCFBooleanFalse;
        }
    }
    return MGCopyAnswer(prop);
}
DYLD_INTERPOSE(hook_MGCopyAnswer, MGCopyAnswer)

static int hook_ret0(void *self, void *cmd)
{
    (void)self;
    (void)cmd;
    return 0;
}

static void *(*orig_at_init)(void *, void *);
static void *hook_at_init(void *self, void *cmd)
{
    void *res = orig_at_init ? orig_at_init(self, cmd) : self;
    if (!res) return 0;
    void *llCls = p_objc_getClass("ATLockdownListener");
    if (llCls && p_CFStringCreateWithCString) {
        const char *svcs[2] = {"com.apple.atc", "com.apple.atc2"};
        for (int i = 0; i < 2; i++) {
            void *sname = p_CFStringCreateWithCString(0, svcs[i], 0x08000100u);
            void *alloc = p_objc_msgSend(llCls, p_sel_registerName("alloc"));
            void *lst = p_objc_msgSend(alloc, p_sel_registerName("initWithServiceName:"), sname);
            if (lst) {
                p_objc_msgSend(lst, p_sel_registerName("setDelegate:"), res);
                p_objc_msgSend(res, p_sel_registerName("addListener:"), lst);
            }
            if (sname && p_CFRelease) p_CFRelease(sname);
        }
    }
    return res;
}

static void swizzle(void *cls, const char *name, void **orig, void *hook)
{
    if (!cls) return;
    void *sel = p_sel_registerName(name);
    void *m = p_class_getInstanceMethod(cls, sel);
    if (!m) return;
    if (orig) *orig = p_method_getImplementation(m);
    p_method_setImplementation(m, hook);
}

__attribute__((constructor)) static void n31_sync_shim_init(void)
{
    ensure_cf();
    if (!p_getprogname) return;
    const char *pn = p_getprogname();
    if (!pn) return;
    /* Only install AirTraffic hooks inside atc */
    if (pn[0] == 'a' && pn[1] == 't' && pn[2] == 'c' && pn[3] == '\0') {
        void *ho = dlopen("/usr/lib/libobjc.A.dylib", 2);
        p_objc_getClass = dlsym(ho, "objc_getClass");
        p_sel_registerName = dlsym(ho, "sel_registerName");
        p_class_getInstanceMethod = dlsym(ho, "class_getInstanceMethod");
        p_method_getImplementation = dlsym(ho, "method_getImplementation");
        p_method_setImplementation = dlsym(ho, "method_setImplementation");
        p_objc_msgSend = dlsym(ho, "objc_msgSend");
        if (!p_objc_getClass) return;

        dlopen("/System/Library/PrivateFrameworks/AirTrafficDevice.framework/AirTrafficDevice", 2);
        void *dsCls = p_objc_getClass("ATDeviceSettings");
        swizzle(dsCls, "isDeviceLinkClient", 0, (void *)hook_ret0);
        swizzle(dsCls, "useNetServicesConnection", 0, (void *)hook_ret0);
        swizzle(dsCls, "grappaEnabled", 0, (void *)hook_ret0);
        swizzle(dsCls, "fairPlayEnabled", 0, (void *)hook_ret0);

        void *svcCls = p_objc_getClass("ATDeviceService");
        swizzle(svcCls, "init", (void **)&orig_at_init, (void *)hook_at_init);
    }
}
