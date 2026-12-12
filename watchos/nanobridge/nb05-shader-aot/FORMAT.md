# NGSB v1 — precompiled ngsl programs

Built on the Mac by `tools/ngsl_cachegen.c`, loaded on the device by `sw/ngsl_cache.c`
(called first thing in `ngsl_compile`). All integers are little-endian. Offsets are from the
start of the blob (header, entries) or from the start of the record (record arrays). No
pointer is ever stored.

## Header (128 bytes)

| off | size | field |
|----:|----:|---|
| 0 | 4 | magic `NGSB` |
| 4 | 2 | format version = 1 |
| 6 | 2 | header size = 128 |
| 8 | 4 | total blob size (must equal the size the loader is given) |
| 12 | 4 | entry count |
| 16 | 4 | entry table offset |
| 20 | 4 | ABI tag: `sizeof(ngsl_ins)` \| `sizeof(ngsl_var)`<<8 \| 1 (IEEE binary32 LE)<<16 \| `sizeof(int)`<<24 = `0x0401580c` |
| 24 | 32 | converter id: SHA-256 of `ngsl.h + ngsl.c + ngsl_cache.h + ngsl_cache.c` (`tools/converter_id.sh`) |
| 56 | 16 | firmware build, NUL-padded (`13V604`) |
| 72 | 16 | firmware id: UUID of the `dyld_shared_cache_armv7k` the corpus came from |
| 88 | 24 | target, NUL-padded (`armv7k-hf`; what the native table, if any, was built for) |
| 112 | 4 | toolchain id: FNV-1a 32 of the `clang --version` first line |
| 116 | 4 | header checksum: FNV-1a 32 of these 128 bytes with this field zero |
| 120 | 4 | payload checksum: FNV-1a 32 of bytes [128, total) (Mac-side audit; the device checks per record) |
| 124 | 4 | reserved, 0 |

The device rejects the whole blob (and compiles everything at run time) on: wrong magic,
version or header size (reason 1), ABI tag (2), converter id — including a binary built without
one (3), header checksum (4), size/entry-table bounds (5).

## Entry (48 bytes each, sorted by SHA-256 for binary search)

| off | size | field |
|----:|----:|---|
| 0 | 32 | SHA-256 of the exact source bytes (what `glShaderSource` delivered) |
| 32 | 4 | record offset (8-aligned) |
| 36 | 4 | record length |
| 40 | 4 | FNV-1a 32 of the record |
| 44 | 4 | stage (0 vertex, 1 fragment) |

A lookup that finds no entry, a stage mismatch, a bad offset/length/checksum, or a record the
structural check refuses goes to the runtime compiler (counted in `ngsl_cache_stats`).

## Record (88-byte header + arrays)

| off | size | field |
|----:|----:|---|
| 0 | 4 | `NGSP` |
| 4 | 1 | stage |
| 5 | 1 | ok = 1 (only programs that compile are stored) |
| 6 | 1 | writes_fragdata |
| 7 | 1 | uses_discard |
| 8 | 4 | ncode |
| 12 | 4 | nregs |
| 16 | 4 | entry instruction |
| 20 | 2×3 | n attributes, n uniforms, n varyings (≤ 64 each) |
| 26 | 2 | pad |
| 28 | 4×7 | builtin register offsets, −1 if absent: gl_Position, gl_PointSize, gl_FragColor, gl_FragData, gl_FragCoord, gl_FrontFacing, gl_PointCoord |
| 56 | 8 | program hash (`ngsl_program_hash`: FNV-1a 64 of stage, sizes, code, fast opcodes, init) |
| 64 | 4×6 | offsets of code, xop, init, vars; log offset, log length |

Arrays: `code` = ncode × 12 bytes (`op, n, fa, fb` u8; `d, a, b, c` u16), 4-aligned;
`init` = nregs × binary32, 4-aligned; `vars` = attributes, then uniforms, then varyings,
88 bytes each (`name[64]` NUL-terminated, `gltype` u32, `count, off, esize, used, loc` i32),
4-aligned; `xop` = ncode bytes (fast-loop opcode per instruction); `log` = compile log
(warnings), NUL-terminated.

These layouts are exactly `ngsl_ins` / `ngsl_var` / `float` on both the Mac (arm64) and the
guest (armv7k); the ABI tag makes the loader refuse a blob if that ever stops being true. That
is what lets the device **borrow** the arrays: a loaded shader points into the blob (const data
in the dylib, file-backed, clean pages) and only its 192-byte struct is on the heap.

## Device-side checks on every record (`ngsl_check_loaded`)

Sizes and array bounds inside the record; 4-alignment of borrowed arrays; NUL-terminated log;
every jump/call target inside the code, no trailing CALL, last instruction terminal; every
`xop[i]` equal to what `ngsl_specialize` would assign to `code[i]`; entry equal to the JMP-chain
result; every interface variable and builtin inside the register file; and the program hash
recomputed and equal. A record that fails is not used.

## Mac-side self-check (`ngsl_cachegen`)

Each record is loaded back through the device loader, compared field by field with the freshly
compiled shader, and run against it on 64 random invocations (all registers and the return code
bit-identical). A source that fails is left out of the blob. `tests/cache_test.c` repeats this on
the finished blob (200 invocations per shader) and exercises every fallback.
