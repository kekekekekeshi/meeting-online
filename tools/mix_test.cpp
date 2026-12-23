// tools/mix_test.cpp
// 单元测试：多路混音软限幅（common/audio_mix.h）。
//  1) 正常范围内软限幅近似恒等；
//  2) 多路累加越界时被平滑压缩回 [−32768, 32767]（不硬削波、不越界）；
//  3) 单路不越界 → 输出不变；
//  4) 全零 → 全零。
// 用法: mix_test
#include <cstdint>
#include <cstdio>
#include <vector>

#include "common/audio_mix.h"

namespace {
int g_fail = 0;
#define CHECK(cond)                                            \
  do {                                                         \
    if (!(cond)) {                                             \
      std::printf("  FAIL: %s (line %d)\n", #cond, __LINE__); \
      ++g_fail;                                                \
    }                                                          \
  } while (0)

// 模拟 N 路混音：每路给定峰值幅度（正弦用近似常数幅），累加后软限幅。
std::vector<int16_t> mixSources(const std::vector<int16_t>& peaks, int n) {
  std::vector<int16_t> out(n, 0);
  for (int i = 0; i < n; ++i) {
    // 每路用一个常数幅（峰值）近似一路语音
    int32_t acc = 0;
    for (size_t s = 0; s < peaks.size(); ++s) acc += peaks[s];
    out[i] = mmedia::softLimit(acc);
  }
  return out;
}
}  // namespace

int main() {
  // ---- 1) 软膝以下（|s|<=28000）恒等 ----
  {
    const int samples[] = {0, 100, -100, 1, -1, 16000, -16000, 20000, -20000, 28000, -28000};
    for (int s : samples) {
      int16_t r = mmedia::softLimit(s);
      CHECK(r == s);  // 软膝以下严格恒等
    }
  }
  // ---- 2) 适度越界（2×20000=40000）→ 平滑压缩，介于上限与软膝之间 ----
  {
    const std::vector<int16_t> peaks = {20000, 20000};
    auto out = mixSources(peaks, 8);  // 每点累加 = 40000
    for (auto v : out) {
      CHECK(v >= -32768);
      CHECK(v <= 32767);
    }
    CHECK(out[0] >= 28000);   // 不低于软膝
    CHECK(out[0] <= 32767);
    CHECK(out[0] < 32767);    // 平滑压缩，未硬触顶（体现软膝）
  }
  // ---- 3) 极端越界（4×30000=120000）→ 饱和到上限，仍不越界 ----
  {
    const std::vector<int16_t> peaks = {30000, 30000, 30000, 30000};
    auto out = mixSources(peaks, 8);
    for (auto v : out) {
      CHECK(v >= -32768);
      CHECK(v <= 32767);
    }
    CHECK(out[0] >= 32000);  // 接近上限（饱和），远大于 0
  }
  // ---- 4) 单路不越界 → 恒等 ----
  {
    const std::vector<int16_t> peaks = {12345};
    auto out = mixSources(peaks, 4);
    for (auto v : out) CHECK(v == 12345);
  }
  // ---- 5) 全零 → 全零 ----
  {
    const std::vector<int16_t> peaks = {0, 0, 0};
    auto out = mixSources(peaks, 4);
    for (auto v : out) CHECK(v == 0);
  }
  // ---- 6) 负向极端越界 → 平滑饱和到下限，不越界 ----
  {
    const std::vector<int16_t> peaks = {-30000, -30000, -30000, -30000};
    auto out = mixSources(peaks, 4);
    for (auto v : out) {
      CHECK(v >= -32768);
      CHECK(v <= 32767);
    }
    CHECK(out[0] <= -32000);  // 接近下限（饱和）
  }

  if (g_fail == 0) {
    std::printf("RESULT: OK (audio soft-limit mixing)\n");
    return 0;
  }
  std::printf("RESULT: FAIL (%d checks failed)\n", g_fail);
  return 1;
}
