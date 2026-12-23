# Windows 依赖引导。
# 依赖：vcpkg（SDL2 + opus）+ 预编译 FFmpeg（BtbN，因许可原因 vcpkg 不提供）。
# 用法：powershell -ExecutionPolicy Bypass -File deps/fetch-deps-win.ps1
$ErrorActionPreference = "Stop"

$root = Split-Path -Parent $PSScriptRoot
$deps = Join-Path $root "deps/windows"
New-Item -ItemType Directory -Force -Path $deps | Out-Null

# ---- vcpkg: SDL2 + opus ----
$vc = $env:VCPKG_ROOT
Write-Host "==> vcpkg (SDL2 + opus)" -ForegroundColor Cyan
if ($vc) {
  & "$vc\vcpkg.exe" install sdl2:x64-windows opus:x64-windows --triplet x64-windows
} else {
  Write-Warning "未设置 VCPKG_ROOT。请先安装 vcpkg: https://github.com/microsoft/vcpkg 并 export VCPKG_ROOT"
}

# ---- 预编译 FFmpeg (BtbN win64 gpl) ----
Write-Host "==> 下载预编译 FFmpeg (BtbN)" -ForegroundColor Cyan
$url = "https://github.com/BtbN/FFmpeg-Builds/releases/download/latest/ffmpeg-master-latest-win64-gpl.zip"
$zip = Join-Path $deps "ffmpeg.zip"
$ffOut = Join-Path $deps "ffmpeg"
Invoke-WebRequest -Uri $url -OutFile $zip
Expand-Archive -Path $zip -DestinationPath $ffOut -Force
Remove-Item $zip
$ffBin = Get-ChildItem -Path $ffOut -Recurse -Filter "avcodec-*" -ErrorAction SilentlyContinue | Select-Object -First 1
Write-Host "    FFmpeg 已解压到 $ffOut"

Write-Host ""
Write-Host "==> 完成。用 vcpkg 工具链 + FFmpeg 路径配置：" -ForegroundColor Green
Write-Host "    cmake -S . -B build -G Ninja \`"
Write-Host "        -DCMAKE_TOOLCHAIN_FILE=$vc\scripts\buildsystems\vcpkg.cmake \`"
Write-Host "        -DFFMPEG_ROOT=$ffOut"
Write-Host "    cmake --build build --config Release -j"
