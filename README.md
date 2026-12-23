# meeting-online（C/C++ 多人在线会议系统）

基于 **SFU（Selective Forwarding Unit）** 架构的多人在线会议软件，支持：

- **会议室管理**：创建 / 列表 / 加入 / 离开、成员上限、成员上下线广播
- **在线语音**：多人同时说话、相互可听（Opus 编码，客户端本地多路混音）
- **在线视频**：多人视频同屏网格（H.264/libx264，SDL GPU 直显）
- **在线文本消息**：房内实时聊天
- **多人同时音视频**：SFU 服务器只转发不转码，每客户端上送 1 路语音 + 1 路视频，扇出给其余所有人
- **支持公网**：SFU 架构下媒体恒走 `客户端↔SFU`，NAT 穿透只需上行打洞 + 严格防火墙下的 TURN 兜底
- **跨平台**：macOS / Linux / Windows（媒体栈统一经 FFmpeg + SDL）

## 架构

```
[客户端] mic→Opus / cam→H.264  --RTP(UDP)-->  [SFU 会议服务器]  --RTP(UDP)扇出-->  [其余客户端]
[客户端] 信令(TCP, 长度前缀JSON): 房间管理 / 成员列表 / 文本聊天 / 静音·关摄像头状态 / ICE·TURN 协商
```

每个客户端**解码所有人的语音并本地混音**、**解码所有远端视频渲染成网格**，从而实现“多人同时音视频”。

## 技术栈

| 用途 | 库 |
|---|---|
| 视频采集/编解码（H.264 用 libx264） | FFmpeg (avdevice/avcodec/avutil/swscale) |
| 音频 I/O（麦克风 + 扬声器混音）/ 窗口 / 视频渲染 | SDL2 |
| 语音编码 | Opus (libopus) |
| 网络 I/O（TCP 信令 + UDP 媒体） | 自实现跨平台 socket 层 `common/platform_net`（POSIX + Winsock） |
| 文本渲染 | FreeType + 系统 CJK 字体（`common/text_font`，按 `pickFontPath` 选择，可用 `--font`/`MEETING_FONT` 覆盖） |
| 信令 JSON | nlohmann/json（单头文件，vendor） |
| 构建 | CMake + Ninja |

> 说明：本方案**不依赖 Boost 与 SDL2_ttf**，仅需预装 FFmpeg / SDL2 / Opus 三库，跨平台可复现构建。

## 目录结构

```
meeting-online/
├── CMakeLists.txt
├── deps/            # 三平台依赖引导脚本
├── common/          # 跨模块基础：version / platform_net / protocol / rtp / stun / turn / text_font
├── server/          # SFU 会议服务器（信令 + 房间管理 + 媒体转发）
└── client/          # 会议客户端（SDL GUI + 音视频媒体栈 + 信令客户端）
```

## 构建

### macOS
```bash
./deps/bootstrap-mac.sh          # 安装 ffmpeg / sdl2-compat / opus / cmake / ninja
cmake -S . -B build -G Ninja
cmake --build build -j
```

### Linux (Debian/Ubuntu)
```bash
./deps/bootstrap-linux.sh        # apt 安装开发库
cmake -S . -B build -G Ninja
cmake --build build -j
```

### Windows
```powershell
powershell -ExecutionPolicy Bypass -File deps/fetch-deps-win.ps1   # vcpkg(SDL2/opus) + 预编译 FFmpeg
cmake -S . -B build -G Ninja `
    -DCMAKE_TOOLCHAIN_FILE=$env:VCPKG_ROOT\scripts\buildsystems\vcpkg.cmake `
    -DFFMPEG_ROOT=<脚本解压出的 ffmpeg 目录>
cmake --build build --config Release -j
```

产物位于 `build/bin/`（`meeting-server`、`meeting-client`）。

## 运行（示意，随阶段逐步可用）

