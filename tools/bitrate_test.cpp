// tools/bitrate_test.cpp
// 单元测试：视频自动码率（VideoEncoder::setBitrate / MediaClient 码率控制）。
// 用测试图案在两种码率下编码相同帧数，验证高码率产出字节数 > 低码率（证明码率调整生效）。
// 用法: bitrate_test
#include <cstdio>
#include <vector>

#include "client/media/test_pattern.h"
#include "client/media/video_codec.h"

namespace {
int g_fail = 0;
#define CHECK(cond)                                            \
  do {                                                         \
    if (!(cond)) {                                             \
      std::printf("  FAIL: %s (line %d)\n", #cond, __LINE__); \
      ++g_fail;                                                \
    }                                                          \
  } while (0)

// 编码 n 帧，返回总输出字节数
long long encodeNFrames(mmedia::VideoEncoder& enc, mmedia::TestPatternSource& pat, int n) {
  AVFrame* f = av_frame_alloc();
  AVPacket* p = av_packet_alloc();
  long long total = 0;
  for (int i = 0; i < n; ++i) {
    if (!pat.readFrame(f)) break;
    enc.sendFrame(f);
    while (enc.receivePacket(p)) {
      total += p->size;
      av_packet_unref(p);
    }
  }
  av_frame_free(&f);
  av_packet_free(&p);
  return total;
}
}  // namespace

int main() {
  mmedia::VideoEncoder enc;
  if (!enc.init(320, 240, 15, 2000000)) {  // 初始高码率
    std::printf("encoder init failed\n");
    return 1;
  }
  mmedia::TestPatternSource pat;
  pat.start("", 320, 240, 15);

  const int N = 30;
  const long long highSize = encodeNFrames(enc, pat, N);  // 2 Mbps

  enc.setBitrate(120000);  // 降到 120 kbps
  const long long lowSize = encodeNFrames(enc, pat, N);  // 继续编码（帧帧不同，码率主导大小）

  std::printf("high(2Mbps) bytes=%lld  low(120kbps) bytes=%lld\n", highSize, lowSize);
  CHECK(highSize > 0);
  CHECK(lowSize > 0);
  CHECK(highSize > lowSize);  // 高码率产出应明显更大

  if (g_fail == 0) {
    std::printf("RESULT: OK (auto bitrate adjustment effective)\n");
    return 0;
  }
  std::printf("RESULT: FAIL (%d checks failed)\n", g_fail);
  return 1;
}
