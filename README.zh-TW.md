# 在 iPod nano 第 7 代上跑 watchOS

[English](README.md) | 正體中文

<img src="watchos/screenshots/social-preview.jpg" width="100%" alt="在 iPod nano 上執行的 watchOS">

<sub>產品圖 © Apple。螢幕內容是 watchOS 2.1 與 2.2.2 的真實截圖。</sub>

第 7 代 iPod nano 已經能跑 Apple 的 watchOS，不必配對 iPhone。我們想讓它當一只懷錶，也想讓你出門散步時，插上耳機就能聽完一張專輯，讓思緒跟著腳步慢慢沉澱。

**想看最新進展，從 [watchOS 2.2.2 測試版](../../releases/tag/watchos-2.2.2) 開始。** 在 Mac 上用 [NanoEmu](https://github.com/tenspav/NanoEmu) 就能試。2.1 固定顯示特大錶面，2.2.2 已能長按換錶面、播放動態背景，也把 App 圖示重新排進 nano 細長的螢幕。

2.2.2 已經能在實機開機，但速度還慢；先不釋出預先建好的映像檔，等打磨好再說。實機證據：[Hermès 錶面](https://x.com/incenselamps/status/2132392161748639962)、[低耗電提示](https://x.com/incenselamps/status/2132420525398081691)。想看之前的實機畫面，可以看 [2.1 實機影片](watchos/screenshots/watchos21-real-device.mp4)。如果這是你每天聽歌的 iPod，建議先保留原系統。

<p>
  <img src="watchos/screenshots/hardware/hermes-face.jpg" width="320" alt="實機上的 Hermès 錶面">
  <img src="watchos/screenshots/hardware/low-power.jpg" width="240" alt="實機上的低耗電提示">
</p>

實機上的 Hermès 錶面與低耗電提示（2026 年 12 月）。

[在 Mac 上試用](#在-mac-上試用-222) · [模擬器截圖](#222-模擬器截圖) · [日用前還要驗證什麼](ROADMAP.zh-TW.md)

## 2.2.2 模擬器截圖

這些原始截圖來自多次測試，解析度都是 240 × 432。部分畫面來自尚未發布的實驗版，公開測試版不一定能重現。

<p>
  <img src="watchos/screenshots/watchos222/boot.png" width="138" alt="開機標誌">
  <img src="watchos/screenshots/watchos222/app-appgrid.png" width="138" alt="App 格狀畫面">
  <img src="watchos/screenshots/watchos222/face-01-utility.png" width="138" alt="預設的實用錶面">
</p>

開機標誌、App 格狀畫面、預設的實用錶面。

### 錶面庫的 14 個選項

<p>
  <img src="watchos/screenshots/watchos222/face-02-modular.png" width="138" alt="模組化">
  <img src="watchos/screenshots/watchos222/face-03-simple.png" width="138" alt="簡約">
  <img src="watchos/screenshots/watchos222/face-07-color.png" width="138" alt="色彩">
  <img src="watchos/screenshots/watchos222/face-13-xlarge.png" width="138" alt="特大">
  <img src="watchos/screenshots/watchos222/face-14-hermes.png" width="138" alt="Hermès">
</p>

模組化、簡約、色彩、特大、Hermès。

<p>
  <img src="watchos/screenshots/watchos222/face-11-chronograph.png" width="138" alt="計時碼錶">
  <img src="watchos/screenshots/watchos222/face-10-solar.png" width="138" alt="太陽">
  <img src="watchos/screenshots/watchos222/sun.png" width="138" alt="太陽接近地平線">
  <img src="watchos/screenshots/watchos222/face-06-astronomy.png" width="138" alt="天文">
  <img src="watchos/screenshots/watchos222/globe.png" width="138" alt="地球近景">
</p>

計時碼錶、太陽、太陽接近地平線、天文、地球近景。

<p>
  <img src="watchos/screenshots/watchos222/face-04-motion.png" width="138" alt="早期只有時間的動態錶面">
  <img src="watchos/screenshots/motion-butterfly.png" width="138" alt="蝴蝶展翅">
  <img src="watchos/screenshots/watchos222/face-05-timelapse-switcher.png" width="138" alt="縮時攝影預覽">
  <img src="watchos/screenshots/timelapse-lake.png" width="138" alt="暮色中的湖面">
  <img src="watchos/screenshots/watchos222-face-timelapse.png" width="138" alt="白天的湖面">
</p>

早期只有時間的動態錶面、蝴蝶展翅、縮時攝影預覽、暮色中的湖面、白天的湖面。

動態和縮時攝影都已能播放 H.264 影片。為了填滿螢幕，播放器裁掉左右兩側，保留原來的比例。

<p>
  <img src="watchos/screenshots/watchos222/face-12-mickey-switcher.png" width="138" alt="米奇預覽">
  <img src="watchos/screenshots/watchos222/mickey.png" width="138" alt="米奇全螢幕">
  <img src="watchos/screenshots/watchos222/album.png" width="138" alt="相簿">
  <img src="watchos/screenshots/watchos222/photo.png" width="138" alt="照片">
  <img src="watchos/screenshots/watchos222/face-08-09-photos-empty.png" width="138" alt="沒有照片時的提示">
</p>

米奇預覽、米奇全螢幕、相簿、照片、沒有照片時的提示。

### 計時與鬧鐘

<p>
  <img src="watchos/screenshots/watchos222/stopwatch.png" width="138" alt="指針式碼錶">
  <img src="watchos/screenshots/watchos222/stopwatch-styles.png" width="138" alt="碼錶樣式選單">
  <img src="watchos/screenshots/watchos222/timer.png" width="138" alt="計時器設定">
  <img src="watchos/screenshots/watchos222/alarm.png" width="138" alt="鬧鐘清單">
</p>

指針式碼錶、碼錶樣式選單、計時器設定、鬧鐘清單。

候選版已能打開計時器和鬧鐘。還要驗證能否從清單新增鬧鐘，以及螢幕睡眠後兩者能否準時響。

<p>
  <img src="watchos/screenshots/watchos222/app-worldclock.png" width="138" alt="世界時鐘空白頁">
  <img src="watchos/screenshots/watchos222/cities.png" width="138" alt="城市清單">
  <img src="watchos/screenshots/watchos222/tokyo.png" width="138" alt="東京的日出與日落">
</p>

世界時鐘空白頁、城市清單、東京的日出與日落。

城市清單取決於測試映像檔裡的資料。從清單點進東京，可以看到地圖與當地時間。

### 音樂與耳機

<p>
  <img src="watchos/screenshots/watchos222/app-music.png" width="138" alt="音樂主選單">
  <img src="watchos/screenshots/music-cold-start.png" width="138" alt="實驗版冷啟動後的主選單">
</p>

音樂主選單、實驗版冷啟動後的主選單。

Mac 工具能把歌曲和播放列表寫進映像檔。Finder 同步仍在實驗中。2026 年 12 月 14 日的實驗版兩次從頭啟動「音樂」，分別等了約 140 和 143 秒才看到選單。另一次系統預先載入 App，開啟時仍逾時。

模擬器從 3.5 mm 耳機輸出錄到了 WAV 和 AAC 測試音，量到的頻率分別約為 440 Hz 和 665 Hz。另建的核心也能處理虛擬 Lightning EarPods 的線控和拔線暫停。接下來要把這兩段接起來，從曲庫選歌，讓下一首自動接著播。

### 行事曆、照片與活動

<p>
  <img src="watchos/screenshots/watchos222/calendar-loading.png" width="138" alt="讀取行程">
  <img src="watchos/screenshots/watchos222/app-calendar.png" width="138" alt="本週沒有行程">
  <img src="watchos/screenshots/watchos222/app-photos.png" width="138" alt="尚無照片">
  <img src="watchos/screenshots/watchos222/activity-loading.png" width="138" alt="活動載入中">
</p>

讀取行程、本週沒有行程、尚無照片、活動載入中。

「活動」只截到載入畫面，還看不到活動資料。

### 設定與藍牙

<p>
  <img src="watchos/screenshots/watchos222/app-settings.png" width="138" alt="設定首頁">
  <img src="watchos/screenshots/watchos222/settings-scroll.png" width="138" alt="用機身按鍵捲動後">
  <img src="watchos/screenshots/watchos222/app-settings-general.png" width="138" alt="一般">
  <img src="watchos/screenshots/watchos222/app-settings-reduce-motion.png" width="138" alt="減少動態效果">
  <img src="watchos/screenshots/watchos222/app-settings-nightstand.png" width="138" alt="床頭鐘模式">
</p>

設定首頁、用機身按鍵捲動後、一般、減少動態效果、床頭鐘模式。

<p>
  <img src="watchos/screenshots/watchos222/airplane.png" width="138" alt="飛航模式">
  <img src="watchos/screenshots/watchos222/bluetooth-off.png" width="138" alt="藍牙關閉">
  <img src="watchos/screenshots/watchos222/scan.png" width="138" alt="找到 NanoPad">
  <img src="watchos/screenshots/watchos222/forget.png" width="138" alt="忘記裝置選項">
  <img src="watchos/screenshots/watchos222/disconnected.png" width="138" alt="未連線">
  <img src="watchos/screenshots/watchos222/pairing-error.png" width="138" alt="連線失敗提示">
</p>

飛航模式、藍牙關閉、找到 NanoPad、忘記裝置選項、未連線、連線失敗提示。

NanoPad 是測試用的虛擬裝置。這幾次測試還沒驗證藍牙耳機播放或網路分享。

另見早期測試的[天文](watchos/screenshots/watchos222-face-astronomy.png)、[模組化](watchos/screenshots/watchos222-face-modular.png)、[照片](watchos/screenshots/watchos222-face-photos.png)和[一般設定](watchos/screenshots/watchos222-settings-general.png)。

## 在 Mac 上試用 2.2.2

準備一台有 Python 3 和約 8 GB 可用空間的 Mac。從 main 分支下載原始碼，再從[測試版發行頁](../../releases/tag/watchos-2.2.2)下載 `xnu_watchos.bin`、`libn31ui.dylib` 和 `libn31bb.dylib`。把後三個檔案放在 `~/Downloads`。早期下載若缺少 `libn31bb.dylib`，請補下載並重建映像檔，否則開機會停在黑畫面。

解壓縮原始碼。整段路徑都不能有空格或冒號。從原始碼根目錄執行下列指令。腳本會從 Apple 下載並核對系統更新。

```sh
brew install ninja pkg-config glib pixman ffmpeg
watchos/rebuild-watchos222.sh --shim ~/Downloads/libn31ui.dylib --out ~/watchos-2.2.2
cp ~/Downloads/xnu_watchos.bin ~/watchos-2.2.2/
third_party/NanoEmu/emulator/build.sh
watchos/run/run-emu-window.sh ~/watchos-2.2.2/xnu_watchos.bin ~/watchos-2.2.2/"watchOS 2.2.2.img"
```

第一次開機會執行 watchOS 的資料遷移。在 NanoEmu 上大約四分鐘後到錶面（資料遷移約 165 秒完成、Carousel 約 240 秒），之後的開機會比較快。首次開機完成後，對映像執行一次 `watchos/park-after-migration.sh ~/watchos-2.2.2/"watchOS 2.2.2.img"`：它會停用只有遷移需要的 healthd、healthlited 和 identityservicesd；這三個 daemon 在跑時，NanoMusic 的啟動會超過 Carousel 交易 watchdog，停用後就能開到選單（NanoEmu 已驗）。

用滑鼠點螢幕。長按錶面後左右滑動，再點選想用的錶面。若第一次沒反應，放開再試。按 `⌘E` 儲存截圖。

| NanoEmu | nano 按鍵 | 操作 |
|---|---|---|
| `h` | Home | 按下錶冠 |
| `=` / `-` | 音量加減 | 轉動錶冠，捲動清單或縮放 App 圖示 |
| 空白鍵 | 播放／暫停 | 返回 |
| `p` | 電源 | 睡眠或喚醒 |

啟動腳本會複製映像檔。關閉視窗後，這次操作不會寫回原檔。

## 其他版本

<details>
<summary>較早版本的截圖與影片</summary>

### watchOS 2.2 和 2.2.1

<p>
  <img src="watchos/screenshots/watchos22-appgrid.png" width="160" alt="watchOS 2.2 App 格狀畫面">
  <img src="watchos/screenshots/watchos221-settings.png" width="160" alt="watchOS 2.2.1 設定">
  <img src="watchos/screenshots/watchos221-stopwatch.png" width="160" alt="watchOS 2.2.1 碼錶">
  <img src="watchos/screenshots/watchos221-alarm.png" width="160" alt="watchOS 2.2.1 鬧鐘">
</p>

2.2 的 App 格狀畫面，以及 2.2.1 的設定、碼錶和鬧鐘。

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

### watchOS 1.0 NonUI 版本

<p>
  <img src="watchos/screenshots/watchos1-switchboard.png" width="160" alt="watchOS 1.0 SwitchBoard">
  <img src="watchos/screenshots/watchos1-console.png" width="160" alt="watchOS 1.0 Console App">
  <img src="watchos/screenshots/sightglass-12s34501f.png" width="160" alt="12S34501f 上的 Sightglass">
</p>

依序是 12S12130e 的 SwitchBoard 和它的 Console App，以及 12S34501f 的 Sightglass。

### 影片

- [真機跑 SwitchBoard 和 watchOS 2.1（X 貼文）](https://x.com/incenselamps/status/2130089286968156387)

- [同一份建置在 NanoEmu 裡](watchos/screenshots/watchos21-emulator.mp4)

</details>

<details>
<summary>在實機安裝 watchOS 2.1，或切換到 1.0 工廠版</summary>

這些步驟只適用於 2.1。請先備份 nano 裡的檔案。

你需要：

- 一台已經裝好 [NanoApps](https://github.com/nfzerox/NanoApps#download-and-install-nanoapps) 的 iPod nano 第 7 代。
- 一台裝了 Python 3、有大約 6 GB 可用空間的 Mac，以及一條 Lightning 線。
- [ipsw](https://github.com/blacktop/ipsw)：`brew install blacktop/tap/ipsw`

步驟：

1. 從[watchOS 2.1 發行頁](../../releases/tag/watchos-2.1) 下載 `xnu_watchos.bin`、`libn31ui.dylib` 和原始碼。
2. 製作系統映像檔。在原始碼的最上層資料夾裡執行：

   ```sh
   watchos/rebuild-watchos21.sh --shim ~/Downloads/libn31ui.dylib --out ~/watchos-2.1
   ```

   腳本會從 Apple 下載 watchOS 2.1（925 MB）、核對檔案，再把 `watchOS 2.1.img` 寫到 `~/watchos-2.1`。
3. 把 `xnu_watchos.bin` 移到 `~/watchos-2.1`。
4. 讓 nano 進入磁碟模式：喚醒到 Apple 標誌畫面，再同時按住音量加和音量減，直到它在 Mac 上掛載。
5. 把 watchOS 複製到 nano：

   ```sh
   DIST=~/watchos-2.1 watchos/deploy-watchos21.sh
   ```

6. 退出 nano，只用電源鍵關機再開機。

第一次開機會比之後久一點，因為 watchOS 要建立 App 清單。

兩個 watchOS 1.0 NonUI 版本也用同樣的方式，從各自的 release 安裝。它們的腳本以你自己的 12S12130e（`patch-watchos1.sh`）或 12S34501f（`patch-sightglass.sh`）為起點，各個 release 都寫明需要哪個檔案。

如果 Auto-Boot 沒有啟動 watchOS，請打開 nano 上的 iOS App，手動選擇映像檔。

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

</details>

## 技術概覽

這是 [iOSOniPodNano](https://github.com/nfzerox/iOSOniPodNano) 的獨立衍生專案。原專案讓 nano 的螢幕、觸控和音訊能在新系統上運作。我們把 watchOS 的錶冠操作移到機身按鍵，也讓錶面適應直式螢幕。希望日後能把共用的修正和重現問題的方法回饋給上游。

nano 只有 64 MB 記憶體。核心用 LZ4 壓縮暫時用不到的資料。2.2.2 的[建置腳本](watchos/rebuild-watchos222.sh)會停用依賴 iPhone 的 App，包括訊息、郵件和地圖。

nano 的螢幕無法感應按壓力道。系統得知螢幕不支援 Force Touch，就改用內建的長按手勢。輕點可以喚醒螢幕，最後一次觸控後會亮 70 秒。

核心沿用移植到 nano S5L8740 晶片上的 ARM XNU。watchOS 2 以後的版本是為 armv7k ABI 建置的。在 `n31_armv7k=1` 開機參數下，核心會轉換那些在 armv7k 上排列不同的系統呼叫。記憶體壓縮在 [n31_zpager.c](xnu/osfmk/vm/n31_zpager.c)。

畫面由 CPU 繪製。核心把一個小函式庫 [caprobe.c](watchos/shims/caprobe.c) 載入到每個 App 裡。它把 Carousel 和前景 App 畫進同一塊共享畫面，再交給[顯示驅動程式](xnu/iokit/Drivers/KernelBuiltIn/ARM/AppleARMPlatform/IOS7LeoDisplay.cpp)。按鍵對應、Force Touch 的回報和「音樂」App 的本機播放相關程式碼，也都在這個函式庫裡。

錶面需要的 OpenGL ES 2.0 由 [ngl.c](watchos/nanogles/sw/ngl.c) 實作，在 Carousel 裡取代 Apple 的版本。著色器由它自己的 [GLSL 編譯器](watchos/nanogles/sw/ngsl.c) 處理；[ngsl_aotgen.c](watchos/nanogles/tools/ngsl_aotgen.c) 能在 Mac 上把著色器先編成 C 程式碼。深度和模板緩衝區只在有繪製用到時才配置，這是它放得進 nano 記憶體的原因。

[sync_music.py](watchos/tools/sync_music.py) 寫入映像檔。[usbmux_sync.py](watchos/tools/usbmux_sync.py) 負責 USB 傳輸。Finder 同步實驗由 [n31_sync_shim.c](watchos/shims/n31_sync_shim.c) 回應裝置查詢，[finder_bridge.py](watchos/tools/finder_bridge.py) 在 Mac 上轉譯同步協定。

兩個 1.0 工廠版都能啟動測試工具。`12S12130e` 使用 armv7，開機進入 SwitchBoard。`12S34501f` 也有 Sightglass，透過[替代程式](watchos/shims/sg_avstub.c)補上缺少的音訊服務。[BetaWiki](https://betawiki.net/wiki/WatchOS_1) 收錄了早期原型機的照片。

另有三條支線，各放在自己的資料夾：

- [watchos/nanovm/](watchos/nanovm/) 量測 nano 7 的記憶體用到哪裡，並嘗試修改壓縮記憶體的分頁器。它的修補都還沒收進預設核心。
- [watchos/nanobridge/](watchos/nanobridge/) 放預編譯著色器、可重現的基線執行，以及 watchOS 4.3.2 的第一批核心工作。它的頁表修補已收進 2.2.2 的預設核心。
- [watchos/nanotranslate/](watchos/nanotranslate/) 為較舊的 iPod nano 6 事先翻譯 watchOS 程式碼，因為 nano 6 的處理器不能直接執行。它是實驗性的，已暫停，也還沒在真 iPod 上跑過。

[腳本與部署說明](watchos/README.md)

## 從原始碼建置

### 產生 watchOS 2.1 實機用的檔案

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

先用 `third_party/NanoEmu/emulator/build.sh` 建好 NanoEmu。原始碼資料夾的路徑不能有空白或冒號：QEMU 的建置處理不了，腳本遇到會直接停下。

```sh
watchos/run/run-emu-ctl.sh demo \
  w2/xnu_ios_wos2_n31audio.bin \
  w2/wos2.1-music.hfs \
  '85:shot,200:quit'
```

設定 `NANO7_AUDIO_OUT=output.wav`，就能同時把聲音存成 44.1 kHz、16 位元立體聲的原始 PCM。

### 在 NanoEmu 裡插 Lightning EarPods（預設關閉）

從 NanoEmu 選單選擇「Lightning EarPods」來插拔耳機，也可用 `NANO7_LIGHTNING=earpods` 啟動。線控會改變耳機輸出音量，watchOS 的音量指示不會跟著變。機身音量鍵仍用來轉動錶冠。

這需要依序套用補丁 0038、0050、0051、0052 建出的核心，並在開機參數加上 `n31_adsp=1 n31_lightning=1`：

```sh
P=$PWD/watchos/patches
N31_EXTRA_PATCHES="$P/0038-n31-avc-engine.patch:$P/0050-n31-adsp-driver.patch:$P/0051-n31-lightning-earpods.patch:$P/0052-n31-mikey-volume-bypass-crown.patch" \
N31_BOOTARGS_EXTRA="n31_adsp=1 n31_lightning=1" N31_KOUT=$PWD/xnu_earpods.bin \
  bash watchos/rebuild/21-build-kernel-all.sh
```

公開測試版核心沒有這項功能。虛擬 EarPods 只驗過單聲道。

### 透過 USB 複製音樂，以及從 Finder 同步

```sh
# 透過 USB 把整理好的音樂複製到連線中的 nano
python3 watchos/tools/usbmux_sync.py ~/Music/MyPlaylist/

# 測試 Finder 同步握手
python3 watchos/tools/finder_bridge.py --self-test
```

### 檢查實機上的 watchOS 2.1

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
