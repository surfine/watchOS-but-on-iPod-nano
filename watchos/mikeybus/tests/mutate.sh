#!/bin/sh
# mutate.sh - 變異測試：對 mikeybus.c 的「暫存副本」套用三個變異，
# 每次重跑 tests/run.sh 都必須失敗。不修改 repo 內任何檔案。
set -eu

TEST_DIR="$(cd "$(dirname "$0")" && pwd)"
LIB_DIR="$(cd "$TEST_DIR/.." && pwd)"
SRC="$LIB_DIR/mikeybus.c"

TMP_DIR="$(mktemp -d)"
trap 'rm -rf "$TMP_DIR"' EXIT

mutants=0
detected=0

run_mutant() {
    name="$1"
    file="$2"
    mutants=$((mutants + 1))
    echo "========================================"
    echo "MUTATION ${name}"
    echo "----------------------------------------"
    if cmp -s "$SRC" "$file"; then
        echo "MUTATION ${name}: NOT APPLIED (sed 沒有改到任何字元)"
        return
    fi
    set +e
    MB_LIB_C="$file" sh "$TEST_DIR/run.sh"
    rc=$?
    set -e
    if [ "$rc" -ne 0 ]; then
        echo "MUTATION ${name}: DETECTED (run.sh exit=${rc}，測試如預期失敗)"
        detected=$((detected + 1))
    else
        echo "MUTATION ${name}: SURVIVED (run.sh exit=0，測試沒有失敗)"
    fi
}

# (a) 多項式 0xA001 -> 0x8005
sed 's/#define MB_CRC_POLY 0xA001u/#define MB_CRC_POLY 0x8005u/' "$SRC" \
    > "$TMP_DIR/mikeybus_poly.c"
run_mutant "a-polynomial-0x8005" "$TMP_DIR/mikeybus_poly.c"

# (b) CRC 位元組序對調（高位元組先送 -> 低位元組先送）
sed -e 's/dst\[0\] = (uint8_t)(crc >> 8);/dst[0] = (uint8_t)(MB_SWAP_TMP);/' \
    -e 's/dst\[1\] = (uint8_t)(crc \& 0xffu);/dst[1] = (uint8_t)(crc >> 8);/' \
    "$SRC" \
  | sed -e 's/dst\[0\] = (uint8_t)(MB_SWAP_TMP);/dst[0] = (uint8_t)(crc \& 0xffu);/' \
    > "$TMP_DIR/mikeybus_order.c"
run_mutant "b-crc-byte-order" "$TMP_DIR/mikeybus_order.c"

# (c) CRC 涵蓋範圍少 1 byte
sed 's/mb_crc16(frame, covered)/mb_crc16(frame, covered - 1u)/' "$SRC" \
    > "$TMP_DIR/mikeybus_cover.c"
run_mutant "c-cover-minus-1-byte" "$TMP_DIR/mikeybus_cover.c"

echo "========================================"
echo "MUTATION SUMMARY: detected=$detected / $mutants"
if [ "$detected" -eq "$mutants" ]; then
    echo "RESULT: ALL MUTANTS DETECTED"
else
    echo "RESULT: MUTATION TESTING FAILED"
    exit 1
fi
