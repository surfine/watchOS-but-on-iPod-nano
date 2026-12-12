# Task List：可攜式 AirPods 控制協定（AAP）函式庫（WO-A4）

- [x] 閱讀工單 `WO-Antigravity-aap-lib.md`、規格 `airpods-a2dp-aap.md` 與 `n7airpods` 參考原始碼及授權
- [x] 產出 `src/watchos/aap/PLAN.md` 與 `src/watchos/aap/TASKS.md`
- [ ] 實作 `src/watchos/aap/aes128.h` 與 `src/watchos/aap/aes128.c`（C99 無狀態 AES-128-ECB）
- [ ] 實作 `src/watchos/aap/aap.h`、`src/watchos/aap/aap.c` 與 `src/watchos/aap/aap_ble.c`
- [ ] 撰寫 `src/watchos/aap/NOTICE.md` 與 `src/watchos/aap/README.md`
- [ ] 建立 `src/watchos/aap/tests/`（`fixtures/real_adverts.inc`、`test_aes128.c`、`test_aap.c`、`test_aap_ble.c`、`run.sh`）
- [ ] 執行 `src/watchos/aap/tests/run.sh` 確認 `-std=c99 -Wall -Wextra -Werror` 零警告且全數 PASS
- [ ] 執行變異測試（故意改壞一個位元組確認測試會 FAIL，還原後重跑 PASS）
- [ ] 檢查 `git status` 僅新增 `src/watchos/aap/` 下檔案，未修改其他檔案且未 commit
- [ ] 產出 `src/watchos/aap/WALKTHROUGH.md` 並更新 `TASKS.md`
