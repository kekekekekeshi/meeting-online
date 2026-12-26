// client/media/media_client.cpp
#include "client/media/media_client.h"

#include <chrono>
#include <cmath>
#include <cstdio>

#include "common/rtp.h"

namespace {
long long nowMsPl() {
  return std::chrono::duration_cast<std::chrono::milliseconds>(
             std::chrono::steady_clock::now().time_since_epoch())
      .count();
}
}  // namespace

namespace mmedia {

MediaClient::~MediaClient() { stop(); }

bool MediaClient::start(const std::string& serverMediaIp, int uplinkPort, uint32_t audioSsrc,
                        uint32_t videoSsrc, const std::string& camDevice,
                        const std::string& videoMode, bool testPatternOnCamFail) {
  if (running_.load()) return true;
  SDL_InitSubSystem(SDL_INIT_AUDIO);  // 确保音频子系统可用（幂等）
  uplinkIp_ = serverMediaIp;
  uplinkPort_ = uplinkPort;
  camDevice_ = camDevice;
  forceTestPattern_ = (videoMode == "testpattern");
  testPatternOnCamFail_ = testPatternOnCamFail;
  cameraWanted_ = (videoMode == "camera");
  myAudioSsrc_ = audioSsrc;
  myVideoSsrc_ = videoSsrc;

  mnet::initNetwork();
  sock_ = mnet::makeSocket(SOCK_DGRAM);
  if (sock_ == mnet::invalid_sock()) {
    std::fprintf(stderr, "[media] udp socket create failed\n");
    return false;
  }
  if (!mnet::bindUdp(sock_, "0.0.0.0", 0)) {
    std::fprintf(stderr, "[media] udp bind failed\n");
    mnet::closeSock(sock_);
    sock_ = mnet::invalid_sock();
    return false;
  }
  avdevice_register_all();  // 注册 avfoundation/v4l2/dshow 等设备输入输出格式
  if (!audioEnc_.initEncoder(32000) || !audioDec_.initDecoder()) {
    std::fprintf(stderr, "[media] opus init failed\n");
    return false;
  }
  if (!audioCap_.start(-1, mrtp::kAudioClock))
    std::fprintf(stderr, "[media] audio capture start failed (将继续无麦运行)\n");
  if (!playback_.start(mrtp::kAudioClock, -1)) {
    std::fprintf(stderr, "[media] audio playback start failed (将无法听到远端)\n");
    return false;
  }
  // 视频：语音优先——"off"(默认) 不开相机不发视频；"camera" 开相机（失败按策略回退）；
  // "testpattern" 强制测试图案（联调）。
  camFailStreak_ = 0;
  lastCamRetryMs_ = 0;
  micEmptySinceMs_ = 0;
  lastMicRetryMs_ = 0;
  videoEncOk_ = videoEnc_.init(videoW_, videoH_, videoFps_, videoBitrate_.load());
  if (videoEncOk_) {
    if (forceTestPattern_) {
      testPat_.start(camDevice, videoW_, videoH_, videoFps_);
      videoSrc_.store(&testPat_);
    } else if (cameraWanted_ && tryOpenCamera()) {
      videoSrc_.store(&videoCap_);
    } else if (cameraWanted_ && testPatternOnCamFail_) {
      std::fprintf(stderr, "[media] 相机不可用，回退测试图案\n");
      testPat_.start(camDevice, videoW_, videoH_, videoFps_);
      videoSrc_.store(&testPat_);
    } else if (cameraWanted_) {
      std::fprintf(stderr, "[media] 相机不可用，视频保持关闭（可用 setCamOn 开启）\n");
    }
  } else {
    std::fprintf(stderr, "[media] video encoder init failed (将无本机视频)\n");
  }

  running_.store(true);
  sendAudioThread_ = std::thread([this] { senderAudioLoop(); });
  // 视频发送线程常开：无源时空转，支持运行中通过 setCamOn 打开摄像头
  if (videoEncOk_) sendVideoThread_ = std::thread([this] { senderVideoLoop(); });
  recvThread_ = std::thread([this] { receiverLoop(); });
  std::printf("[media] started -> uplink %s:%d aSsrc=%u vSsrc=%u video=%s\n", uplinkIp_.c_str(),
              uplinkPort_, myAudioSsrc_, myVideoSsrc_,
              (videoSrc_ && videoSrc_ == &videoCap_) ? "camera" : (videoSrc_ ? "testpattern" : "off"));
  return true;
}

void MediaClient::stop() {
  running_.store(false);
  if (sendAudioThread_.joinable()) sendAudioThread_.join();
  if (sendVideoThread_.joinable()) sendVideoThread_.join();
  if (recvThread_.joinable()) recvThread_.join();
  audioCap_.stop();
  playback_.stop();
  {
    std::lock_guard<std::mutex> lk(camMu_);
    videoCap_.stop();
  }
  testPat_.stop();
  videoSrc_.store(nullptr);
  cameraWanted_ = false;
  if (sock_ != mnet::invalid_sock()) {
    mnet::closeSock(sock_);
    sock_ = mnet::invalid_sock();
  }
  {
    std::lock_guard<std::mutex> lk(ssrcMu_);
    videoSources_.clear();
    userVideoSsrc_.clear();
    audioSsrcToUser_.clear();
  }
}

void MediaClient::setSource(const std::string& userId, uint32_t audioSsrc, uint32_t videoSsrc) {
  std::lock_guard<std::mutex> lk(ssrcMu_);
  if (audioSsrc != 0) {
    audioSsrcToUser_[audioSsrc] = userId;
    playback_.source(userId);
  }
  if (videoSsrc != 0) {
    userVideoSsrc_[userId] = videoSsrc;
    auto it = videoSources_.find(videoSsrc);
    if (it == videoSources_.end()) {
      auto vs = std::make_shared<VideoSource>();
      vs->decInited = vs->dec.init();
      videoSources_.emplace(videoSsrc, vs);
    }
  }
}

void MediaClient::removeSource(const std::string& userId) {
  std::lock_guard<std::mutex> lk(ssrcMu_);
  for (auto it = audioSsrcToUser_.begin(); it != audioSsrcToUser_.end();)
    it = (it->second == userId) ? audioSsrcToUser_.erase(it) : ++it;
  uint32_t vssrc = 0;
  auto uit = userVideoSsrc_.find(userId);
  if (uit != userVideoSsrc_.end()) {
    vssrc = uit->second;
    userVideoSsrc_.erase(uit);
  }
  videoSources_.erase(vssrc);
  playback_.removeSource(userId);
}

void MediaClient::setMuted(bool muted) { muted_.store(muted); }

bool MediaClient::tryOpenCamera() {
  std::lock_guard<std::mutex> lk(camMu_);
  if (videoCap_.active()) return true;
  const bool ok = videoCap_.start(camDevice_, videoW_, videoH_, videoFps_);
  if (!ok) videoCap_.stop();  // 清失败残留，供下次重探
  return ok;
}

void MediaClient::setCamOn(bool on) {
  cameraWanted_ = on;
  if (on) {
    if (forceTestPattern_ || !videoEncOk_) return;
    if (!videoCap_.active() && tryOpenCamera()) {
      videoSrc_.store(&videoCap_);
      camFailStreak_ = 0;
      deviceNotify("摄像头已开启");
    } else if (!videoCap_.active()) {
      lastCamRetryMs_ = nowMsPl();  // 视频线程将周期重探
      deviceNotify("摄像头不可用（无相机或未获摄像头权限），视频保持关闭");
    }
  } else {
    std::lock_guard<std::mutex> lk(camMu_);
    videoCap_.stop();
    if (videoSrc_ == &videoCap_) videoSrc_.store(nullptr);
  }
}

void MediaClient::requestKeyframe() {
  // 响应 PLI：重开编码器，下一帧即为带 SPS/PPS 的 IDR（接收端据此重同步）。
  videoEnc_.forceKeyframe();
  std::fprintf(stderr, "[pli] 请求关键帧：已强制下一视频帧为 IDR\n");
}

void MediaClient::setVideoBitrate(int bps) {
  if (bps < kMinVideoBps) bps = kMinVideoBps;
  if (bps > kMaxVideoBps) bps = kMaxVideoBps;
  if (videoBitrate_.load() == bps) return;
  videoBitrate_.store(bps);
  videoEnc_.setBitrate(bps);  // 编码器已打开时重配置使其生效
  std::fprintf(stderr, "[bitrate] 视频码率调整为 %d bps\n", bps);
}

void MediaClient::autoAdjustVideoBitrate(double capacityRatio) {
  if (capacityRatio < 0) capacityRatio = 0;
  if (capacityRatio > 1) capacityRatio = 1;
  // 在 [minBps, maxBps] 间线性映射容量比 → 目标码率（粗调）
  const int target = kMinVideoBps +
                     static_cast<int>(capacityRatio * (kMaxVideoBps - kMinVideoBps));
  setVideoBitrate(target);
}

void MediaClient::deviceNotify(const std::string& info) {
  std::fprintf(stderr, "[device] %s\n", info.c_str());
  if (deviceCb_) deviceCb_(info);
}

bool MediaClient::latestVideo(const std::string& userId, const uint8_t*& y, const uint8_t*& u,
                              const uint8_t*& v, int& yPitch, int& uPitch, int& vPitch, int& w,
                              int& h) {
  std::lock_guard<std::mutex> lk(ssrcMu_);
  auto uit = userVideoSsrc_.find(userId);
  if (uit == userVideoSsrc_.end()) return false;
  auto vit = videoSources_.find(uit->second);
  if (vit == videoSources_.end() || !vit->second->latest) return false;
  AVFrame* f = vit->second->latest;
  if (!f || !f->data[0] || f->width <= 0) return false;
  y = f->data[0];
  u = f->data[1];
  v = f->data[2];
  yPitch = f->linesize[0];
  uPitch = f->linesize[1];
  vPitch = f->linesize[2];
  w = f->width;
  h = f->height;
  return true;
}

// ---------------------------------------------------------------------------
// 音频发送
// ---------------------------------------------------------------------------
void MediaClient::senderAudioLoop() {
  uint8_t payload[1024];
  int16_t pcm[OpusStream::kFrame];
  while (running_.load()) {
    const int got = static_cast<int>(audioCap_.buffer().read(pcm, OpusStream::kFrame));
    const long long nowMs = nowMsPl();
    // Phase 5 体验：麦克风热插拔——缓冲持续为空=设备判定断开，停止并重连；
    // 未成功打开（或断开后）则周期尝试打开（覆盖“事后插入麦克风”）。
    if (audioCap_.active()) {
      if (got >= OpusStream::kFrame) {
        micEmptySinceMs_ = 0;
      } else if (micEmptySinceMs_ == 0) {
        micEmptySinceMs_ = nowMs;
      } else if (nowMs - micEmptySinceMs_ > 3000 && nowMs - lastMicRetryMs_ > 3000) {
        lastMicRetryMs_ = nowMs;
        micEmptySinceMs_ = 0;
        audioCap_.stop();
        if (audioCap_.start(-1, mrtp::kAudioClock))
          deviceNotify("麦克风已重连");
        else
          deviceNotify("麦克风仍不可用，继续重试");
        continue;
      }
    } else if (nowMs - lastMicRetryMs_ > 5000) {
      lastMicRetryMs_ = nowMs;
      if (audioCap_.start(-1, mrtp::kAudioClock)) deviceNotify("麦克风已连接");
    }
    if (got < OpusStream::kFrame) {
      std::this_thread::sleep_for(std::chrono::milliseconds(2));
      continue;
    }
    // Phase 5 体验：本端音频电平（RMS→0..1000），供活跃说话人标识
    if (muted_.load()) {
      audioLevel_.store(0);
      for (int i = 0; i < OpusStream::kFrame; ++i) pcm[i] = 0;
    } else {
      long long ss = 0;
      for (int i = 0; i < OpusStream::kFrame; ++i) ss += static_cast<long long>(pcm[i]) * pcm[i];
      const double rms = std::sqrt(static_cast<double>(ss) / OpusStream::kFrame);
      int level = static_cast<int>(rms / 32767.0 * 1000.0);
      if (level > 1000) level = 1000;
      audioLevel_.store(level);
    }
    const int n = audioEnc_.encode(pcm, OpusStream::kFrame, payload, sizeof(payload));
    if (n <= 0) continue;
    uint8_t pkt[1400];
    mrtp::Header h;
    h.payloadType = mrtp::kPtOpus;
    h.marker = false;
    h.seq = audioSeq_++;
    h.timestamp = audioTs_;
    audioTs_ += OpusStream::kFrame;
    h.ssrc = myAudioSsrc_;
    const size_t off = h.pack(pkt);
    if (off + static_cast<size_t>(n) > sizeof(pkt)) continue;
    for (int i = 0; i < n; ++i) pkt[off + i] = payload[i];
    if (mnet::sendTo(sock_, pkt, off + static_cast<size_t>(n), uplinkIp_, uplinkPort_))
      sentAudioPackets_.fetch_add(1);
  }
}

// ---------------------------------------------------------------------------
// 视频发送
// ---------------------------------------------------------------------------
void MediaClient::senderVideoLoop() {
  AVFrame* frame = av_frame_alloc();
  AVPacket* pkt = av_packet_alloc();
  const int frameIntervalMs = videoFps_ > 0 ? 1000 / videoFps_ : 66;  // 按目标帧率限速
  while (running_.load() && frame && pkt) {
    const auto t0 = std::chrono::steady_clock::now();
    IVideoSource* src = videoSrc_.load();
    const long long nowMs = nowMsPl();
    if (!src || !src->active()) {
      // 语音优先：无视频源时空转；若用户想要相机（或相机曾断开），周期重探，
      // 覆盖“会中开摄像头”/“相机事后插入”/“相机断开后恢复”。
      if (!forceTestPattern_ && cameraWanted_ && nowMs - lastCamRetryMs_ > 10000) {
        lastCamRetryMs_ = nowMs;
        if (tryOpenCamera()) {
          videoSrc_.store(&videoCap_);
          camFailStreak_ = 0;
          deviceNotify("相机可用，视频已开启");
        }
      }
      std::this_thread::sleep_for(std::chrono::milliseconds(30));
      continue;
    }
    const bool ok = src->readFrame(frame);
    if (src == &videoCap_) {
      // Phase 5 体验：相机热插拔——持续读帧失败=设备判定断开，关闭视频（语音优先，
      // 不再回退测试图案）并周期重探相机。
      if (!ok) {
        if (++camFailStreak_ < 30) {  // 约 1 秒（每轮 30ms）
          std::this_thread::sleep_for(std::chrono::milliseconds(30));
          continue;
        }
        camFailStreak_ = 0;
        lastCamRetryMs_ = nowMs;
        std::lock_guard<std::mutex> lk(camMu_);
        videoCap_.stop();
        videoSrc_.store(nullptr);
        deviceNotify("相机断开，视频已关闭（将周期重试相机）");
        continue;
      }
      camFailStreak_ = 0;
    } else if (src == &testPat_ && !forceTestPattern_ && cameraWanted_) {
      // 测试图案回退态（仅联调场景）：周期重探相机
      if (nowMs - lastCamRetryMs_ > 10000) {
        lastCamRetryMs_ = nowMs;
        if (tryOpenCamera()) {
          testPat_.stop();
          videoSrc_.store(&videoCap_);
          camFailStreak_ = 0;
          deviceNotify("相机已恢复，切回相机视频");
          continue;
        }
      }
    }
    if (!ok) {
      std::this_thread::sleep_for(std::chrono::milliseconds(30));
      continue;
    }
    videoEnc_.sendFrame(frame);
    if (videoEnc_.receivePacket(pkt)) {
      auto frags = mh264::fragment(pkt->data, pkt->size, mh264::kDefaultMtu);
      for (size_t i = 0; i < frags.size(); ++i) {
        const bool last = (i + 1 == frags.size());
        uint8_t rtp[1400];
        mrtp::Header h;
        h.payloadType = mrtp::kPtH264;
        h.marker = last;
        h.seq = videoSeq_++;
        h.timestamp = videoTs_;
        h.ssrc = myVideoSsrc_;
        const size_t off = h.pack(rtp);
        if (off + frags[i].size() > sizeof(rtp)) continue;
        std::memcpy(rtp + off, frags[i].data(), frags[i].size());
        if (mnet::sendTo(sock_, rtp, off + frags[i].size(), uplinkIp_, uplinkPort_))
          sentVideoPackets_.fetch_add(1);
      }
      videoTs_ += 90000 / videoFps_;
      av_packet_unref(pkt);
    }
    // 按目标帧率限速：补足到 frameIntervalMs
    const int elapsedMs =
        static_cast<int>(std::chrono::duration_cast<std::chrono::milliseconds>(
                             std::chrono::steady_clock::now() - t0)
                            .count());
    if (elapsedMs < frameIntervalMs)
      std::this_thread::sleep_for(std::chrono::milliseconds(frameIntervalMs - elapsedMs));
  }
  if (frame) av_frame_free(&frame);
  if (pkt) av_packet_free(&pkt);
}

// ---------------------------------------------------------------------------
// 接收（音频 + 视频）
// ---------------------------------------------------------------------------
void MediaClient::receiverLoop() {
  while (running_.load()) {
    std::string fromIp;
    int fromPort = 0;
    const int n = mnet::recvFrom(sock_, rxbuf_, sizeof(rxbuf_), 300, &fromIp, &fromPort);
    if (n <= 0) continue;
    feedDownlink(rxbuf_, static_cast<std::size_t>(n));
  }
}

// 喂入一个下行 RTP 包做解码（直连/TURN 共用路径）。
void MediaClient::feedDownlink(const uint8_t* data, std::size_t len) {
  int16_t apcm[OpusStream::kFrame];
  mrtp::Header h;
  if (!mrtp::Header::unpack(data, len, h)) return;

  if (h.payloadType == mrtp::kPtOpus) {
    std::string userId;
    {
      std::lock_guard<std::mutex> lk(ssrcMu_);
      auto it = audioSsrcToUser_.find(h.ssrc);
      if (it == audioSsrcToUser_.end()) return;
      userId = it->second;
    }
    const int frames = audioDec_.decode(data + 12, static_cast<int>(len) - 12, apcm, OpusStream::kFrame);
    if (frames > 0) {
      rxAudioFrames_.fetch_add(1);
      auto* jb = playback_.source(userId);
      if (jb) jb->push(h.timestamp, apcm, frames);  // 按 RTP 时间戳进抖动缓冲
    }
  } else if (h.payloadType == mrtp::kPtH264) {
    rxVideoPkts_.fetch_add(1);
    // Phase 5 弱网（PLI）：按 SSRC 跟踪 RTP 序号，检测丢包间隙 → 请求关键帧（带冷却）。
    {
      std::lock_guard<std::mutex> lk(ssrcMu_);
      auto& init = videoSeqInit_[h.ssrc];
      auto& last = lastVideoSeq_[h.ssrc];
      if (init) {
        const int16_t gap = static_cast<int16_t>(static_cast<uint16_t>(h.seq) - last);
        if (gap > 4) {  // 丢包超阈值
          const long long now = nowMsPl();
          auto& lpli = lastPliMs_[h.ssrc];
          if (now - lpli > 500) {  // 500ms 冷却，避免风暴
            lpli = now;
            std::string uid;
            for (auto& kv : userVideoSsrc_)
              if (kv.second == h.ssrc) {
                uid = kv.first;
                break;
              }
            if (!uid.empty() && pliCb_) pliCb_(uid);
          }
        }
      } else {
        init = true;
      }
      last = h.seq;
    }
    std::shared_ptr<VideoSource> vs;  // 持有副本，防信令线程并发 erase 导致悬垂
    {
      std::lock_guard<std::mutex> lk(ssrcMu_);
      auto it = videoSources_.find(h.ssrc);
      if (it == videoSources_.end()) {
        rxVideoUnknownSsrc_.fetch_add(1);
        return;
      }
      vs = it->second;  // 拷贝 shared_ptr，引用计数 +1
      if (!vs->decInited) return;
    }
    std::vector<uint8_t> aunit;
    if (vs->reasm.feed(data + 12, len - 12, h.marker, aunit)) {
        rxVideoAUnits_.fetch_add(1);
        if (!aunit.empty()) {
          // 晚加入者：首个 IDR 之前的 P 帧缺 SPS/PPS，不送解码器（避免 non-existing PPS 报错）。
          // 编码器 repeat-headers=1 保证每个 IDR 自带 SPS/PPS，拿到首个 IDR 即可干净起解。
          if (!vs->gotKey) {
            if (!mh264::hasIdrNalu(aunit.data(), aunit.size())) return;
            vs->gotKey = true;
          }
          AVPacket pkt;
          av_new_packet(&pkt, static_cast<int>(aunit.size()));
          std::memcpy(pkt.data, aunit.data(), aunit.size());
          pkt.size = static_cast<int>(aunit.size());
          vs->dec.sendPacket(&pkt);
          av_packet_unref(&pkt);
          AVFrame* f = vs->dec.receiveFrame();
          if (f && vs->latest) {  // vs->latest 构造时已分配；空指针时跳过，绝不解引用
            av_frame_unref(vs->latest);
            av_frame_move_ref(vs->latest, f);
            rxVideoFrames_.fetch_add(1);
          }
        }
      }
      if ((rxVideoPkts_.load() & 0x3ff) == 0) {
        std::fprintf(stderr, "[vdbg] pkts=%lld unknownSsrc=%lld aunits=%lld frames=%lld\n",
                     rxVideoPkts_.load(), rxVideoUnknownSsrc_.load(), rxVideoAUnits_.load(),
                     rxVideoFrames_.load());
      }
    }
}

}  // namespace mmedia
