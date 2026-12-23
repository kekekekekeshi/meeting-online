// tools/codec_test.cpp
// 单进程 round-trip 测试：测试图案 -> x264 编码 -> FU-A 分片 -> 重组 -> H.264 解码。
// 用于隔离“视频解码为 0”是 RTP 分片/重组问题还是解码器问题。
#include "client/media/test_pattern.h"
#include "client/media/video_codec.h"
#include "common/h264_rtp.h"

#include <cstdio>
#include <cstring>
#include <vector>

int main() {
  mmedia::VideoEncoder enc;
  if (!enc.init(640, 360, 15, 500000)) {
    std::printf("encoder init failed\n");
    return 1;
  }
  mmedia::TestPatternSource pat;
  pat.start("", 640, 360, 15);

  AVFrame* f = av_frame_alloc();
  AVPacket* pkt = av_packet_alloc();
  std::vector<std::vector<uint8_t>> aunits;
  for (int i = 0; i < 60; ++i) {
    if (!pat.readFrame(f)) break;
    enc.sendFrame(f);
    while (enc.receivePacket(pkt)) {
      std::vector<uint8_t> v(pkt->data, pkt->data + pkt->size);
      aunits.push_back(v);
      av_packet_unref(pkt);
    }
  }
  std::printf("encoded AUs: %zu\n", aunits.size());
  if (aunits.empty()) return 1;

  // 分片 + 重组
  mh264::Reassembler reasm;
  std::vector<std::vector<uint8_t>> reassembled;
  for (auto& au : aunits) {
    auto frags = mh264::fragment(au.data(), au.size(), mh264::kDefaultMtu);
    for (size_t i = 0; i < frags.size(); ++i) {
      const bool marker = (i + 1 == frags.size());
      std::vector<uint8_t> out;
      if (reasm.feed(frags[i].data(), frags[i].size(), marker, out) && !out.empty())
        reassembled.push_back(std::move(out));
    }
  }
  std::printf("reassembled AUs: %zu\n", reassembled.size());

  // 用原始 FFmpeg 解码器解码重组后的 AU
  const AVCodec* dc = avcodec_find_decoder(AV_CODEC_ID_H264);
  if (!dc) {
    std::printf("no h264 decoder\n");
    return 1;
  }
  AVCodecContext* dctx = avcodec_alloc_context3(dc);
  if (avcodec_open2(dctx, dc, nullptr) < 0) {
    std::printf("decoder open failed\n");
    return 1;
  }
  AVFrame* df = av_frame_alloc();
  AVPacket* dp = av_packet_alloc();
  int frames = 0;
  for (auto& au : reassembled) {
    av_new_packet(dp, static_cast<int>(au.size()));
    std::memcpy(dp->data, au.data(), au.size());
    dp->size = static_cast<int>(au.size());
    avcodec_send_packet(dctx, dp);
    av_packet_unref(dp);
    while (avcodec_receive_frame(dctx, df) == 0) {
      frames++;
      av_frame_unref(df);
    }
  }
  std::printf("decoded frames: %d\n", frames);
  std::printf(frames > 0 ? "RESULT: OK (round-trip works)\n" : "RESULT: FAIL (no frames)\n");
  return frames > 0 ? 0 : 1;
}
