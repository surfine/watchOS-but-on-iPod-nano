#!/bin/sh
# run.sh - Build and run all host unit tests for src/watchos/aap/.
# Compiles with strict C99 flags (-std=c99 -Wall -Wextra -Werror -pedantic).
set -eu

TEST_DIR="$(cd "$(dirname "$0")" && pwd)"
LIB_DIR="$(cd "$TEST_DIR/.." && pwd)"
CC="${CC:-clang}"
CFLAGS="-std=c99 -Wall -Wextra -Werror -pedantic -O2"

TMP_DIR="$(mktemp -d)"
trap 'rm -rf "$TMP_DIR"' EXIT

total_pass=0
total_fail=0
suites_failed=0

run_suite() {
    name="$1"
    shift
    bin="$TMP_DIR/$name"
    echo "== Building $name ($CC $CFLAGS)"
    "$CC" $CFLAGS "-I$LIB_DIR" -o "$bin" "$@"
    echo "== Running $name"
    set +e
    out="$("$bin" 2>&1)"
    rc=$?
    set -e
    printf '%s\n' "$out"

    p="$(printf '%s\n' "$out" | awk '/PASS=/{for(i=1;i<=NF;i++) if($i ~ /^PASS=/){sub(/^PASS=/,"",$i); print $i}}' | tail -n 1)"
    f="$(printf '%s\n' "$out" | awk '/FAIL=/{for(i=1;i<=NF;i++) if($i ~ /^FAIL=/){sub(/^FAIL=/,"",$i); print $i}}' | tail -n 1)"
    if [ -n "$p" ]; then
        total_pass=$((total_pass + p))
    fi
    if [ -n "$f" ]; then
        total_fail=$((total_fail + f))
    fi
    if [ "$rc" -ne 0 ]; then
        suites_failed=$((suites_failed + 1))
    fi
}

run_suite test_aes128 "$TEST_DIR/test_aes128.c" "$LIB_DIR/aes128.c"
run_suite test_aap "$TEST_DIR/test_aap.c" "$LIB_DIR/aap.c"
run_suite test_aap_ble "$TEST_DIR/test_aap_ble.c" "$LIB_DIR/aap_ble.c" "$LIB_DIR/aes128.c"

echo "----------------------------------------"
echo "TOTAL: PASS=$total_pass FAIL=$total_fail"
if [ "$suites_failed" -ne 0 ] || [ "$total_fail" -ne 0 ]; then
    echo "RESULT: FAILED ($suites_failed suite(s) failed)"
    exit 1
fi
echo "RESULT: ALL PASS"
