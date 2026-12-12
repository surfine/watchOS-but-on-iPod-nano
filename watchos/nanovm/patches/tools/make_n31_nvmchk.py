#!/usr/bin/env python3
"""NanoVM patch 0003 (debug only, on top of 0001): correctness self-checks for the zpool pager.

    python3 -I make_n31_nvmchk.py <copy>/xnu       (the copy must already carry 0001)

boot-args (all default off, so the kernel behaves exactly like 0001 without them):
  nvm_zcheck=1   page-out: decode the just-stored object again and memcmp it with the source
                 page (counted only when the page was not re-dirtied meanwhile); remember a
                 CRC32 of the source per entry. page-in: CRC32 of the decoded page must match.
  nvm_zfail=N    fault injection: every N-th pool page allocation (zp_grab) fails, so stores
                 and compaction meet ENOSPC on purpose.
Counters print as "[NVM-CHK] ..." every 512 page-outs and on every mismatch.
"""
import os, sys
x = os.path.abspath(sys.argv[1])
if "nano7-watchos" in x:
    sys.exit("refusing to patch a live tree")
p = os.path.join(x, "osfmk/vm/n31_zpager.c"); s = open(p).read()
assert "nvm_zpool" in s, "apply 0001 first"
def rep(a, b):
    global s
    if s.count(a) != 1: sys.exit("anchor %dx: %r" % (s.count(a), a[:70]))
    s = s.replace(a, b)

rep('''static void *zp_grab(void *ctx)
{
    (void)ctx;
''', '''/* ---- NanoVM 0003: self-checks (boot-args nvm_zcheck, nvm_zfail) ---- */
extern uint32_t crc32(uint32_t crc, const void *buf, size_t size);
static uint32_t  gChkOn, gChkFailN, gChkGrabs, gChkGrabFail;
static uint32_t *gChkCrc;                 /* per entry, ZENTRY_MAX */
static uint8_t   gChkBuf[4096], gChkLoad[4096];   /* store-time decode, under gZpCompLock (not gLoadTmp: page-in owns that) */
static struct { uint32_t st_ok, st_bad, st_skip_dirty, st_fail, pi_ok, pi_bad, pi_miss, pi_err, kept_dirty; } gChk;
static void nvm_chk_print(const char *why)
{
    kprintf("[NVM-CHK] %s on=%u failN=%u grabs=%u grabfail=%u st_ok=%u st_bad=%u st_skipdirty=%u st_fail=%u kept_dirty=%u pi_ok=%u pi_bad=%u pi_miss=%u pi_err=%u slots=%u pool=%u meta=%u\\n",
            why, gChkOn, gChkFailN, gChkGrabs, gChkGrabFail, gChk.st_ok, gChk.st_bad, gChk.st_skip_dirty,
            gChk.st_fail, gChk.kept_dirty, gChk.pi_ok, gChk.pi_bad, gChk.pi_miss, gChk.pi_err,
            gZp.st.slots_live, gZp.st.pool_pages, gZp.st.meta_pages);
}

static void *zp_grab(void *ctx)
{
    (void)ctx;
    if (gChkFailN) {
        if (++gChkGrabs % gChkFailN == 0u) { gChkGrabFail++; return NULL; }
    }
''')

# page-in: verify CRC of the decoded page against the one recorded at page-out
rep('''        uint32_t handle = gEntries[ei].handle;
        clen_in = nvm_zpool_load(&gZp, handle - 1u, gLoadTmp, &codec, &fill);''',
'''        uint32_t handle = gEntries[ei].handle;
        chk_crc = gChkCrc ? gChkCrc[ei] : 0u;
        clen_in = nvm_zpool_load(&gZp, handle - 1u, gLoadTmp, &codec, &fill);''')
rep('''    int32_t clen_in = -1;

    lck_mtx_lock(&gZpLoadLock);''', '''    int32_t clen_in = -1;
    uint32_t chk_crc = 0u;

    lck_mtx_lock(&gZpLoadLock);''')
