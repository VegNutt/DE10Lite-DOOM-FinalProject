# DE10-Lite DOOM

數位系統期末專題：在 DE10-Lite 上放一顆開源 RISC-V 軟核（VexRiscv，以 LiteX 組成 SoC），執行 C 語言版 DOOM，畫面從 VGA 輸出，用板上按鍵等 I/O 操作。

提案內容見 [docs/proposal.md](docs/proposal.md)。

## 資料夾

| 路徑 | 內容 |
|---|---|
| `hw/` | 硬體：SoC 定義（LiteX，Python 描述電路）與 Quartus 建置腳本 |
| `sw/` | 韌體：DOOM 移植層（`port/`）、開機與系統呼叫（`fw/`）、Makefile |
| `sim/` | 模擬：`isa/` 指令集模擬器、`litex/` 全系統模擬 |
| `tools/` | 環境安裝、記憶體配置產生器、映像製作 |
| `config/memmap.json` | 記憶體配置的唯一定義 |
| `third_party/doomgeneric/` | DOOM 原始碼（GPL-2.0），版本見 `docs/third-party.md` |
| `docs/` | 提案、簡報；`docs/evidence/<號>/` 放各組員的驗證截圖與 log |

## 怎麼交

1. Fork 本 repo，從 `dev` 開分支，名稱 `w12/<號>-<主題>`，例如 `w12/2-vga`。
2. 把自己負責的檔案放到跟原本相同的相對路徑，驗證截圖與 log 放 `docs/evidence/<號>/`。
3. 從你的 fork 開 PR，base 選本 repo 的 `dev`，由 1 號審核合併。

## 授權

GPL-2.0（見 `LICENSE`）。
