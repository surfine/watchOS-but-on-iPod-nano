"""Hot-function replacement registry.

Some Apple routines are hand-written ARM-mode NEON assembly (zlib's adler32_vec,
libsystem_platform's memcpy/memset/bzero, ...). Scalarising NEON instruction by
instruction is slow on an ARM1176, so for these we link a semantically equal ARMv6
implementation instead. Keyed by SHA-1 of the original function bytes, so a
replacement applies to every OS version whose routine is byte-identical, and to no
other. Every entry must pass a differential test against the original.
"""
import os

HERE = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "replacements")

# sha1 of original bytes -> replacement symbol
REPLACEMENTS = {
    # libz.1.dylib adler32_vec (watchOS 2.2.2 13V604, ARM mode, NEON); 0x20829f30..0x2082a0f0
    "def7ae71f8d3d3509d46d8304282ae1043ab479e": "nt_zlib_adler32_vec",
    # libsystem_platform __platform_memmove (= memcpy), 2.2.2 cache, Thumb-2 + NEON vext
    "c966fc77f45a281efde550adaeca285e5ecb036f": "musl_memmove",
    # the same routine linked into the standalone /usr/lib/dyld (2.2.2)
    "5d00847822d7a79e009c4d3ca18cb82f7d516380": "musl_memmove",
    # libsystem_platform __platform_memset$VARIANT$Swift, 2.2.2 cache (vdup.8 q0).
    # n72-string memset.S (MIT, n72-linux, c8c246e), measured on an ARM1176 iPod;
    # beat our own C version 4.3x in executed instructions at 4 KiB (E-13).
    "78b8cec32006cac5c2bcc4870a278b123c190de1": "n72_memset",
}

# replacement symbol -> source file
replacement_sources = {
    "nt_zlib_adler32_vec": os.path.join(HERE, "zlib_adler32_vec.c"),
    # musl memmove.c + its ARM memcpy.S (both needed)
    "musl_memmove": (os.path.join(HERE, "musl_memmove.c"), os.path.join(HERE, "musl_memcpy.S")),
    "n72_memset": os.path.join(HERE, "n72_memset.S"),
}
