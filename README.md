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
| 文本渲染 | 内置位图字体 `common/bitmap_font` |
| 信令 JSON | nlohmann/json（单头文件，vendor） |
| 构建 | CMake + Ninja |

> 说明：本方案**不依赖 Boost 与 SDL2_ttf**，仅需预装 FFmpeg / SDL2 / Opus 三库，跨平台可复现构建。

## 目录结构

```
meeting-online/
├── CMakeLists.txt
├── deps/            # 三平台依赖引导脚本
├── common/          # 跨模块基础：version / platform_net / protocol / rtp / stun / turn / bitmap_font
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

## 分阶段交付

| 阶段 | 内容 | 可验证结果 |
|---|---|---|
| Phase 0 | 工程骨架 + 跨平台构建 | 两可执行文件打印版本/依赖信息 |
| Phase 1 | 信令 + 会议室管理 + 文本消息 | 建房→列表→加入→互发文本→离开 |
| Phase 2 | 多人同时语音（Opus + SFU 转发） | 多人互听 |
| Phase 3 | 多人同时视频（H.264 + 网格渲染） | 多人同屏画面 + 互听 |
| Phase 4 | 公网穿透（STUN/TURN 兜底） | 跨 NAT 音视频 + TURN 兜底 |
| Phase 5 | 弱网/体验/测试/安全打磨 | 抖动缓冲、PLI、单测、CI |

## 授权

FFmpeg 为 LGPL/GPL（视 libx264 等组件而定），SDL2 为 zlib 许可，Opus 为 BSD 许可。本项目源码以 MIT 许可提供（见后续 LICENSE 文件）。
