/* Host stub of QEMU's migration/vmstate.h: enough types and macros for the
 * vmstate_mbxr initializer in nano7_mbxr.c to compile. Nothing here saves
 * or loads state; the field list only records names. */
#ifndef MBXHOST_MIGRATION_VMSTATE_H
#define MBXHOST_MIGRATION_VMSTATE_H
#include <stdbool.h>

typedef struct VMStateField {
    const char *name;
    bool (*validate)(void *opaque, int version_id);
} VMStateField;

typedef struct VMStateDescription {
    const char *name;
    int version_id;
    int minimum_version_id;
    int (*pre_save)(void *opaque);
    int (*post_load)(void *opaque, int version_id);
    const VMStateField *fields;
} VMStateDescription;

#define MBXHOST_VMF(f) { .name = #f }
#define VMSTATE_UINT32(f, s) MBXHOST_VMF(f)
#define VMSTATE_INT32(f, s) MBXHOST_VMF(f)
#define VMSTATE_BOOL(f, s) MBXHOST_VMF(f)
#define VMSTATE_UINT32_ARRAY(f, s, n) MBXHOST_VMF(f)
#define VMSTATE_UINT32_2DARRAY(f, s, n, m) MBXHOST_VMF(f)
#define VMSTATE_BUFFER_UNSAFE(f, s, v, sz) MBXHOST_VMF(f)
#define VMSTATE_VBUFFER_UINT32(f, s, v, test, szf) MBXHOST_VMF(f)
#define VMSTATE_VALIDATE(n, fn) { .name = (n), .validate = (fn) }
#define VMSTATE_END_OF_LIST() { .name = NULL }
#endif
