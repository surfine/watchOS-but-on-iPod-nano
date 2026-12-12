/*
 * n31_blit_abi.h - user-space interface of the N31Blit service (0x39000000 2D blitter).
 * Shared by the kernel (patch 0031, N31BlitService.cpp) and user space (NanoGLES, ng_blit.c).
 * Keep this copy identical to the one in watchos/patches/0031-n31-blit-userclient.patch.
 *
 * Open: IOServiceGetMatchingService(IOServiceMatching("N31Blit")), IOServiceOpen(type 0).
 *  sel 0 ALLOC   scalar in {w, h}      -> scalar out {handle, stride_px}
 *                then IOConnectMapMemory(type = handle) maps the buffer (cached, ARGB8888,
 *                physically contiguous, zero filled).
 *  sel 1 SUBMIT  struct in n31_blit_op[n] (n <= N31_BLIT_MAX_OPS) -> scalar out {ops done}
 *                Synchronous. The kernel cleans the touched buffers from the data cache
 *                before the blits and invalidates the destinations after.
 *  sel 2 FREE    scalar in {handle}
 * Channel order does not matter for fill and copy; for OVER the alpha must be the top byte
 * of each 32-bit pixel (RGBA bytes in memory qualify) and the source must be premultiplied.
 */
#ifndef N31_BLIT_ABI_H
#define N31_BLIT_ABI_H
#include <stdint.h>

#define N31_BLIT_SEL_ALLOC  0u
#define N31_BLIT_SEL_SUBMIT 1u
#define N31_BLIT_SEL_FREE   2u
#define N31_BLIT_MAX_BUFS   6u
#define N31_BLIT_MAX_DIM    1024u
#define N31_BLIT_MAX_OPS    64u

#define N31_BLIT_FILL 1u   /* dst rect = color */
#define N31_BLIT_COPY 2u   /* dst rect = src rect */
#define N31_BLIT_OVER 3u   /* dst rect = src + dst * (1 - src.a), premultiplied */

typedef struct n31_blit_op {
	uint32_t op;
	uint32_t src, sx, sy;   /* src handle; unused for FILL */
	uint32_t dst, dx, dy;
	uint32_t w, h;
	uint32_t color;         /* FILL only: the 32-bit pixel value to store */
} n31_blit_op;               /* 40 bytes */

#endif
