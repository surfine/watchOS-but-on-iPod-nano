# 在 iPod nano 第 7 代上跑 watchOS

[English](README.md) | 正體中文

<img src="watchos/screenshots/social-preview.jpg" width="100%" alt="在 iPod nano 上執行的 watchOS">

<sub>產品圖 © Apple。螢幕內容是 watchOS 2.1 與 2.2.2 的真實截圖。</sub>

**最薄的 watchOS 裝置：5.4 毫米。**

iPod nano 第 7 代有一塊 240×432 的觸控螢幕、五顆實體按鍵和 64 MB 記憶體。本專案讓它跑 Apple 原廠的 watchOS，不需要配對 iPhone。它也不必戴在手腕上：拿在手裡看時間，就是一只懷錶。watchOS 2.1 和兩個 watchOS 1.0 NonUI 版本（Apple 內部的工廠韌體）能在真機上跑；watchOS 2.2、2.2.1 和 2.2.2 能在 [NanoEmu](https://github.com/tenspav/NanoEmu) 模擬器裡跑。

本專案是 [iOSOniPodNano](https://github.com/nfzerox/iOSOniPodNano) 的獨立衍生版本。

## nano 缺的硬體，用 watchOS 自己的辦法補

nano 不是為 watchOS 設計的，它少了數位錶冠、壓力感應和能跑著色器的 GPU，也沒有配對的 iPhone。每一項缺口，本專案都先找 watchOS 本來就有的替代路徑，找不到才自己補。這樣錶面、選單和設定的行為，盡量保持跟 Apple Watch 上一樣。

| nano 缺的 | 補法 |
| --- | --- |
| 數位錶冠 | 音量加和音量減送出 watchOS 的錶冠捲動事件。按住音量加，會從 App 格狀畫面一路放大進入錶面，跟連續轉動錶冠一樣。 |
| 壓力感應（Force Touch） | nano 回報自己的螢幕沒有 Force Touch。watchOS 就改走它為這種螢幕準備的長按路徑，叫出錶面切換器。 |
| 能跑著色器的 GPU | 錶面用的 OpenGL ES 2.0 在 CPU 上執行，著色器可以先在 Mac 上編譯好。 |
| 足夠的記憶體 | 核心用 LZ4 壓縮記憶體，每個映像檔只跑 nano 用得到的 daemon。 |
| 配對的 iPhone | 歌曲從 Mac 同步進來。系統設成獨立模式，「音樂」App 直接讀本機的曲庫。 |
| Apple Watch 的螢幕比例 | 錶面和 App 格狀畫面重新排到 240×432 的整個螢幕上（目前在 watchOS 2.2.2）。 |

## 能做什麼

- 跑 watchOS 的 Carousel：錶面、App 格狀畫面、在 App 之間切換，以及 Apple 原廠的 App。每個 App 在哪個版本打得開，以下面的截圖和「還沒做到的事」為準：例如鬧鐘只在 2.1 和 2.2.1 截到，2.2.2 的音樂 App 只到主選單。
- 用 nano 的五顆按鍵操作手錶。Home 是按下數位錶冠，音量加和音量減是轉動錶冠，播放／暫停是返回，電源鍵負責睡眠和喚醒。
- 在 watchOS 2.2.2 上（目前只在 NanoEmu 測過），長按換錶面，共 14 個，包括 Hermès。輕點螢幕會喚醒它，最後一次觸控後亮 70 秒。
- 透過 3.5 mm 耳機孔出聲：在模擬器裡用系統的音訊播放器量測過。
- 不用 iPhone，從 Mac 把歌曲和播放列表放進磁碟映像檔。音樂 App 能打開主選單，從曲庫選歌播放還沒做到。讓 Finder 像同步 iPod 一樣同步 nano 的工具還是實驗性的，沒有實測過。

## 截圖

以下截圖都是 NanoEmu 實際開機時截下的畫面，解析度是 nano 原生的 240×432，沒有修圖。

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

### watchOS 2.2.2：每一個錶面

錶面庫裡的 14 個錶面都來自 watchOS 2.2.2（13V604）的同一次開機。沒截到全螢幕的，表格照實寫出來，不拿別的版本頂替。

| 錶面 | 截圖 | 狀態 |
| --- | --- | --- |
| 實用 | <img src="watchos/screenshots/watchos222/face-01-utility.png" width="120" alt="實用"> | 全螢幕 |
| 模組化 | <img src="watchos/screenshots/watchos222/face-02-modular.png" width="120" alt="模組化"> | 全螢幕 |
| 簡約 | <img src="watchos/screenshots/watchos222/face-03-simple.png" width="120" alt="簡約"> | 全螢幕 |
| 動態 | <img src="watchos/screenshots/watchos222/face-04-motion.png" width="120" alt="動態"> | 影片全螢幕播放，經 H.264 解碼器（測試版 release，NanoEmu）；截圖是之前拍的 |
| 縮時攝影 | <img src="watchos/screenshots/watchos222/face-05-timelapse-switcher.png" width="120" alt="縮時攝影"> | 影片全螢幕播放，經 H.264 解碼器（測試版 release，NanoEmu）；截圖是錶面切換器 |
| 天文 | <img src="watchos/screenshots/watchos222/face-06-astronomy.png" width="120" alt="天文"> | 全螢幕 |
| 色彩 | <img src="watchos/screenshots/watchos222/face-07-color.png" width="120" alt="色彩"> | 全螢幕 |
| 相簿與照片 | <img src="watchos/screenshots/watchos222/face-08-09-photos-empty.png" width="120" alt="相簿與照片"> | 空白狀態：目前沒有 iPhone 就無法加入照片 |
| 太陽 | <img src="watchos/screenshots/watchos222/face-10-solar.png" width="120" alt="太陽"> | 全螢幕 |
| 計時碼錶 | <img src="watchos/screenshots/watchos222/face-11-chronograph.png" width="120" alt="計時碼錶"> | 全螢幕 |
| 米奇 | <img src="watchos/screenshots/watchos222/face-12-mickey-switcher.png" width="120" alt="米奇"> | 只截到錶面切換器；這次沒截到全螢幕 |
| 特大 | <img src="watchos/screenshots/watchos222/face-13-xlarge.png" width="120" alt="特大"> | 全螢幕 |
| Hermès | <img src="watchos/screenshots/watchos222/face-14-hermes.png" width="120" alt="Hermès"> | 全螢幕 |

### watchOS 2.2.2 的 App

<p>
  <img src="watchos/screenshots/watchos222/app-appgrid.png" width="120" alt="App 格狀畫面">
  <img src="watchos/screenshots/watchos222/app-settings.png" width="120" alt="設定">
  <img src="watchos/screenshots/watchos222/app-settings-general.png" width="120" alt="設定 › 一般">
  <img src="watchos/screenshots/watchos222/app-settings-reduce-motion.png" width="120" alt="設定 › 減少動態效果">
  <img src="watchos/screenshots/watchos222/app-settings-nightstand.png" width="120" alt="設定 › 床頭鐘模式">
  <img src="watchos/screenshots/watchos222/app-music.png" width="120" alt="音樂">
  <img src="watchos/screenshots/watchos222/app-worldclock.png" width="120" alt="世界時鐘">
  <img src="watchos/screenshots/watchos222/app-calendar.png" width="120" alt="行事曆">
  <img src="watchos/screenshots/watchos222/app-photos.png" width="120" alt="照片">
</p>

依序是 App 格狀畫面、設定、一般、減少動態效果、床頭鐘模式、音樂、世界時鐘、行事曆和照片，來自同一版本的幾次開機。音樂 App 不用 iPhone 就能打開主選單；從曲庫選歌還沒做到。世界時鐘、行事曆和照片還沒有同步任何資料，所以停在各自的空白畫面。計時器、鬧鐘、活動，以及音樂 App 的第一次開啟，在模擬器裡還進不到畫面，詳見「還沒做到的事」。下面 2.2.1 的碼錶和鬧鐘可以先當參考。

聲音截不了圖，所以用量測代替。在 NanoEmu 的 watchOS 2.2.2 上，系統的音訊播放器把一個 440 Hz 的 WAV 和一個 660 Hz 的 AAC 檔播到耳機路徑。模擬器的音訊輸出錄到的音高約為 440 Hz 和 665 Hz，音量與檔案一致。

### watchOS 2.2、2.2.1 與 2.2.2

<p>
  <img src="watchos/screenshots/watchos22-appgrid.png" width="160" alt="watchOS 2.2 App 格狀畫面">
  <img src="watchos/screenshots/watchos221-settings.png" width="160" alt="watchOS 2.2.1 設定">
  <img src="watchos/screenshots/watchos221-stopwatch.png" width="160" alt="watchOS 2.2.1 碼錶">
  <img src="watchos/screenshots/watchos221-alarm.png" width="160" alt="watchOS 2.2.1 鬧鐘">
  <img src="watchos/screenshots/watchos222-settings-general.png" width="160" alt="watchOS 2.2.2 設定 › 一般">
</p>

依序是 2.2 的 App 格狀畫面，2.2.1 的設定、碼錶和鬧鐘，以及 2.2.2 的設定 › 一般。需要 iPhone 的 App（例如訊息、郵件、地圖、天氣）沒有放進這些映像檔，以節省記憶體。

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
| watchOS 2.2.2（13V604） | 還沒測試 | 可用，錶面也畫得出來。開機進到錶面 |

## 在 iPod nano 上安裝 watchOS

本專案不散布任何 Apple 軟體。watchOS 2.1 的系統映像檔由你在自己的 Mac 上，用 Apple 的還原檔製作；release 只提供屬於本專案的部分。

你需要：

- 一台已經裝好 [NanoApps](https://github.com/nfzerox/NanoApps#download-and-install-nanoapps) 的 iPod nano 第 7 代。
- 一台裝了 Python 3、有大約 6 GB 可用空間的 Mac，以及一條 Lightning 線。
- [ipsw](https://github.com/blacktop/ipsw)：`brew install blacktop/tap/ipsw`

步驟：

1. 從[最新的 release](../../releases/latest) 下載 `xnu_watchos.bin`、`libn31ui.dylib` 和原始碼。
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

watchOS 2.2.2 另有一個[測試版 release](../../releases/tag/watchos-2.2.2)，包含所有錶面和 H.264 影片錶面。目前只在 NanoEmu 裡測過。步驟寫在它的 release 頁面上，沒有 nano 也能在 Mac 上用 NanoEmu 試。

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

用長按，就像 iPhone 用 Haptic Touch 取代 3D Touch 那樣。目前只有 watchOS 2.2.2 能這樣換錶面；watchOS 2.1 固定用 X-Large 錶面。

## 還沒做到的事

下面每一項都是可以動手的地方。你不需要有 iPod：NanoEmu 能在 Mac 上跑每一個版本。

- 長按已經能打開錶面切換器。App 裡的 Force Touch 選單（例如「新增鬧鐘」）還沒檢查。
- 音樂 App 第一次打開時，可能超過 watchOS 允許的啟動時間，然後被關掉。從音樂 App 點歌播放還沒檢查。
- 照片和相簿錶面停在空白狀態。沒有 iPhone，目前還沒辦法把照片放進去。
- 動態和縮時攝影錶面的 H.264 影片在 NanoEmu 裡會播放。實體 nano 上的 H.264 路徑還沒測試。
- 開機時的黑畫面要好幾分鐘，幀率和觸控反應也還沒量過。
- 計時器、活動和音樂在 2.2.2 的模擬器裡進不到第一個畫面：watchOS 等了 60 秒就放棄，並重新啟動錶面。鬧鐘打得開。
- 需要 iPhone 的 App（例如訊息、郵件、地圖）不能用。
- watchOS 3.0 和 4.3.2 還進不到介面。
- 不支援 Lightning 耳機，請用 3.5 mm 耳機孔。這一項要實作 USB Audio Class。

工作的先後順序和各版本的進度分級在 [ROADMAP.zh-TW.md](ROADMAP.zh-TW.md)。腳本、shim 和部署細節的說明在 [watchos/README.md](watchos/README.md)。

## 技術概覽

本專案使用 [iOSOniPodNano](https://github.com/nfzerox/iOSOniPodNano) 的核心，也就是移植到 nano S5L8740 晶片上的 ARM XNU，再把它延伸到能跑 watchOS。watchOS 2 以後的版本是為 armv7k ABI 建置的。在 `n31_armv7k=1` 開機參數下，核心會轉換那些在 armv7k 上排列不同的系統呼叫。記憶體壓縮在 [n31_zpager.c](xnu/osfmk/vm/n31_zpager.c)。

畫面由 CPU 繪製。核心把一個小函式庫 [caprobe.c](watchos/shims/caprobe.c) 載入到每個 App 裡。它把 Carousel 和前景 App 畫進同一塊共享畫面，再交給[顯示驅動程式](xnu/iokit/Drivers/KernelBuiltIn/ARM/AppleARMPlatform/IOS7LeoDisplay.cpp)。按鍵對應、Force Touch 的回報和「音樂」App 的本機播放，也都在這個函式庫裡。

錶面需要的 OpenGL ES 2.0 由 [ngl.c](watchos/nanogles/sw/ngl.c) 實作，在 Carousel 裡取代 Apple 的版本。著色器由它自己的 [GLSL 編譯器](watchos/nanogles/sw/ngsl.c) 處理；[ngsl_aotgen.c](watchos/nanogles/tools/ngsl_aotgen.c) 能在 Mac 上把著色器先編成 C 程式碼。深度和模板緩衝區只在有繪製用到時才配置，這是它放得進 nano 記憶體的原因。

音樂同步分兩部分。在 Mac 上，[sync_music.py](watchos/tools/sync_music.py) 把歌曲和播放列表寫進磁碟映像檔，[usbmux_sync.py](watchos/tools/usbmux_sync.py) 透過 USB 複製過去。要用 Finder 同步時，[n31_sync_shim.c](watchos/shims/n31_sync_shim.c) 讓 nano 以 iPod 的身分回應，[finder_bridge.py](watchos/tools/finder_bridge.py) 在 Mac 上轉譯同步協定。

兩個 watchOS 1.0 版本都是 NonUI 版本，也就是 Apple 做工程測試和產線測試用的工廠韌體。它們開機後沒有手錶介面，只有一個啟動測試 App 的啟動器。`12S12130e` 開的是 SwitchBoard，也就是 Apple NonUI 版本的啟動器。它為 armv7 建置，不是 armv7k，這是它成為第一個在 nano 上啟動的手錶系統的原因。`12S34501f` 開的是 Sightglass，Apple 的診斷啟動器，介面比 SwitchBoard 更適合手錶的螢幕。Sightglass 列出測試 App 和腳本，也能重新開機或讓螢幕保持常亮。`12S12130e` 裡沒有 Sightglass，`12S34501f` 則兩個啟動器都有。在 nano 上跑 Sightglass 時，用[一個小替身](watchos/shims/sg_avstub.c)代替 nano 上沒有的音訊服務。根據 [BetaWiki](https://betawiki.net/wiki/WatchOS_1)，`12S12130e` 是已知最早的 watchOS 版本，出現在 2013 年 12 月的 Apple Watch 原型機上；它收錄的 `12S34500n` 照片也顯示同樣的 Sightglass。

另有三條支線，各放在自己的資料夾：

- [watchos/nanovm/](watchos/nanovm/) 量測 nano 7 的記憶體用到哪裡，並嘗試修改壓縮記憶體的分頁器。它的修補都還沒收進預設核心。
- [watchos/nanobridge/](watchos/nanobridge/) 放預編譯著色器、可重現的基線執行，以及 watchOS 4.3.2 的第一批核心工作。它的頁表修補已收進 2.2.2 的預設核心。
- [watchos/nanotranslate/](watchos/nanotranslate/) 為較舊的 iPod nano 6 事先翻譯 watchOS 程式碼，因為 nano 6 的處理器不能直接執行。它是實驗性的，已暫停，也還沒在真 iPod 上跑過。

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

先用 `third_party/NanoEmu/emulator/build.sh` 建好 NanoEmu。原始碼資料夾的路徑不能有空白或冒號：QEMU 的建置處理不了，腳本遇到會直接停下。

```sh
watchos/run/run-emu-ctl.sh demo \
  w2/xnu_ios_wos2_n31audio.bin \
  w2/wos2.1-music.hfs \
  '85:shot,200:quit'
```

設定 `NANO7_AUDIO_OUT=output.wav`，就能同時把聲音存成 44.1 kHz、16 位元立體聲的原始 PCM。

### 在 NanoEmu 裡插 Lightning EarPods（預設關閉）

NanoEmu 可以插上一副虛擬的 Lightning EarPods。插上後，watchOS 的聲音會改從 EarPods 出來，線控的音量鍵會直接調 EarPods 本身的輸出音量。watchOS 2.2.2 不理音量鍵，所以這個音量和手錶自己的音量是分開的，手錶上的音量顯示不會跟著變；拔掉時播放會暫停。在 NanoEmu 選單選「Lightning EarPods」可以插上或拔掉；啟動時加 `NANO7_LIGHTNING=earpods`，開機時就已經插著。

這需要依序套用補丁 0038、0050、0051 建出的核心，並在開機參數加上 `n31_adsp=1 n31_lightning=1`：

```sh
P=$PWD/watchos/patches
N31_EXTRA_PATCHES="$P/0038-n31-avc-engine.patch:$P/0050-n31-adsp-driver.patch:$P/0051-n31-lightning-earpods.patch:$P/0052-n31-mikey-volume-bypass-crown.patch" \
N31_BOOTARGS_EXTRA="n31_adsp=1 n31_lightning=1" N31_KOUT=$PWD/xnu_earpods.bin \
  bash watchos/rebuild/21-build-kernel-all.sh
```

release 的核心沒有包含這項功能。目前只驗過單聲道，立體聲還沒驗證。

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
