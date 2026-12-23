#!/usr/bin/env bash
# Phase 4 双端音视频联调（TURN 中继下行）：起 turn-server-cli + meeting-server(带 TURN 参数)
# + A/B 两端 --force-turn，验证 SFU 把下行发到 TURN 中继、经中继送达客户端并解码。
# 用法: tools/run_av_turn_test.sh <bin_dir> <sig_port> <turn_port>
set -u
BIN="${1:-build/bin}"
SIGPORT="${2:-18700}"
TURNPORT="${3:-34780}"
SRV="$BIN/meeting-server"
AV="$BIN/av-cli"
SIG="$BIN/sig-cli"
TURN="$BIN/turn-server-cli"
HOST="127.0.0.1"

LOGDIR="/tmp/avturn_$$"
mkdir -p "$LOGDIR"

"$TURN" --listen "$HOST:$TURNPORT" --bind "$HOST" \
        --user user1 --realm testrealm --nonce nonce123 --password secret \
        > "$LOGDIR/turn.log" 2>&1 &
TURNPID=$!
sleep 0.5

"$SRV" --listen "$HOST:$SIGPORT" --media-ip "$HOST" \
       --turn-server "$HOST" --turn-port "$TURNPORT" \
       --turn-username user1 --turn-realm testrealm --turn-nonce nonce123 --turn-password secret \
       > "$LOGDIR/srv.log" 2>&1 &
SRVPID=$!
sleep 1

"$SIG" --server "$HOST:$SIGPORT" --user c --name C create=TP watch=1 > "$LOGDIR/c.log" 2>&1
ROOMID=$(grep -o 'ROOMID=[a-z0-9]*' "$LOGDIR/c.log" | head -1 | cut -d= -f2)
if [ -z "$ROOMID" ]; then
  echo "建房失败"; kill "$SRVPID" "$TURNPID" 2>/dev/null; exit 1
fi
echo "roomId=$ROOMID  turn=$HOST:$TURNPORT"

"$AV" --server "$HOST:$SIGPORT" --user A --name A --room "$ROOMID" --testpattern --force-turn --duration 9 > "$LOGDIR/A.log" 2>&1 &
APID=$!
sleep 3
"$AV" --server "$HOST:$SIGPORT" --user B --name B --room "$ROOMID" --testpattern --force-turn --duration 6 > "$LOGDIR/B.log" 2>&1 &
BPID=$!

wait "$APID"; AEC=$?
wait "$BPID"; BEC=$?
kill "$SRVPID" "$TURNPID" 2>/dev/null
wait "$SRVPID" "$TURNPID" 2>/dev/null

echo "=== TURN 服务器 ==="; grep -E "allocated relay|permission|listening" "$LOGDIR/turn.log" | head
echo "=== 服务器转发(末尾) ==="; grep "fwd" "$LOGDIR/srv.log" | tail -3
echo "=== 服务器下行登记 ==="; grep "downlink reg" "$LOGDIR/srv.log"
echo "=== A ==="; grep -E "ice\]|ICE 下行|上行视频RTP|下行解码视频帧数|下行解码音频帧数" "$LOGDIR/A.log"
echo "=== B ==="; grep -E "ice\]|ICE 下行|上行视频RTP|下行解码视频帧数|下行解码音频帧数" "$LOGDIR/B.log"
echo "=== 退出码 A=$AEC B=$BEC ==="
echo "日志目录: $LOGDIR"
