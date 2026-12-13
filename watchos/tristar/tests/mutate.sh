#!/bin/sh
# mutate.sh - 變異測試（工單測試 6）：對 tristar.c 的「暫存副本」套用三個變異，
# 每次重跑 tests/run.sh 都必須失敗。不修改 repo 內任何檔案。
#   (a) 把自動遞增拿掉
#   (b) 把 lane 兩半對調
#   (c) 把中斷清除條件改掉
set -eu

TEST_DIR="$(cd "$(dirname "$0")" && pwd)"
LIB_DIR="$(cd "$TEST_DIR/.." && pwd)"
SRC="$LIB_DIR/tristar.c"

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
    TS_LIB_C="$file" sh "$TEST_DIR/run.sh" > "$TMP_DIR/$name.log" 2>&1
    rc=$?
    set -e
    echo "--- run.sh 輸出（節錄）---"
    grep -E '^(  FAIL|TOTAL|RESULT)' "$TMP_DIR/$name.log" || true
    if [ "$rc" -ne 0 ]; then
        echo "MUTATION ${name}: DETECTED (run.sh exit=${rc}，測試如預期失敗)"
        detected=$((detected + 1))
    else
        echo "MUTATION ${name}: SURVIVED (run.sh exit=0，測試沒有失敗)"
    fi
}

# (a) 把自動遞增拿掉：ts_next_reg() 不再 +1
sed 's/return (uint8_t)(reg + 1u);/return reg;/' "$SRC" \
    > "$TMP_DIR/tristar_noautoinc.c"
run_mutant "a-no-auto-increment" "$TMP_DIR/tristar_noautoinc.c"

# (b) 把 lane 兩半對調：reg 0x01 的 A/B 判斷反過來
sed 's/if (lane == TS_LANE_B) {/if (lane != TS_LANE_B) {/' "$SRC" \
    > "$TMP_DIR/tristar_laneswap.c"
run_mutant "b-lane-halves-swapped" "$TMP_DIR/tristar_laneswap.c"

# (c) 把中斷清除條件改掉：讀 reg 0x0D 只清 bit0
sed 's/s->irq = 0u;/s->irq \&= (uint8_t)~0x01u;/' "$SRC" \
    > "$TMP_DIR/tristar_irqclear.c"
run_mutant "c-irq-clear-condition" "$TMP_DIR/tristar_irqclear.c"

echo "========================================"
echo "MUTATION SUMMARY: detected=$detected / $mutants"
if [ "$detected" -eq "$mutants" ]; then
    echo "RESULT: ALL MUTANTS DETECTED"
else
    echo "RESULT: MUTATION TESTING FAILED"
    exit 1
fi
