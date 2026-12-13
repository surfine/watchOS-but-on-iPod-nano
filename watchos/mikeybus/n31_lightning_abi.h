/*
 * n31_lightning_abi.h - user-space interface of the N31Lightning service
 * (TriStar I2C1 0x1a + CS42L81 MikeyBus + CS46L05 Lightning EarPods).
 *
 * Boot-arg: n31_lightning=1 (off by default).
 * CS46L05 sequences reference nfzerox/nano7-untethered earpods.c (MIT),
 * Copyright (c) 2026 nfzerox. No Apple binary blobs included.
 */
#ifndef N31_LIGHTNING_ABI_H
#define N31_LIGHTNING_ABI_H

#include <stdint.h>

#define N31_LN_SEL_GET_STATE    0u /* scalar out: {state, tx_seq, attaches, detaches, btn_events, vol_ana, vol_dig, active_route} */
#define N31_LN_SEL_LOAD_EP11    1u /* struct in: 149-byte user-provided ep11 blob */
#define N31_LN_SEL_SET_VOL      2u /* scalar in: {vol, max_vol} -> scalar out: {ana, dig} */
#define N31_LN_SEL_FORCE_POLL   3u /* trigger immediate state-machine tick */

#define N31_LN_EP11_LEN         149u

enum {
    N31_LN_STATE_IDLE       = 0,
    N31_LN_STATE_DETECTED   = 1,
    N31_LN_STATE_ID         = 2,
    N31_LN_STATE_LINK_UP    = 3,
    N31_LN_STATE_CONFIGURED = 4,
    N31_LN_STATE_STREAMING  = 5,
    N31_LN_STATE_VBUS       = 6,
};

#endif /* N31_LIGHTNING_ABI_H */