rep('''        if (decomp_rc == 4096)
            gZpStats.pageins++;   /* page-ins are serialised by gZpLoadLock */
    }''', '''        if (decomp_rc == 4096)
            gZpStats.pageins++;   /* page-ins are serialised by gZpLoadLock */
    }
    if (gChkOn) {
        if (decomp_rc == 4096) {
            if (crc32(0u, dst, 4096u) == chk_crc) gChk.pi_ok++;
            else { gChk.pi_bad++; kprintf("[NVM-CHK] page-in CRC mismatch obj=%u pg=%u\\n", zp->obj_id, page_idx); nvm_chk_print("bad"); }
        } else if (decomp_rc == 0) gChk.pi_miss++;
        else gChk.pi_err++;
    }''')

# page-out: decode-and-compare right after the store, record CRC per entry
rep('''                } else if (new_handle != 0u) {
                    if (existing != ZNONE) {''', '''                } else if (new_handle != 0u) {
                    uint32_t chk_c = 0u;
                    if (gChkOn) {
                        uint32_t f2 = 0u; enum nvm_codec c2 = NVM_C_RAW;
                        int32_t l2 = nvm_zpool_load(&gZp, new_handle - 1u, gChkLoad, &c2, &f2);
                        int ok = 0;
                        if (l2 >= 0 && c2 == NVM_C_SAME) { uint32_t *w = (uint32_t *)gChkBuf; for (uint32_t q = 0; q < 1024u; q++) w[q] = f2; ok = 1; }
                        else if (l2 == 4096 && c2 == NVM_C_RAW) { memcpy(gChkBuf, gChkLoad, 4096u); ok = 1; }
                        else if (l2 > 0 && c2 == NVM_C_LZ4) ok = (n31_lz4_decompress_4k(gChkLoad, (uint32_t)l2, gChkBuf) == 4096);
                        chk_c = crc32(0u, src, 4096u);
                        if (ok && memcmp(gChkBuf, src, 4096u) == 0) gChk.st_ok++;
                        else if (pmap_is_modified(pnum)) gChk.st_skip_dirty++;
                        else { gChk.st_bad++; kprintf("[NVM-CHK] store round-trip mismatch obj=%u pg=%u codec=%d len=%d\\n", zp->obj_id, page_idx, (int)c2, (int)l2); nvm_chk_print("bad"); }
                        if ((gChk.st_ok & 511u) == 0u) nvm_chk_print("tick");
                    }
                    if (existing != ZNONE) {
                        if (gChkCrc) gChkCrc[existing] = chk_c;''')
rep('''                        e->handle = new_handle;
''', '''                        e->handle = new_handle;
                        if (gChkCrc) gChkCrc[ei] = chk_c;
''')
# a store that could not be placed keeps the page resident and dirty: count it
rep('''                    gZpStats.pageouts++;
                    stored = TRUE;
                } else {
                    gZpStats.incomp_skips++;
                }''', '''                    gZpStats.pageouts++;
                    stored = TRUE;
                } else {
                    gZpStats.incomp_skips++;
                    if (gChkOn && (codec == NVM_C_SAME || payload != NULL)) { gChk.st_fail++; gChk.kept_dirty++; }
                }''')

# init: read boot-args, allocate the CRC table only when checking
rep('''    static const struct nvm_page_ops kZpOps = { zp_grab, zp_release, NULL };''',
'''    PE_parse_boot_argn("nvm_zcheck", &gChkOn, sizeof(gChkOn));
    PE_parse_boot_argn("nvm_zfail", &gChkFailN, sizeof(gChkFailN));
    if (gChkOn) {
        gChkCrc = (uint32_t *)kalloc(ZENTRY_MAX * sizeof(uint32_t));
        if (gChkCrc) bzero(gChkCrc, ZENTRY_MAX * sizeof(uint32_t)); else gChkOn = 0u;
    }
    if (gChkOn || gChkFailN) nvm_chk_print("init");
    static const struct nvm_page_ops kZpOps = { zp_grab, zp_release, NULL };''')
open(p, "w").write(s)
print("0003 applied")
