#!/bin/sh
# tests/run.sh — 建置並執行 adsp_fw 的測試、選用的真韌體核對與變異測試。
# 用法：sh tests/run.sh
# 路徑含空格也能跑：所有路徑都加引號。

set -u

HERE=$(cd "$(dirname "$0")" && pwd) || exit 1
ROOT=$(cd "$HERE/.." && pwd) || exit 1
BUILD="$HERE/build"

CC=${CC:-cc}
CFLAGS="-std=c99 -Wall -Wextra -Werror"

# Optional: point ADSP_FW at your own decrypted DSP firmware (osos.dec) to check it.
FW_PATH="${ADSP_FW:-}"
FW_SHA256="fd95fb0e74998cd786e5daaab735fc79815a1c622f40fc4114aa4f948435b1f6"

UNIT_TESTS="test_pack test_parse test_plan"

rc=0
mutant_bad=0

rm -rf "$BUILD"
mkdir -p "$BUILD" || exit 1
trap 'rm -rf "$BUILD"' EXIT

echo "== 建置 =="
for t in $UNIT_TESTS test_firmware; do
    if $CC $CFLAGS -I"$ROOT" -o "$BUILD/$t" "$ROOT/adsp_fw.c" "$HERE/$t.c"; then
        echo "[OK] $t"
    else
        echo "[BUILD FAIL] $t"
        rc=1
    fi
done

echo
echo "== 單元測試 =="
for t in $UNIT_TESTS; do
    if [ ! -x "$BUILD/$t" ]; then
        continue
    fi
    echo "--- $t ---"
    if "$BUILD/$t"; then
        echo "[OK] $t"
    else
        echo "[FAILED] $t"
        rc=1
    fi
    echo
done

echo "== 邊界檢查：AddressSanitizer =="
asan=1
for t in $UNIT_TESTS; do
    if ! $CC $CFLAGS -fsanitize=address -I"$ROOT" -o "$BUILD/asan_$t" "$ROOT/adsp_fw.c" "$HERE/$t.c" 2>/dev/null; then
        asan=0
        break
    fi
done
if [ "$asan" -eq 1 ]; then
    for t in $UNIT_TESTS; do
        if "$BUILD/asan_$t" > "$BUILD/asan_$t.log" 2>&1; then
            echo "[OK] ${t}（ASan）"
        else
            echo "[FAILED] ${t}（ASan）"
            sed -n '1,20p' "$BUILD/asan_$t.log"
            rc=1
        fi
    done
else
    echo "SKIP：這個編譯器不支援 -fsanitize=address"
fi

echo
echo "== 真韌體核對（選用）=="
if [ ! -f "$FW_PATH" ]; then
    echo "SKIP：找不到韌體檔"
elif [ ! -x "$BUILD/test_firmware" ]; then
    echo "SKIP：test_firmware 未建置"
else
    got=""
    if command -v shasum >/dev/null 2>&1; then
        got=$(shasum -a 256 "$FW_PATH" | awk '{print $1}')
    elif command -v sha256sum >/dev/null 2>&1; then
        got=$(sha256sum "$FW_PATH" | awk '{print $1}')
    fi
    if [ -z "$got" ]; then
        echo "SKIP：沒有可用的 SHA-256 工具"
    elif [ "$got" != "$FW_SHA256" ]; then
        echo "SKIP：SHA-256 不符"
    else
        echo "SHA-256 相符"
        if "$BUILD/test_firmware" "$FW_PATH"; then
            echo "[OK] test_firmware"
        else
            echo "[FAILED] test_firmware"
            rc=1
        fi
    fi
fi

run_mutant() {
    name="$1"
    expr="$2"
    mdir="$BUILD/mutant"
    caught=0

    echo "--- 變異：$name ---"
    rm -rf "$mdir"
    mkdir -p "$mdir"

    if ! sed -e "$expr" "$ROOT/adsp_fw.c" > "$mdir/adsp_fw.c"; then
        echo "  sed 失敗"
        mutant_bad=1
        return
    fi
    if cmp -s "$ROOT/adsp_fw.c" "$mdir/adsp_fw.c"; then
        echo "  變異沒有套用（sed 沒命中），這次不算數"
        mutant_bad=1
        return
    fi

    for t in $UNIT_TESTS; do
        bin="$mdir/$t"
        log="$mdir/$t.log"
        if ! $CC $CFLAGS -I"$ROOT" -o "$bin" "$mdir/adsp_fw.c" "$HERE/$t.c" 2> "$mdir/$t.build.log"; then
            echo "  ${t}：變異體編譯失敗，視為沒有攔截"
            sed -n '1,5p' "$mdir/$t.build.log"
            continue
        fi
        if "$bin" > "$log" 2>&1; then
            echo "  ${t}：通過（不該通過）"
        else
            echo "  ${t}：失敗（預期）"
            sed -n 's/^\[FAIL\]/      &/p' "$log" | head -3
            caught=1
        fi
    done

    if [ "$caught" -eq 1 ]; then
        echo "  結果：已攔截"
    else
        echo "  結果：沒有任何測試失敗，測試不足"
        mutant_bad=1
    fi
}

echo
echo "== 變異測試 =="
run_mutant "pool stride 對調" "s/(pool == 1)/(pool == 0)/"
run_mutant "打包欄位位移錯一位" "s/ADSP_PACK_PAGE_SHIFT 18/ADSP_PACK_PAGE_SHIFT 19/"
run_mutant "next 指標不檢查循環" "s/if (cyclic) return ADSP_ERR_CYCLE;/if (cyclic) { }/"

echo
if [ "$rc" -eq 0 ] && [ "$mutant_bad" -eq 0 ]; then
    echo "全部通過"
    exit 0
fi
echo "有測試失敗"
exit 1
