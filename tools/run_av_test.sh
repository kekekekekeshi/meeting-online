#!/usr/bin/env bash
# 双端音视频端到端测试脚本：在单一 shell 内管理 server/A/B 三个进程，
# 避免外部清理导致的提前终止。用法: tools/run_av_test.sh <bin_dir> <port>
set -u
BIN="${1:-build/bin}"
PORT="${2:-18100}"
SRV="$BIN/meeting-server"
AV="$BIN/av-cli"
SIG="$BIN/sig-cli"

LOGDIR="/tmp/avtest_$$"
mkdir -p "$LOGDIR"

"$SRV" --listen 127.0.0.1:"$PORT" --media-ip 127.0.0.1 > "$LOGDIR/srv.log" 2>&1 &
SRVPID=$!
sleep 1

"$SIG" --server 127.0.0.1:"$PORT" --user c --name C create=TP watch=1 > "$LOGDIR/c.log" 2>&1
ROOMID=$(grep -o 'ROOMID=[a-z0-9]*' "$LOGDIR/c.log" | head -1 | cut -d= -f2)
if [ -z "$ROOMID" ]; then echo "建房失败"; kill "$SRVPID" 2>/dev/null; exit 1; fi
echo "roomId=$ROOMID"

# A 发送端(测试图案, 9s)
"$AV" --server 127.0.0.1:"$PORT" --user A --name A --room "$ROOMID" --testpattern --duration 9 > "$LOGDIR/A.log" 2>&1 &
APID=$!
sleep 3
# B 接收端(测试图案, 6s)
"$AV" --server 127.0.0.1:"$PORT" --user B --name B --room "$ROOMID" --testpattern --duration 6 > "$LOGDIR/B.log" 2>&1 &
BPID=$!

wait "$APID"; AEC=$?
wait "$BPID"; BEC=$?
kill "$SRVPID" 2>/dev/null
wait "$SRVPID" 2>/dev/null

echo "=== 服务器转发(末尾) ==="; grep "fwd" "$LOGDIR/srv.log" | tail -4
echo "=== A(发送端) ==="; grep -E "video=|上行视频RTP|上行音频RTP" "$LOGDIR/A.log"
echo "=== B(接收端) vdbg ==="; grep "vdbg" "$LOGDIR/B.log" | tail -3
echo "=== B 统计 ==="; grep -E "下行解码视频帧数|下行解码音频帧数" "$LOGDIR/B.log"
echo "=== 退出码 A=$AEC B=$BEC ==="
echo "日志目录: $LOGDIR"
