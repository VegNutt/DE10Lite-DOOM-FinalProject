#!/usr/bin/env bash
# DE10-Lite DOOM 開發工具安裝（WSL Ubuntu-22.04）
# 用法：在 Windows 終端機執行
#   wsl -d Ubuntu-22.04 -- bash "$(wslpath '<repo 的 Windows 路徑>')/tools/setup_wsl.sh"
#   或先在 WSL 裡 cd 到 repo，再執行  bash tools/setup_wsl.sh
# 只有第 1 步需要 sudo 密碼；其餘裝到 ~/tools 與 ~/.local，可重複執行。全部約 30–60 分鐘（Verilator 編譯最久）。
set -euo pipefail

TOOLS="$HOME/tools"
mkdir -p "$TOOLS" "$HOME/.local/bin"

echo "== 1/5 apt：SDL2、Verilator 編譯相依套件 =="
sudo apt-get update
sudo apt-get install -y git make autoconf g++ flex bison help2man perl ccache \
  libfl2 libfl-dev zlib1g zlib1g-dev libsdl2-dev libpng-dev \
  python3-venv python3-pip ninja-build meson libjson-c-dev libevent-dev

echo "== 2/5 Verilator 5（原始碼編譯，apt 版 4.038 太舊）=="
if ! "$HOME/.local/bin/verilator" --version 2>/dev/null | grep -q '^Verilator 5'; then
  cd "$TOOLS"
  [ -d verilator ] || git clone https://github.com/verilator/verilator.git
  cd verilator
  git fetch --tags
  git checkout v5.030
  autoconf
  ./configure --prefix="$HOME/.local"
  make -j6
  make install
fi

echo "== 3/5 RISC-V GCC（xPack 15.2.0-1）=="
XPACK=xpack-riscv-none-elf-gcc-15.2.0-1
if [ ! -x "$TOOLS/$XPACK/bin/riscv-none-elf-gcc" ]; then
  cd "$TOOLS"
  curl -L -O "https://github.com/xpack-dev-tools/riscv-none-elf-gcc-xpack/releases/download/v15.2.0-1/$XPACK-linux-x64.tar.gz"
  tar xzf "$XPACK-linux-x64.tar.gz"
  rm "$XPACK-linux-x64.tar.gz"
fi

grep -q 'de10lite-doom-tools' "$HOME/.bashrc" || cat >> "$HOME/.bashrc" <<EOF
# de10lite-doom-tools
export PATH="\$HOME/.local/bin:$TOOLS/$XPACK/bin:\$PATH"
EOF
export PATH="$HOME/.local/bin:$TOOLS/$XPACK/bin:$PATH"

echo "== 4/5 LiteX（venv：~/tools/litex-venv）=="
[ -d "$TOOLS/litex-venv" ] || python3 -m venv "$TOOLS/litex-venv"
. "$TOOLS/litex-venv/bin/activate"
pip install -q --upgrade pip wheel setuptools
mkdir -p "$TOOLS/litex" && cd "$TOOLS/litex"
[ -f litex_setup.py ] || curl -L -O https://raw.githubusercontent.com/enjoy-digital/litex/master/litex_setup.py
python litex_setup.py --init --install --config=standard
deactivate

echo "== 5/5 驗證 =="
verilator --version
riscv-none-elf-gcc --version | head -1
sdl2-config --version
"$TOOLS/litex-venv/bin/python" -c "import litex, litedram; print('litex ok')"
echo "完成。"
