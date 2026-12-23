#!/usr/bin/env bash
# macOS 依赖引导（Homebrew）。
# 运行后可直接 cmake 构建。
set -euo pipefail

echo "==> [macOS] 检查/安装依赖 (Homebrew) ..."
command -v brew >/dev/null 2>&1 || { echo "未找到 brew，请先安装: https://brew.sh"; exit 1; }

pkgs=(ffmpeg sdl2-compat opus cmake ninja)
for p in "${pkgs[@]}"; do
  if brew list "$p" >/dev/null 2>&1; then
    echo "    [ok] $p 已安装"
  else
    echo "    [install] $p"
    brew install "$p"
  fi
done

echo
echo "==> 完成。配置并构建："
echo "    cmake -S . -B build -G Ninja"
echo "    cmake --build build -j"
echo
echo "==> 运行："
echo "    ./build/bin/meeting-server"
echo "    ./build/bin/meeting-client"
