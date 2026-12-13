/*
 * n31_adsp_abi.h - user-space interface of the N31Adsp service (S5L8740 ADSP
 * at 0x38500000, IRQ 18, IRAM mailbox 0x22038000 / 0x2203ff00).
 *
 * Shared by the kernel (N31AdspService.cpp) and user-space callers / tests.
 * Boot-arg: n31_adsp=1 (off by default).
 */
#ifndef N31_ADSP_ABI_H
#define N31_ADSP_ABI_H

#include <stdint.h>

#define N31_ADSP_SEL_CONFIG     0u /* in: {codec_type(2=MP3,0=AAC), rate_hz, channels} */
#define N31_ADSP_SEL_DECODE     1u /* struct in: compressed frame; struct out: s16le PCM; scalar out: {pcm_bytes, status, ready} */
#define N31_ADSP_SEL_LOAD_FW    2u /* scalar in: {iram_offset}; struct in: user-provided DSP fw chunk */
#define N31_ADSP_SEL_RESET      3u /* stop port 4 and reset state */
#define N31_ADSP_SEL_STATS      4u /* scalar out: {decoded, need_more, timeouts, recoveries} */

#define N31_ADSP_TYPE_AAC       0u
#define N31_ADSP_TYPE_MP3       2u

#define N31_ADSP_MAX_IN         (16u * 1024u)
#define N31_ADSP_MAX_OUT        (8u * 1024u) /* up to 2048 stereo s16 samples */
#define N31_ADSP_FW_CHUNK_MAX   (16u * 1024u)

#define N31_ADSP_STATUS_OK      0u
#define N31_ADSP_STATUS_MORE    2u /* MP3 bit reservoir / need more input */

#endif /* N31_ADSP_ABI_H */
