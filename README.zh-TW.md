# 在 iPod nano 第 7 代上跑 watchOS

[English](README.md) | 正體中文

**最薄的 watchOS 裝置：5.4 毫米。**

這個專案讓 iPod nano 第 7 代變成一支獨立的手錶。它在 nano 240×432 的螢幕上跑 Apple 原廠的 watchOS，不需要配對 iPhone。watchOS 2.1 和兩個 watchOS 1.0 NonUI 版本（Apple 內部的工廠韌體）都能在真機上跑；watchOS 2.2、2.2.1 和 2.2.2 能在 [NanoEmu](https://github.com/tenspav/NanoEmu) 模擬器裡跑。

本專案是 [iOSOniPodNano](https://github.com/nfzerox/iOSOniPodNano) 的獨立衍生版本。

## 能做什麼

- 跑 watchOS 的 Carousel：錶面、App 格狀畫面、在 App 之間切換，以及 Apple 原廠的設定、碼錶、鬧鐘、行事曆和音樂 App。
- 把 nano 的五顆按鍵對應到手錶的操作。Home 是按下數位錶冠，音量加和音量減是轉動錶冠，播放／暫停是返回，電源鍵負責睡眠和喚醒。
- 透過 3.5 mm 耳機孔播放音樂。
- 不用 iPhone，從 Mac 同步音樂。你可以把歌曲和播放列表直接放進磁碟映像檔，也可以讓 Finder 像同步 iPod 一樣同步 nano。

## 截圖

以下截圖都來自 NanoEmu，解析度是 nano 原生的 240×432。

### watchOS 2.1

<p>
  <img src="watchos/screenshots/watchos21-appgrid.png" width="160" alt="watchOS 2.1 App 格狀畫面">
  <img src="watchos/screenshots/watchos21-watchface.png" width="160" alt="watchOS 2.1 X-Large 錶面">
  <img src="watchos/screenshots/watchos21-settings.png" width="160" alt="watchOS 2.1 設定">
  <img src="watchos/screenshots/watchos21-settings-scroll.png" width="160" alt="watchOS 2.1 用數位錶冠捲動後的設定">
</p>
<p>
  <img src="watchos/screenshots/watchos21-settings-general.png" width="160" alt="watchOS 2.1 設定 › 一般">
  <img src="watchos/screenshots/watchos21-stopwatch.png" width="160" alt="watchOS 2.1 碼錶">
  <img src="watchos/screenshots/watchos21-alarm.png" width="160" alt="watchOS 2.1 鬧鐘">
</p>

依序是 App 格狀畫面、X-Large 錶面、設定、用數位錶冠捲動後的設定、一般、碼錶和鬧鐘。

### watchOS 2.2、2.2.1 與 2.2.2

<p>
  <img src="watchos/screenshots/watchos22-appgrid.png" width="160" alt="watchOS 2.2 App 格狀畫面">
  <img src="watchos/screenshots/watchos221-settings.png" width="160" alt="watchOS 2.2.1 設定">
  <img src="watchos/screenshots/watchos221-stopwatch.png" width="160" alt="watchOS 2.2.1 碼錶">
  <img src="watchos/screenshots/watchos221-alarm.png" width="160" alt="watchOS 2.2.1 鬧鐘">
  <img src="watchos/screenshots/watchos222-settings-general.png" width="160" alt="watchOS 2.2.2 設定 › 一般">
</p>

依序是 2.2 的 App 格狀畫面，2.2.1 的設定、碼錶和鬧鐘，以及 2.2.2 的設定 › 一般。需要 iPhone 的 App（例如訊息、郵件、地圖、天氣）沒有放進這些映像檔，以節省記憶體。

### watchOS 2.2.2 錶面

<p>
  <img src="watchos/screenshots/watchos222-face-modular.png" width="160" alt="watchOS 2.2.2 Modular 錶面">
  <img src="watchos/screenshots/watchos222-face-timelapse.png" width="160" alt="watchOS 2.2.2 縮時攝影錶面">
  <img src="watchos/screenshots/watchos222-face-astronomy.png" width="160" alt="watchOS 2.2.2 天文錶面">
  <img src="watchos/screenshots/watchos222-face-photos.png" width="160" alt="watchOS 2.2.2 照片錶面">
</p>

依序是 Modular、縮時攝影、天文和照片。照片錶面顯示的是空白狀態，因為沒有 iPhone 同步過相簿。

### watchOS 1.0 NonUI 版本

<p>
  <img src="watchos/screenshots/watchos1-switchboard.png" width="160" alt="watchOS 1.0 SwitchBoard">
  <img src="watchos/screenshots/watchos1-console.png" width="160" alt="watchOS 1.0 Console App">
  <img src="watchos/screenshots/sightglass-12s34501f.png" width="160" alt="12S34501f 上的 Sightglass">
</p>

依序是 12S12130e 的 SwitchBoard 和它的 Console App，以及 12S34501f 的 Sightglass。

### 影片

- [真機跑 SwitchBoard 和 watchOS 2.1（X 貼文）](https://x.com/incenselamps/status/2130089286968156387)
- [真機跑 watchOS 2.1](watchos/screenshots/watchos21-real-device.mp4)
- [同一份建置在 NanoEmu 裡](watchos/screenshots/watchos21-emulator.mp4)

## 支援的版本

| 版本 | 實體 nano 7G | NanoEmu |
| --- | --- | --- |
| watchOS 2.1（13S661） | 可用 | 可用 |
| watchOS 1.0 NonUI 12S12130e（SwitchBoard） | 可用 | 可用 |
| watchOS 1.0 NonUI 12S34501f（Sightglass） | 可用 | 可用 |
| watchOS 2.2（13V144） | 還沒測試 | 可用 |
| watchOS 2.2.1（13V420） | 還沒測試 | 可用 |
| watchOS 2.2.2（13V604） | 還沒測試 | 可用，錶面也畫得出來。開機停在 App 格狀畫面 |

## 在 iPod nano 上安裝 watchOS

本專案不散布任何 Apple 軟體。watchOS 2.1 的系統映像檔由你在自己的 Mac 上，用 Apple 的還原檔製作；release 只提供屬於本專案的部分。

你需要：

- 一台已經裝好 [NanoApps](https://github.com/nfzerox/NanoApps#download-and-install-nanoapps) 的 iPod nano 第 7 代。
- 一台裝了 Python 3、有大約 6 GB 可用空間的 Mac，以及一條 Lightning 線。
- [ipsw](https://github.com/blacktop/ipsw)：`brew install blacktop/tap/ipsw`

步驟：

1. 從[最新的 release](../../releases/latest) 下載 `xnu_watchos.bin`、`libn31ui.dylib` 和原始碼。
2. 製作系統映像檔。在原始碼的 `watchos` 資料夾裡執行：

   ```sh
   ./rebuild-watchos21.sh --shim ~/Downloads/libn31ui.dylib --out ~/watchos-2.1
   ```

   腳本會從 Apple 下載 watchOS 2.1（925 MB）、核對檔案，再把 `watchOS 2.1.img` 寫到 `~/watchos-2.1`。
3. 把 `xnu_watchos.bin` 移到 `~/watchos-2.1`。
4. 讓 nano 進入磁碟模式：喚醒到 Apple 標誌畫面，再同時按住音量加和音量減，直到它在 Mac 上掛載。
5. 把 watchOS 複製到 nano：

   ```sh
   DIST=~/watchos-2.1 ./deploy-watchos21.sh
   ```

6. 退出 nano，只用電源鍵關機再開機。

第一次開機會比之後久一點，因為 watchOS 要建立 App 清單。

兩個 watchOS 1.0 NonUI 版本也用同樣的方式，從各自的 release 安裝。它們的腳本以你自己的 12S12130e（`patch-watchos1.sh`）或 12S34501f（`patch-sightglass.sh`）為起點，各個 release 都寫明需要哪個檔案。

如果 Auto-Boot 沒有啟動 watchOS，請打開 nano 上的 iOS App，手動選擇映像檔。

## 常見問題

### 該裝哪個版本？

watchOS 2.1。它有完整的手錶介面，也在真機上測試過。watchOS 1.0 NonUI 版本是 Apple 的工廠韌體，裡面只有測試用的 App。

### 可以同時在 nano 上放 watchOS 1.0 和 2.1 嗎？

可以。兩個都複製進去，再用這個指令切換：

```sh
./watchos/switch-watchos.sh 1.0    # 或 2.1
```

這個腳本會同時換掉映像檔和核心。兩者一定要一起換，因為不管是哪個映像檔，nano 的載入程式都只讀 `/iOS/xnu_ios.bin` 這一個核心檔案。

### 開機要多久？

幾分鐘。Carousel 和它的服務啟動期間，螢幕會一直是黑的。可選的 CPU 超頻到 684 MHz 能縮短大約 30 到 40 秒。要開啟的話，用 `watchos/tools/lock_bundle_cmdline.py --set n31_cpu_mhz=684` 把 `n31_cpu_mhz=684` 加進核心的開機參數。

### nano 開進了原本的 iPod 系統，而不是 watchOS。該檢查什麼？

- 開機時不要按住 Home 或音量加。按住它們會跳過 Auto-Boot。
- 確認 nano 上有 `/iOS/.autoboot` 這個檔案。複製腳本會建立它，而開機時按住 Home、音量加或音量減可能會把它刪掉。
- 確認你用的是複製腳本裝進去的核心。nano 的載入程式在啟動核心前會改寫部分開機參數，複製腳本會把 watchOS 需要的那幾個鎖住。

### 怎麼換錶面，或使用 Force Touch？

用長按。nano 的螢幕量不到按壓力道，所以整個系統都用長按代替 Force Touch，就像 iPhone 用 Haptic Touch 取代 3D Touch 那樣。nano 會告訴 watchOS 它的螢幕沒有 Force Touch，watchOS 就改走自己內建的長按路徑，叫出錶面切換器和 App 選單。長按會先在 watchOS 2.2.2 上線；在那之前，watchOS 2.1 固定用 X-Large 錶面。

## 已知限制

- 錶面切換器和「新增鬧鐘」這類 Force Touch 選單要用長按打開，長按還在收尾。
- watchOS 2.2.2 開機停在 App 格狀畫面，不是時鐘錶面。
- 需要 iPhone 的 App（例如訊息、郵件、地圖）不能用。
- 少數 App 一打開就關掉。
- watchOS 3.0 和 4.3.2 還進不到介面。
- 不支援 Lightning 音訊，請用 3.5 mm 耳機孔。

## 參與貢獻

歡迎任何貢獻。你不需要有 iPod 也能開始：NanoEmu 能在 Mac 上跑每一個版本。適合入手的方向：

- 讓 watchOS 2.2.2 開機直接進到時鐘錶面。
- 完成長按代替 Force Touch，用在錶面切換器和 App 選單上。
- 縮短開機時的黑畫面。
- 測量並改善幀率和觸控反應。
- 查出為什麼有些 App 一打開就關掉。
- 讓 watchOS 3.0 和 4.3.2 進到介面。
- 透過 Lightning 耳機出聲（USB Audio Class）。

腳本、shim 和部署細節的說明在 [watchos/README.md](watchos/README.md)。

## 技術概覽

本專案使用 [iOSOniPodNano](https://github.com/nfzerox/iOSOniPodNano) 的核心，也就是移植到 nano S5L8740 晶片上的 ARM XNU，再把它延伸到能跑 watchOS。watchOS 2 以後是為 armv7k ABI 建置的，所以核心會在 `n31_armv7k=1` 開機參數下，轉換那些在 armv7k 上排列不同的系統呼叫。nano 只有 64 MB 記憶體，所以核心用 [LZ4](xnu/osfmk/vm/n31_zpager.c) 壓縮記憶體，每個 watchOS 映像檔也只跑 nano 用得到的 daemon。

nano 的 GPU 沒有 watchOS 能用的驅動程式，所以畫面由 CPU 繪製。核心會把一個小函式庫 [caprobe.c](watchos/shims/caprobe.c) 載入到每個 App 裡，由它把 Carousel 和前景 App 畫進同一塊共享畫面，再由[顯示驅動程式](xnu/iokit/Drivers/KernelBuiltIn/ARM/AppleARMPlatform/IOS7LeoDisplay.cpp)顯示出來。同一個函式庫也負責把 nano 的按鍵對應到數位錶冠和側邊按鈕，並讓「音樂」App 播放本機歌曲、從耳機孔出聲。需要 OpenGL ES 2.0 的錶面，透過一套[軟體 OpenGL ES 2.0](watchos/nanogles/sw/ngl.c) 和它自己的 [GLSL 編譯器](watchos/nanogles/sw/ngsl.c) 繪製，在 Carousel 裡取代 Apple 的實作。它放得進 nano 的記憶體，是因為深度和模板緩衝區只在有繪製用到時才配置記憶體。長按走的是 watchOS 自己為沒有 Force Touch 的螢幕準備的路徑：同一個函式庫會回報 nano 的螢幕沒有 Force Touch。

音樂同步分兩部分。在 Mac 上，[sync_music.py](watchos/tools/sync_music.py) 把歌曲和播放列表寫進磁碟映像檔，[usbmux_sync.py](watchos/tools/usbmux_sync.py) 透過 USB 複製過去。要用 Finder 同步時，[n31_sync_shim.c](watchos/shims/n31_sync_shim.c) 讓 nano 以 iPod 的身分回應，[finder_bridge.py](watchos/tools/finder_bridge.py) 在 Mac 上轉譯同步協定。

兩個 watchOS 1.0 版本都是 NonUI 版本，也就是 Apple 做工程測試和產線測試用的工廠韌體。它們不開手錶介面，而是開一個啟動測試 App 的啟動器。`12S12130e` 開的是 SwitchBoard，也就是 Apple NonUI 版本的啟動器。它是為 armv7 而不是 armv7k 建置的，這也是它成為第一個在 nano 上啟動的手錶系統的原因。`12S34501f` 開的是 Sightglass，Apple 的診斷啟動器，介面比 SwitchBoard 更適合手錶的螢幕。Sightglass 列出測試 App 和腳本，也能重新開機或讓螢幕保持常亮。`12S12130e` 裡沒有 Sightglass，`12S34501f` 則兩個啟動器都有。在 nano 上跑 Sightglass 時，用[一個小替身](watchos/shims/sg_avstub.c)代替 nano 上沒有的音訊服務。根據 [BetaWiki](https://betawiki.net/wiki/WatchOS_1)，`12S12130e` 是已知最早的 watchOS 版本，出現在 2013 年 12 月的 Apple Watch 原型機上；它收錄的 `12S34500n` 照片也顯示同樣的 Sightglass。

## 從原始碼建置

### 產生真機用的檔案

```sh
./watchos/package-watchos21.sh --kernel <build-tree>/build/xnu-obj/DEVELOPMENT_ARM_S5L8740_N31/mach_kernel
```

這會產生 `dist/watchos-2.1/xnu_watchos.bin`（核心）、`dist/watchos-2.1/watchOS 2.1.img`（2.5 GB 的磁碟映像檔）和 `dist/watchos-2.1/SHA256SUMS`。再用 `./watchos/deploy-watchos21.sh` 複製到 nano。

### 把音樂放進磁碟映像檔

```sh
python3 watchos/tools/sync_music.py \
  --base w2/wos2.1-ca-npd.hfs \
  --out w2/wos2.1-music.hfs \
  ~/Music/MyPlaylist.m3u
```

它也接受 `--mac-playlist "<名稱>"`（讀 macOS「音樂」App）和 `--itunes-xml <Library.xml>`。

### 在 NanoEmu 裡執行，從 Mac 出聲

```sh
watchos/run/run-emu-ctl.sh demo \
  w2/xnu_ios_wos2_n31audio.bin \
  w2/wos2.1-music.hfs \
  '85:shot,200:quit'
```

設定 `NANO7_AUDIO_OUT=output.wav`，就能同時把聲音存成 44.1 kHz、16 位元立體聲的原始 PCM。

### 透過 USB 複製音樂，以及從 Finder 同步

```sh
# 透過 USB 把整理好的音樂複製到連線中的 nano
python3 watchos/tools/usbmux_sync.py ~/Music/MyPlaylist/

# 測試 Finder 同步握手
python3 watchos/tools/finder_bridge.py --self-test
```

### 檢查真機

```sh
watchos/acceptance-2.1.sh
```

請在 nano 跑 watchOS 2.1 時執行。它會檢查開機參數、正在執行的服務、螢幕、觸控，以及透過 USB 重開機。

## 法律聲明

本 repo 只包含原創的核心修補、模擬器修正、shim 和工具。Apple 的作業系統映像檔、共享函式庫快取、LaunchServices 資料庫和編譯後的二進位檔都不包含在內。

## 致謝

本專案建立在以下專案的成果之上：

- [iOSOniPodNano](https://github.com/nfzerox/iOSOniPodNano)：把 XNU 移植到 nano 的 S5L8740 晶片、USBMux、顯示、觸控和音訊驅動程式，以及建置系統。
- [NanoEmu](https://github.com/tenspav/NanoEmu)：以 QEMU 為基礎的 iPod nano 7G 模擬器。
- [NanoOS](https://github.com/j-w-i/NanoOS)、[FreeMyiPod U-Boot](https://github.com/freemyipod/u-boot) 和 [NanoApps](https://github.com/nfzerox/NanoApps)。
