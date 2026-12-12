# NB-05 cache key design

The question a key answers: "may this device use this precompiled program instead of compiling
the source itself?" A wrong yes is a wrong picture. A wrong no only costs compile time.
So the device checks only what affects correctness and treats every other field as an audit
record.

## The components

| Component | Value now | Where it lives | Checked on the device | Why |
|---|---|---|---|---|
| Format version | 1 | header +4 | yes, reject reason 1 | Changing the layout bumps the version. |
| SoC / ISA / ABI | `0x0401580c` = `sizeof(ngsl_ins)`=12, `sizeof(ngsl_var)`=88, IEEE binary32 LE, `sizeof(int)`=4 | header +20 | yes, reason 2 | The record arrays are copied without conversion, so layout and float format must match. The S5L8740 Cortex-A5 is armv7k, LE, 32-bit int. |
| Target of native code | `armv7k-hf` | header +88 | no, audit only | The native functions are linked into the same dylib as the interpreter, so they cannot target a different ISA. |
| Converter source hash | SHA-256 of `ngsl.h + ngsl.c + ngsl_cache.h + ngsl_cache.c`, now `45b7bc90…69765f` | header +24; the device gets its own value from `-DNGSL_CONVERTER_SHA` at build time | yes, reason 3. A binary built without the define has an all-zero id and rejects every blob. | IR semantics are defined by the interpreter source. The blob is valid only for the interpreter it was produced by. |
| Firmware | build `13V604`; dyld cache UUID `bbdc2b5ed99234038447b138e03cdfe7` | header +56, +72 | no, audit only | Each entry is found by the SHA-256 of the exact shader source text plus the stage. A different firmware that sends different source text just misses and falls back to the runtime compiler. The fields record where the corpus came from. |
| Toolchain | FNV-1a 32 of the `clang --version` first line (`Apple clang version 21.0.0 (clang-2100.4.1.1)`) | header +112 | no, audit only | Blob contents do not depend on the compiler: they are data produced by the same `ngsl.c` on the Mac. One exception: floating-point contraction. arm64 fused `a*b+c` and armv7k did not, which made constant folding differ. `#pragma clang fp contract(off)` in `ngsl.c` and in the generated native C fixes that. The pragma is part of the hashed source. |
| Per entry | SHA-256(source), stage, FNV-1a of the record, recomputed program hash | entry table / record | yes | A corrupt record is counted in `bad_records` and that shader is compiled at run time. Other shaders still load. |

## Two hazards found on the way

1. **The upstream AOT table key (`ngsl_program_hash`) is not enough on its own.**
   The hash covers the IR. Native code generated from that IR bakes in the interpreter's
   semantics at generation time: element order, `gen1` store order, and FMA. If someone
   changes `ngsl.c` without regenerating, the hash still matches and the stale native code is
   used. Recommendation for the patch: the native table should carry the same converter id
   and be checked against it, like the blob is. The table is not checked yet; the current
   patch does not change it.
2. **Converter id of the build.** The id is passed in by the build (`tools/converter_id.sh`)
   rather than computed on the device. Forgetting the define fails safe: every blob is
   rejected and every shader compiles at run time.

## Rebuild rule

Any edit to the four hashed files changes the id. The old blob is then rejected (reason 3)
until `tools/build_cache.sh` rebuilds it. `tests/cache_test.c` covers the rejects for converter,
ABI, truncation and header checksum, and the fallback for a corrupt record.
