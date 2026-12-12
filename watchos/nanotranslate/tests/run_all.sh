#!/bin/bash
# Rebuild the three prototype translations and run every differential test.
#   bash tests/run_all.sh [--slide 0xadc8000] [CACHE]   (default: watchOS 2.2.2 13V604 armv7k cache)
# --slide maps the shared cache at +SLIDE in both machines (slide info applied to
# __DATA, slide relocations to the blob, stubs at +SLIDE). The standalone dyld test
# and the lowering fuzz do not use the cache and always run at slide 0.
set -uo pipefail
cd "$(dirname "$0")/.."
SLIDE=0
if [ "${1:-}" = "--slide" ]; then SLIDE="$2"; shift 2; fi
export NT_SLIDE="$SLIDE"
echo "cache slide: $SLIDE"
C="${1:-${NT_DSC:?pass the watchOS 2.2.2 dyld_shared_cache_armv7k path, or set NT_DSC}}"
PY=.venv/bin/python
$PY tools/ntc.py --cache "$C" --image /usr/lib/libz.1.dylib --roots _adler32,_crc32 --out build/libz
$PY tools/ntc.py --cache "$C" --image /usr/lib/system/libsystem_c.dylib --roots _qsort,_bsearch,_strtol,_strtoul,_atoi --out build/libc
$PY tools/ntc.py --cache "$C" --image /usr/lib/system/libsystem_m.dylib \
    --roots _sinl,_cosl,_expl,_logl,_powl,_atan2l,_sinf,_cosf,_expf,_powf,_atan2f,_cbrtl,_tanl,_fmodl,_floorf --out build/libm
D="$(dirname "$(dirname "$(dirname "$(dirname "$(dirname "$C")")")")")/usr/lib/dyld"   # same root as the cache
$PY tools/ntc.py --cache "$C" --image /usr/lib/system/libsystem_platform.dylib \
    --roots '__platform_memmove,__platform_memset$VARIANT$Swift' --out build/platform
$PY tools/ntc.py --macho "$D" --image /usr/lib/dyld \
    --roots _strlen,_strcmp,_strncmp,_memcmp,_strchr,_strrchr,_strstr,_strlcpy,_strlcat --out build/dyld
$PY -u tests/diff_libz.py "$C" build/libz.json
$PY -u tests/diff_libc_libm.py "$C" build/libc.json build/libm.json
$PY -u tests/diff_platform.py "$C" build/platform.json
NT_SLIDE=0 $PY -u tests/diff_dyld.py "$D" build/dyld.json
$PY -u tests/test_ntformat.py build/libz.json build/libc.json build/libm.json build/platform.json build/dyld.json
$PY -u tests/test_revmap.py "$C" build/libc.json build/libz.json
$PY -u tests/fuzz_lowering.py 300
