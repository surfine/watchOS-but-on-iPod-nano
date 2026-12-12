# NanoTranslate

**實驗性，已暫停。** NanoTranslate 是給 iPod nano 6 用的，不是 nano 7，也還沒在真機上跑過。

nano 6 的處理器是 ARM1176（ARMv6），watchOS 2 卻是為 armv7k 編的。NanoTranslate 在 Mac 上事先把 armv7k 程式碼翻成 ARMv6，iPod 上跑的就是普通的 ARMv6 程式碼，不需要 JIT，也不需要 CPU 模擬器。翻好的函式保留原本的位址、呼叫慣例和資料佈局，所以沒翻的程式碼照樣能呼叫它。

nano 7 用不到它：nano 7 的 Cortex-A5 可以直接執行 armv7k。

## 驗證過什麼

下面都在 Mac 上跑。ARMv6 的結果來自 Unicorn 的 ARM1176 模型，拿來和它的 Cortex-A7 模型比對。通過只代表兩個模型一致，不代表真的 nano 6 也一樣。

| 項目 | 結果 |
| --- | --- |
| libz 的 adler32 與 crc32 | 42／42 |
| libsystem_c：qsort、bsearch、strtol、strtoul、atoi | 180／180 |
| libsystem_m 的 15 個函式 | 584／584，逐位元一致 |
| memmove、memset 替換版，含重疊與未對齊 | 400／400 |
| `/usr/lib/dyld` 的字串函式 | 1080／1080 |
| 降級 fuzz（`tests/fuzz_lowering.py`，不需要 Apple 檔案） | 69／69 |
| watchOS 2.2.2 整個 shared cache 的函式 | 翻譯 93.58%、原樣執行 5.94%、擋住 0.48% |
| 給 nano 6 的 ARMv6 核心 | 能連結，沒開過機 |

還沒做：在 nano 6 上執行翻譯碼、由核心載入 `.nt` 檔、C++ 例外穿過翻譯碼。

## 目錄

| 路徑 | 內容 |
| --- | --- |
| `nt/xlate.py` | 解碼與 ARMv7→ARMv6 降級 |
| `nt/macho.py` | 讀 dyld shared cache 與 Mach-O |
| `nt/difftest.py` | 在兩個 CPU 模型上跑同一個函式並比對 |
| `nt/ntformat.py` | `.nt` 檔案格式，規格見 `docs/NTFORMAT.md` |
| `replacements/` | 熱點函式的 ARMv6 版本（取自 musl、n72 與 zlib，見 `docs/SOURCES.md`） |
| `tools/ntc.py` | 翻譯一組函式，寫出 `.nt` 檔 |
| `tools/coverage.py`、`tools/hotspots.py` | 整個 cache 的覆蓋率，以及模擬器跑出來的熱點 |
| `tools/qemu-plugin/` | QEMU 區塊計數插件，GPL-2.0-or-later，改寫自 QEMU 的 hotblocks |
| `kernel/` | ARMv6 核心的修補與建置腳本 |
| `docs/DESIGN.md` | 翻譯器的設計 |

## 跑測試

```bash
python3 -m venv .venv && .venv/bin/pip install -r requirements.txt
.venv/bin/python tests/fuzz_lowering.py
NT_DSC=/path/to/dyld_shared_cache_armv7k tests/run_all.sh
```

`run_all.sh` 需要你自己的 watchOS 2.2.2 restore 映像裡的 shared cache，這個 repo 不附。