```bash
# 终端 1：启动 SFU 服务器
./build/bin/meeting-server --listen 0.0.0.0:8000

# 终端 2..N：启动客户端（不同用户名）
./build/bin/meeting-client --server <服务器IP>:8000 --user alice
./build/bin/meeting-client --server <服务器IP>:8000 --user bob
```

## 公网穿透（Phase 4：STUN/TURN 兜底）

SFU 架构下媒体恒走 `客户端→SFU→客户端`，无客户端两两打洞。绝大多数 NAT 对"客户端↔单一 SFU"这条腿天然可达（上行打洞建立 pinhole，SFU 从上行源地址学习客户端映射后回发即可）。仅**严格防火墙（禁止入站 UDP）**需要 TURN 兜底。

客户端 ICE agent 的流程：
1. **直连探测**：向 SFU 发 STUN Binding 请求（SFU 兼任 STUN 服务器），能收到响应即直连可达 → 用 SFU 从上行源学习到的地址下行（默认路径，零额外开销）。
2. **TURN 回退**：直连不可达且服务器下发了 TURN 参数时 → 向 TURN 申请中继地址、对 SFU 建权限、把中继地址经 `register-downlink` 登记给 SFU → SFU 把下行发到中继，经 TURN 送达客户端。

相关组件：
- `common/stun`（STUN Binding 客户端 + 服务器响应构造）、`common/turn_client`（TURN 客户端：Allocate/CreatePermission/Data，长期凭据 MESSAGE-INTEGRITY）、`common/md5`（MD5/HMAC-MD5）。
- `client/ice_agent`（直连探测 + TURN 回退 + 下行端点登记 + TURN 接收线程）。
- 服务器：`hello-ack` 下发 TURN 参数、SFU 上行 socket 应答 STUN、`register-downlink` 登记下行端点覆盖（优先于学习值）。
- `turn-server-cli`：内置精简多客户端 TURN 服务器（供内网/沙箱联调；**生产请部署 coturn**）。

### 启用 TURN 并联调
```bash
# 终端 1：启动 TURN 服务器（生产用 coturn；此处用内置精简版）
./build/bin/turn-server-cli --listen 0.0.0.0:3478

# 终端 2：启动 SFU（--turn-server 下发 TURN 参数给客户端）
./build/bin/meeting-server --listen 0.0.0.0:8000 \
    --turn-server <TURN_IP> --turn-port 3478 \
    --turn-username user1 --turn-realm testrealm --turn-nonce nonce123 --turn-password secret

# 终端 3..N：客户端（直连优先，严格防火墙自动回退 TURN）
./build/bin/meeting-client --server <SFU_IP>:8000 --user alice
```

### 自动化联调脚本
```bash
./tools/run_av_test.sh     build/bin 18600     # 双端直连音视频
./tools/run_av_turn_test.sh build/bin 18700 34780  # 双端 TURN 中继下行（--force-turn）
./build/bin/stun-test      # STUN 往返单测
./build/bin/turn-test      # TURN allocate+permission+relay 单测
./build/bin/codec-test     # H.264 RTP 分片/重组/解码 往返单测
```

> **沙箱/内网说明**：本仓库的联调脚本在单机（127.0.0.1）上验证了「直连」与「TURN 中继」两条下行路径均能端到端解码（SFU 转发到 TURN 中继 → 中继送达客户端）。**真·跨 NAT/公网**需多台不同网络（云主机 + 本地 NAT 后）的机器配合一个公网 SFU(+coturn) 才能验证，沙箱内无法复现；但 STUN/TURN/ICE 协议栈与回退逻辑已按 RFC 实现并通过上述单测与联调。

## 弱网与体验打磨（Phase 5）

