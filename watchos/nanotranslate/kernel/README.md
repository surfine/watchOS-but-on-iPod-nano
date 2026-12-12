# kernel/

ARMv6 XNU 的 patch、建置與 QEMU 開機腳本。這裡是存檔；實際工作複本在 `../NT-wo-kernel/`，它另外有 XNU 原始碼、`prior-art/` 上游 clone 與 `build/` 產物，這些不進 git。說明與驗證紀錄見 `NOTES.md`。

- `patches/0001–0007`：S5L8720X 核心（WO-K1），套在 `nano7-watchos/build/2.1-kernel/`。
- `patches/0008–0011`：`ARM_RVEB_V6` 設定，同一個基底。
- `patches/0012–0013`：套在 `prior-art/GenericBooter` 與 `prior-art/dtc-AppleDeviceTree`。
- `realview-eb/`：建 GenericBooter＋uImage、跑 Homebrew `qemu-system-arm -M realview-eb -cpu arm1176`。
- `results/`：三次開機的 serial log；最後一次停在「Still waiting for root device」（沒給根檔案系統）。
