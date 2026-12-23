// client/media/media_client.cpp
#include "client/media/media_client.h"

#include <chrono>
#include <cstdio>

#include "common/rtp.h"

namespace mmedia {

MediaClient::~MediaClient() { stop(); }

bool MediaClient::start(const std::string& serverMediaIp, int uplinkPort, uint32_t audioSsrc,
                        uint32_t videoSsrc) {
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
  // 绑定到 0.0.0.0:0（临时端口）；上行包源地址即本端下行端点，供 SFU 学习。
  if (!mnet::bindUdp(sock_, "0.0.0.0", 0)) {
    std::fprintf(stderr, "[media] udp bind failed\n");
    mnet::closeSock(sock_);
    sock_ = mnet::invalid_sock();
    return false;
  }
  if (!encoder_.initEncoder(32000) || !decoder_.initDecoder()) {
    std::fprintf(stderr, "[media] opus init failed\n");
    return false;
  }
  if (!capture_.start(-1, mrtp::kAudioClock)) {
    std::fprintf(stderr, "[media] audio capture start failed (将继续无麦运行)\n");
  }
  if (!playback_.start(mrtp::kAudioClock, -1)) {
    std::fprintf(stderr, "[media] audio playback start failed (将无法听到远端)\n");
    return false;
  }
  running_.store(true);
  sendThread_ = std::thread([this] { senderLoop(); });
  recvThread_ = std::thread([this] { receiverLoop(); });
  std::printf("[media] started -> uplink %s:%d audioSsrc=%u videoSsrc=%u\n", uplinkIp_.c_str(),
              uplinkPort_, myAudioSsrc_, myVideoSsrc_);
  return true;
}

void MediaClient::stop() {
  if (!running_.exchange(false)) {
    // 可能未 start，但仍需清理已开的资源
  }
  if (sendThread_.joinable()) sendThread_.join();
  if (recvThread_.joinable()) recvThread_.join();
  capture_.stop();
  playback_.stop();
  if (sock_ != mnet::invalid_sock()) {
    mnet::closeSock(sock_);
    sock_ = mnet::invalid_sock();
  }
}

void MediaClient::setSource(const std::string& userId, uint32_t audioSsrc, uint32_t videoSsrc) {
  std::lock_guard<std::mutex> lk(ssrcMu_);
  if (audioSsrc != 0) {
    audioSsrcToUser_[audioSsrc] = userId;
    playback_.source(userId);  // 确保播放缓冲存在
  }
  if (videoSsrc != 0) videoSsrcToUser_[videoSsrc] = userId;
}

void MediaClient::removeSource(const std::string& userId) {
  std::lock_guard<std::mutex> lk(ssrcMu_);
  for (auto it = audioSsrcToUser_.begin(); it != audioSsrcToUser_.end();)
    it = (it->second == userId) ? audioSsrcToUser_.erase(it) : ++it;
  for (auto it = videoSsrcToUser_.begin(); it != videoSsrcToUser_.end();)
    it = (it->second == userId) ? videoSsrcToUser_.erase(it) : ++it;
  playback_.removeSource(userId);
}

void MediaClient::setMuted(bool muted) { muted_.store(muted); }

void MediaClient::senderLoop() {
  uint8_t payload[1024];
  int16_t pcm[OpusStream::kFrame];
  while (running_.load()) {
    // 攒满一帧 960 采样（20ms）。
    int got = static_cast<int>(capture_.buffer().read(pcm, OpusStream::kFrame));
    if (got < OpusStream::kFrame) {
      std::this_thread::sleep_for(std::chrono::milliseconds(2));
      continue;
    }
    if (muted_.load()) {
      // 静音：清零以保持时序/SSRC 流活跃（省带宽可改为跳过）。
      for (int i = 0; i < OpusStream::kFrame; ++i) pcm[i] = 0;
    }
    const int n = encoder_.encode(pcm, OpusStream::kFrame, payload, sizeof(payload));
    if (n <= 0) continue;
    uint8_t pkt[1400];
    mrtp::Header h;
    h.payloadType = mrtp::kPtOpus;
    h.marker = false;
    h.seq = audioSeq_++;
    h.timestamp = audioTs_;
    audioTs_ += OpusStream::kFrame;  // 48k, 960 采样/帧
    h.ssrc = myAudioSsrc_;
    size_t off = h.pack(pkt);
    if (off + static_cast<size_t>(n) > sizeof(pkt)) continue;
    for (int i = 0; i < n; ++i) pkt[off + i] = payload[i];
    if (mnet::sendTo(sock_, pkt, off + static_cast<size_t>(n), uplinkIp_, uplinkPort_))
      sentPackets_.fetch_add(1);
  }
}

void MediaClient::receiverLoop() {
  int16_t pcm[OpusStream::kFrame];
  while (running_.load()) {
    std::string fromIp;
    int fromPort = 0;
    const int n = mnet::recvFrom(sock_, rxbuf_, sizeof(rxbuf_), 500, &fromIp, &fromPort);
    if (n <= 0) continue;  // 超时或错误
    mrtp::Header h;
    if (!mrtp::Header::unpack(rxbuf_, static_cast<size_t>(n), h)) continue;
    if (h.payloadType != mrtp::kPtOpus) continue;  // Phase 2 只处理音频
    std::string userId;
    {
      std::lock_guard<std::mutex> lk(ssrcMu_);
      auto it = audioSsrcToUser_.find(h.ssrc);
      if (it == audioSsrcToUser_.end()) continue;  // 未知 SSRC，忽略
      userId = it->second;
    }
    const int frames = decoder_.decode(rxbuf_ + 12, n - 12, pcm, OpusStream::kFrame);
    if (frames > 0) {
      rxDecodedFrames_.fetch_add(1);
      auto* buf = playback_.source(userId);
      if (buf) buf->write(pcm, frames);
    }
  }
}

}  // namespace mmedia
