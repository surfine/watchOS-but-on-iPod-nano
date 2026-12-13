#!/bin/sh
# run.sh - 編譯並執行 src/watchos/tristar/ 的主機端單元測試。
# 依工單使用：cc -std=c99 -Wall -Wextra -Werror
# 路徑含空格也能跑：所有路徑變數一律加引號。
set -eu

TEST_DIR="$(cd "$(dirname "$0")" && pwd)"
LIB_DIR="$(cd "$TEST_DIR/.." && pwd)"
CC="${CC:-cc}"
CFLAGS="-std=c99 -Wall -Wextra -Werror"
# TS_LIB_C 讓 tests/mutate.sh 注入變異後的 tristar.c 副本；預設用函式庫本身。
TS_LIB_C="${TS_LIB_C:-$LIB_DIR/tristar.c}"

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
    "$CC" $CFLAGS "-I$LIB_DIR" -o "$bin" "$src" "$TS_LIB_C"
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

run_suite test_regs     "$TEST_DIR/test_regs.c"
run_suite test_autoinc  "$TEST_DIR/test_autoinc.c"
run_suite test_rmw      "$TEST_DIR/test_rmw.c"
run_suite test_scenario "$TEST_DIR/test_scenario.c"
run_suite test_id       "$TEST_DIR/test_id.c"
run_suite test_reid     "$TEST_DIR/test_reid.c"
run_suite test_irq      "$TEST_DIR/test_irq.c"

echo "----------------------------------------"
echo "TOTAL: PASS=$total_pass FAIL=$total_fail"
if [ "$suites_failed" -ne 0 ] || [ "$total_fail" -ne 0 ]; then
    echo "RESULT: FAILED ($suites_failed suite(s) failed)"
    exit 1
fi
echo "RESULT: ALL PASS"
