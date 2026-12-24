#!/usr/bin/env bash
# Linux 依赖引导（Debian/Ubuntu，apt）。
set -euo pipefail

echo "==> [Linux] 检查/安装依赖 (apt) ..."
if command -v apt-get >/dev/null 2>&1; then
  sudo apt-get update
  sudo apt-get install -y \
    build-essential cmake ninja-build pkg-config \
    libavcodec-dev libavformat-dev libavdevice-dev libavutil-dev libswscale-dev \
    libsdl2-dev libopus-dev libfreetype-dev
else
  echo "未找到 apt-get；请手动安装："
  echo "  g++, cmake, ninja-build, pkg-config,"
  echo "  libavcodec-dev libavformat-dev libavdevice-dev libavutil-dev libswscale-dev,"
  echo "  libsdl2-dev, libopus-dev, libfreetype-dev"
  exit 1
fi

echo
echo "==> 完成。配置并构建："
echo "    cmake -S . -B build -G Ninja"
echo "    cmake --build build -j"
