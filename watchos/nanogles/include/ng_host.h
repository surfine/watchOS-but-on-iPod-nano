/* ng_host.h — factory for the host reference backend. */
#ifndef NG_HOST_H
#define NG_HOST_H

#include "ng_backend.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Returns an owned backend or NULL when the host has no usable GLES2 stack.
 * The strings the backend reports come from the real implementation; see
 * ng_backend_gl_version(). */
ng_backend *ng_host_create(void);
void ng_host_destroy(ng_backend *b);

#ifdef __cplusplus
}
#endif
#endif /* NG_HOST_H */
