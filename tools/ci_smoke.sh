#!/usr/bin/env bash
# 三平台 CI 冒烟脚本：编译产物 + 全部单测（+ 可选双端音视频端到端）。
# 用法:
#   tools/ci_smoke.sh [bin_dir]                 # 默认 build/bin，只跑单测
#   tools/ci_smoke.sh [bin_dir] --with-av       # 追加双端 AV 冒烟(直连 + TURN，需音频设备)
# 说明:
#   * 纯单测段在无音频/摄像头设备的 CI runner 上也能跑；
#   * --with-av 需要真实声卡（macOS/Windows/Linux 桌面机或带音频的自建 runner）。
set -u
BIN="${1:-build/bin}"
RUN_AV=0
[ "${2:-}" = "--with-av" ] && RUN_AV=1

[ -d "$BIN" ] || { echo "bin 目录不存在: $BIN"; exit 2; }

fail=0
run() {  # run <名称> <命令...>
  local name="$1"; shift
  echo "=== [CI] $name ==="
  if "$@"; then
    echo "=== [CI] $name: PASS ==="
  else
    echo "=== [CI] $name: FAIL ==="
    fail=1
  fi
}

# ---- 单测（纯逻辑 / 回环网络，无需音频设备） ----
for t in protocol rtp mix jitter layout codec pli bitrate stun turn; do
  [ -x "$BIN/$t-test" ] || { echo "缺少可执行: $BIN/$t-test"; fail=1; continue; }
  run "unit:$t" "$BIN/$t-test"
done

# ---- 双端音视频端到端（可选） ----
if [ "$RUN_AV" = 1 ]; then
  run "av:direct" ./tools/run_av_test.sh "$BIN" 18660
  if [ -x "$BIN/turn-server-cli" ]; then
    run "av:turn" ./tools/run_av_turn_test.sh "$BIN" 18670 34780
  fi
fi

echo
if [ "$fail" = 0 ]; then
  echo "[CI] smoke ALL PASS"
else
  echo "[CI] smoke FAILED"
fi
exit "$fail"
