/* ng_soft.h — factory for the NanoGLES software backend (minimal subset). */
#ifndef NG_SOFT_H
#define NG_SOFT_H

#include "ng_backend.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Returns an owned software backend or NULL. It implements a documented subset
 * (colour FBO clear/readback); every other op answers NG_UNSUPPORTED. */
ng_backend *ng_soft_create(void);
void ng_soft_destroy(ng_backend *b);

#ifdef __cplusplus
}
#endif
#endif /* NG_SOFT_H */