### 弱网抗抖动
- **音频抖动缓冲**（`client/media/audio_jitter`）：按 RTP 时间戳排序、60ms 起播（2880 采样）/ 120ms 上限，短缺口（≤20ms）静音填充，抑制抖动导致的卡顿/爆音。
- **视频 PLI 关键帧请求**：接收端按 SSRC 检测 RTP 序号跳变（丢包 → 花屏）→ 经信令 `pli` 请求发送端 → 发送端重开编码器使下一帧为带 SPS/PPS 的 IDR，接收端据此重同步（`client/media/video_codec` + `common/protocol`）。
- **视频自动码率**：`MediaClient::autoAdjustVideoBitrate(容量比)` 在 120kbps~2Mbps 间线性调码率（编码器热切换 `setBitrate`）；预留带宽估计接口，可按探测结果驱动。

### 会议体验
- **聚焦/网格布局**（`common/video_layout` 纯函数 + GUI 渲染）：按 `F` 键切换。聚焦模式下**活跃说话人**（最近 1s 电平最高且过阈值）占 2/3 大窗、其余成员排右侧竖条并高亮说话者；无人说话时自动回退网格。
- **断线自动重连（保留会议）**：信令客户端接收线程独占 socket，断线后周期自动重连并**重新加入原房间**；GUI 在重连成功后自动重启媒体管道（上行端口可能已变）并刷新房间列表。
- **设备热插拔**：相机持续读帧失败→判定断开，自动降级测试图案并每 10s 重探相机（恢复即切回）；麦克风缓冲持续为空→判定断开并周期重连；事件经 `setDeviceCallback` 上报，GUI 以系统消息提示。

### 质量保障
- **单元测试**（10 个，全部 `RESULT: OK`）：
```bash
./build/bin/protocol-test   # 信令消息编解码往返（含中文/转义/未知字段）
./build/bin/rtp-test        # RTP 头 + H.264 FU-A 分片/重组 字节级一致
./build/bin/mix-test        # 多路混音 + 软限幅
./build/bin/jitter-test     # 抖动缓冲：乱序/丢包/时戳回绕
./build/bin/pli-test        # 强制关键帧后首个访问单元含 IDR
./build/bin/bitrate-test    # setBitrate 实际输出码率显著变化
./build/bin/layout-test     # 网格/聚焦布局几何（覆盖窗口边界）
./build/bin/codec-test      # H.264 编码→RTP 分片→重组→解码 round-trip
./build/bin/stun-test       # STUN Binding 往返
./build/bin/turn-test       # TURN allocate+permission+relay
```
- **Sanitizer**（可选，CI 冒烟用）：`cmake -S . -B build-asan -DMEETING_SANITIZER=asan`（`ubsan`/`tsan` 同理，依赖未插桩、仅本项目代码插桩）。本机已验证 UBSan 全量单测 + 双端 AV 冒烟通过。
- **三平台 CI 冒烟**：`tools/ci_smoke.sh [bin_dir] [--with-av]`（单测恒跑；`--with-av` 追加双端 AV 端到端，需真实声卡）；`.github/workflows/ci.yml` 覆盖 macOS/Linux/Windows 三平台 编译+单测。

## 分阶段交付

| 阶段 | 内容 | 可验证结果 |
|---|---|---|
| Phase 0 | 工程骨架 + 跨平台构建 | 两可执行文件打印版本/依赖信息 |
| Phase 1 | 信令 + 会议室管理 + 文本消息 | 建房→列表→加入→互发文本→离开 |
| Phase 2 | 多人同时语音（Opus + SFU 转发） | 多人互听 |
| Phase 3 | 多人同时视频（H.264 + 网格渲染） | 多人同屏画面 + 互听 |
| Phase 4 | 公网穿透（STUN/TURN 兜底） | 跨 NAT 音视频 + TURN 兜底 |
| Phase 5 | 弱网/体验/质量打磨 | 抖动缓冲+PLI+自动码率、聚焦/活跃说话人、断线重连、设备热插拔、10 项单测+sanitizer+三平台 CI |

## 授权

FFmpeg 为 LGPL/GPL（视 libx264 等组件而定），SDL2 为 zlib 许可，Opus 为 BSD 许可。本项目源码以 MIT 许可提供（见后续 LICENSE 文件）。
