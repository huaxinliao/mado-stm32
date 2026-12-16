# mado on STM32469I-Discovery：筆電模擬器

不用板子，在 Mac/Linux 上驗證移植的程式碼。

模擬器直接編譯**專案裡真正的程式碼**：

| 用到的程式碼 | 來源 |
|---|---|
| mado 核心（含 PNG/GIF/TVG 載入器與 lodepng） | `../mado/src/*.c` 與 `../third_party/lodepng/`（不含 `image-jpeg.c`、`draw-pixman.c`、`screen-ops.c`） |
| Demo 程式 | `../apps/*.c`（開哪些 app 跟板子一樣由 `../config.h` 決定，見根目錄的 `make config`） |
| STM32 backend | `../mado/backend/backend_stm32.c`（原封不動） |
| 背景載入、觸控處理、開哪些視窗 | `load_background()`、`touch_poll()`、`init_demo_apps()`，由 Makefile 從 `../firmware/Core/Src/main.c` 直接剪出來 |

只有硬體是假的（見 `fake/main.h`、`ff_shim.c`）：

- LTDC framebuffer → 一塊 800×480 的陣列
- DMA2D → 故意回傳失敗，讓 backend 走它自己的 CPU 備援路徑（同樣的複製與混色公式）
- FT6x06 觸控 → 滑鼠或測試腳本
- SysTick → 模擬時間
- SD 卡（FatFs）→ 直接讀 `../assets/`

所以你改了 `main.c`、backend、mado 或 apps，重新 `make` 就會測到新的程式碼。

## 1. 自動測試（只需要 C 編譯器）

```sh
cd STM_mado/sim
make test
```

Mac 沒有編譯器的話，先執行 `xcode-select --install`。

測試會模擬手指操作，逐項印出 PASS/FAIL：

0. 開機後所有 demo 視窗都建立，而且畫面有畫出東西
1. 點一下視窗 → 它跳到最上層、變成 active（標題列變藍）
2. 拖 Clock 標題列 → 視窗準確跟著手指移動 (+400,+120)，原位置重畫、沒有殘影
3. 在視窗內容區拖 → 視窗**不會**被移動
4. 計算機按 7 + 2 = → 顯示改變；按 CLR → 回到 0
5. 時鐘 2 秒後秒針有動（驗證 `_gettimeofday` / twin timeout）
6. 拖曳快速路徑（DMA2D）和 CPU 完整重畫的結果比對：視窗外完全相同、視窗內誤差在 3 個色階以內；放開後畫面和完整重畫一致
7. 觸控晶片在移動中回傳 `TS_ERROR`（不認得的手勢碼）時，視窗仍然每一步都跟著手指
8. 用 `_` 收合視窗、拖曳收合的視窗、再展開；短暫的觸控中斷不會重複切換

已知問題：第 6 組裡「拖曳 Calculator」和「拖曳 Clock」這 3 項目前會失敗（視窗內誤差最多 60 個色階），原因尚未查明。

最後輸出截圖 `0_start.bmp`、`1_tap.bmp`、`2_drag.bmp`、`3_calc.bmp`、`4_after_drags.bmp`，可以用「預覽程式」打開。

## 2. 互動模擬（滑鼠 = 手指）

```sh
brew install sdl2      # 只要裝一次
cd STM_mado/sim
make run
```

會開一個 800×480 的視窗，就是板子的螢幕：

- 按住並拖標題列 → 移動視窗
- 點視窗 → 跳到最上層
- 點計算機按鍵 → 計算
- 標題列右邊的按鈕 → 縮小、還原
- `S` → 存截圖，`Esc` 或 `Q` → 離開

## 模擬器驗證不到的部分

- **真正的 DMA2D**：模擬時走 CPU 備援路徑，搬的矩形範圍和混色公式相同，但硬體的捨入可能差 1–2 個色階。
- **FT6x06 的座標方向與雜訊**：ST 的 BSP 在橫向模式會自動轉換座標。
- **速度**：筆電比 180 MHz 的 M4 快很多。板子上 `-O0` 會卡，建議把 `mado/src` 改成 `-O2`。

## 清除

```sh
make clean
```
