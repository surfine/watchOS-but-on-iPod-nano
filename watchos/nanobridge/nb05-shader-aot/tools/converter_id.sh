#!/bin/sh
# Converter id = SHA-256 of the files whose behaviour decides what a precompiled program means.
# Both the Mac generator and the guest build pass it as -DNGSL_CONVERTER_SHA.
sw="${1:?nanogles/sw dir}"
cat "$sw/ngsl.h" "$sw/ngsl.c" "$sw/ngsl_cache.h" "$sw/ngsl_cache.c" | shasum -a 256 | cut -d' ' -f1
