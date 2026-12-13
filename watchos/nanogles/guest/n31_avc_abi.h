/*
 * n31_avc_abi.h - user-space interface of the N31Avc service (H.264 engine at 0x38f00000).
 * Shared by the kernel (N31AvcService.cpp) and user space (nanogles/guest/ng_avc.c).
 *
 * Open: IOServiceGetMatchingService(IOServiceMatching("N31Avc")), IOServiceOpen(type 0).
 *  sel 0 DECODE  scalar in  {width, height, nal_length_size}
 *                struct in  one access unit (or SPS/PPS): NAL units, each preceded by its
 *                           length in nal_length_size (1, 2 or 4) big-endian bytes, as in
 *                           an avcC sample; at most N31_AVC_MAX_IN bytes
 *                struct out the picture as NV12 when a slice was decoded: Y rows of
 *                           W = (width + 15) & ~15 bytes, H = (height + 15) & ~15 rows, then
 *                           H / 2 rows of interleaved Cb Cr, W bytes each (W * H * 3 / 2)
 *                scalar out {slices decoded, status bits OR-ed over the slices (1 = done)}
 *  Synchronous and serialized: the engine decodes one stream at a time.
 */
#ifndef N31_AVC_ABI_H
#define N31_AVC_ABI_H
#include <stdint.h>

#define N31_AVC_SEL_DECODE 0u
#define N31_AVC_MAX_W      320u
#define N31_AVC_MAX_H      448u
#define N31_AVC_MAX_IN     (128u * 1024u)
#define N31_AVC_ST_DONE    1u

#endif
