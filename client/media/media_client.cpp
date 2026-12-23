// client/media/media_client.cpp
#include "client/media/media_client.h"

#include <chrono>
#include <cstdio>

#include "common/rtp.h"

namespace mmedia {

MediaClient::~MediaClient() { stop(); }

bool MediaClient::start(const std::string& serverMediaIp, int uplinkPort, uint32_t audioSsrc,
                        uint32_t videoSsrc, const std::string& camDevice,
                        bool forceTestPattern) {
  if (running_.load()) return true;
  SDL_InitSubSystem(SDL_INIT_AUDIO);  // 确保音频子系统可用（幂等）
  uplinkIp_ = serverMediaIp;
  uplinkPort_ = uplinkPort;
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
  // 视频：优先相机（除非强制测试图案），失败则回退测试图案
  videoEncOk_ = videoEnc_.init(videoW_, videoH_, videoFps_, 500000);
  if (videoEncOk_) {
    bool useCam = !forceTestPattern && videoCap_.start(camDevice, videoW_, videoH_, videoFps_);
    if (useCam) {
      videoSrc_ = &videoCap_;
    } else {
      if (!forceTestPattern) std::fprintf(stderr, "[media] 相机不可用，回退测试图案\n");
      testPat_.start(camDevice, videoW_, videoH_, videoFps_);
      videoSrc_ = &testPat_;
    }
  } else {
    std::fprintf(stderr, "[media] video encoder init failed (将无本机视频)\n");
    videoSrc_ = nullptr;
  }

  running_.store(true);
  sendAudioThread_ = std::thread([this] { senderAudioLoop(); });
  if (videoEncOk_ && videoSrc_) sendVideoThread_ = std::thread([this] { senderVideoLoop(); });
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
  videoCap_.stop();
  testPat_.stop();
  videoSrc_ = nullptr;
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
void MediaClient::setCamOff(bool off) { camOff_.store(off); }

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
    if (got < OpusStream::kFrame) {
      std::this_thread::sleep_for(std::chrono::milliseconds(2));
      continue;
    }
    if (muted_.load())
      for (int i = 0; i < OpusStream::kFrame; ++i) pcm[i] = 0;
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
    if (!videoSrc_ || !videoSrc_->active() || camOff_.load()) {
      std::this_thread::sleep_for(std::chrono::milliseconds(30));
      continue;
    }
    if (!videoSrc_->readFrame(frame)) {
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
      auto* buf = playback_.source(userId);
      if (buf) buf->write(apcm, frames);
    }
  } else if (h.payloadType == mrtp::kPtH264) {
    rxVideoPkts_.fetch_add(1);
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
