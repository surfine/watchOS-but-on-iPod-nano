#!/bin/sh
# run.sh - 編譯並執行 src/watchos/mikeybus/ 的主機端單元測試。
# 依工單使用：cc -std=c99 -Wall -Wextra -Werror
# 路徑含空格也能跑：所有路徑變數一律加引號。
set -eu

TEST_DIR="$(cd "$(dirname "$0")" && pwd)"
LIB_DIR="$(cd "$TEST_DIR/.." && pwd)"
CC="${CC:-cc}"
CFLAGS="-std=c99 -Wall -Wextra -Werror"
# MB_LIB_C 讓 tests/mutate.sh 注入變異後的 mikeybus.c 副本；預設用函式庫本身。
MB_LIB_C="${MB_LIB_C:-$LIB_DIR/mikeybus.c}"

TMP_DIR="$(mktemp -d)"
trap 'rm -rf "$TMP_DIR"' EXIT

total_pass=0
total_fail=0
suites_failed=0

run_suite() {
    name="$1"
    src="$2"
    bin="$TMP_DIR/$name"
    echo "== Building $name ($CC $CFLAGS)"
    "$CC" $CFLAGS "-I$LIB_DIR" -o "$bin" "$src" "$MB_LIB_C"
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

run_suite test_crc "$TEST_DIR/test_crc.c"
run_suite test_roundtrip "$TEST_DIR/test_roundtrip.c"
run_suite test_errors "$TEST_DIR/test_errors.c"
run_suite test_ack "$TEST_DIR/test_ack.c"

echo "----------------------------------------"
echo "TOTAL: PASS=$total_pass FAIL=$total_fail"
if [ "$suites_failed" -ne 0 ] || [ "$total_fail" -ne 0 ]; then
    echo "RESULT: FAILED ($suites_failed suite(s) failed)"
    exit 1
fi
echo "RESULT: ALL PASS"
