// tools/pli_test.cpp
// 单元测试：VideoEncoder::forceKeyframe()（PLI 关键帧请求的发送端响应）。
//  1) 首帧应为 IDR（新编码器起始）；
//  2) 中段自然帧为 P 帧（keyint=30，未到期不出关键帧）；
//  3) forceKeyframe() 后下一帧应为 IDR（带 SPS/PPS，供接收端重同步）。
// 用法: pli_test
#include <cstdio>
#include <vector>

#include "client/media/test_pattern.h"
#include "client/media/video_codec.h"
#include "common/h264_rtp.h"

namespace {
int g_fail = 0;
#define CHECK(cond)                                            \
  do {                                                         \
    if (!(cond)) {                                             \
      std::printf("  FAIL: %s (line %d)\n", #cond, __LINE__); \
      ++g_fail;                                                \
    }                                                          \
  } while (0)
}  // namespace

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

  bool frame0Idr = false;
  bool midKeyframe = false;  // 前 10 帧内不应出现第二个关键帧（keyint=30）
  for (int i = 0; i < 10; ++i) {
    if (!pat.readFrame(f)) break;
    enc.sendFrame(f);
    while (enc.receivePacket(pkt)) {
      const bool idr = mh264::hasIdrNalu(pkt->data, static_cast<size_t>(pkt->size));
      if (i == 0)
        frame0Idr = frame0Idr || idr;
      else if (idr)
        midKeyframe = true;
      av_packet_unref(pkt);
    }
  }
  CHECK(frame0Idr);      // 首帧是 IDR
  CHECK(!midKeyframe);   // 未到期无额外关键帧

  // 响应 PLI：强制下一帧为 IDR
  enc.forceKeyframe();
  bool pliIdr = false;
  if (pat.readFrame(f)) {
    enc.sendFrame(f);
    while (enc.receivePacket(pkt)) {
      if (mh264::hasIdrNalu(pkt->data, static_cast<size_t>(pkt->size))) pliIdr = true;
      av_packet_unref(pkt);
    }
  }
  CHECK(pliIdr);  // forceKeyframe 后下一帧为 IDR

  av_frame_free(&f);
  av_packet_free(&pkt);
  if (g_fail == 0) {
    std::printf("RESULT: OK (forceKeyframe produces IDR)\n");
    return 0;
  }
  std::printf("RESULT: FAIL (%d checks failed)\n", g_fail);
  return 1;
}
