# 第三方元件

版本資訊記錄於 2026-12-03（WP0）。
LiteX 系列以官方 `litex_setup.py --init --install --config=standard` 取得 master 分支，安裝位置在 WSL `~/tools/litex`（可編輯安裝，不進版本庫）。

| 名稱 | 來源 URL | 版本或 hash | 授權 | 本專案路徑 |
|---|---|---|---|---|
| doomgeneric | https://github.com/ozkl/doomgeneric | `e257a09527062bfb986b6e5e0780839b6cbd5b71`（2026-10-11） | GPL-2.0 | `third_party/doomgeneric/`（保留 `LICENSE`，已移除其他平台的 `doomgeneric_*.c`） |
| LiteX | https://github.com/enjoy-digital/litex | `9feb39a841f1978a68fe0a26fbdd0f799b3a1cb6`（2026-12-03，套件版本 2026.8） | BSD-2-Clause | WSL `~/tools/litex/litex` |
| litex-boards | https://github.com/litex-hub/litex-boards | `a443ff519498e9bc79467d6d7d5a208bf1fee793`（2026-11-26） | BSD-2-Clause | WSL `~/tools/litex/litex-boards` |
| LiteDRAM | https://github.com/enjoy-digital/litedram | `17c5b519091b4b13e53b3df00c9be17f70139ecd`（2026-11-24） | BSD-2-Clause | WSL `~/tools/litex/litedram` |
| LiteEth | https://github.com/enjoy-digital/liteeth | `9c0fae3f19bc4d9dbf261fb52d98a32c8236a2e6`（2026-12-01） | BSD-2-Clause | WSL `~/tools/litex/liteeth` |
| VexRiscv（經 pythondata-cpu-vexriscv） | https://github.com/litex-hub/pythondata-cpu-vexriscv（上游 https://github.com/SpinalHDL/VexRiscv） | `642ecfed1c84460555d6d803d660cc60cfc1ecb6`（2026-06-02，版本 1.0.1.post407） | MIT | WSL `~/tools/litex/pythondata-cpu-vexriscv` |
| stb_image_write | https://github.com/nothings/stb | v1.19（2026-12-03 自 master 取得，`stb_image_write.h` 80947 bytes） | MIT 或 Public Domain | `sw/third_party/stb_image_write.h`（PNG 輸出：L1 的 `sw/port/pc_main.c`、L2 的 `sim/isa/rv32sim.c` 使用） |
| doom1.wad（shareware 1.9） | Internet Archive Wayback 存檔的 `https://distro.ibiblio.org/slitaz/sources/packages/d/doom1.wad` | SHA-1 `5b2e249b9c5133ec987b3ea77596381dc0d6bc1d` | id Software shareware 授權（可原樣散布，不可修改後散布） | `wad/doom1.wad`（不進版本庫，取得方式見 `README.md`） |
