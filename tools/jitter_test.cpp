// tools/jitter_test.cpp
// 单元测试：音频抖动缓冲（AudioJitterBuffer）。
//  1) 顺序帧：未达起播深度(60ms)时不输出，达到后按时间戳顺序交付；
//  2) 乱序到达：仍按 RTP 时间戳顺序交付；
//  3) 丢包间隙：用静音补齐并继续。
// 约定：48k，每帧 960 样本(20ms)；帧 ts 的样本值 = 帧序号+1（便于验证顺序）。
// 用法: jitter_test
#include <cstdio>
#include <vector>

#include "client/media/audio_jitter.h"

namespace {
int g_fail = 0;
#define CHECK(cond)                                            \
  do {                                                         \
    if (!(cond)) {                                             \
      std::printf("  FAIL: %s (line %d)\n", #cond, __LINE__); \
      ++g_fail;                                                \
    }                                                          \
  } while (0)

constexpr int kF = 960;  // 每帧样本数（20ms @48k）

// 生成一帧：960 个样本，值 = tag
std::vector<int16_t> frame(int tag) {
  std::vector<int16_t> v(kF, static_cast<int16_t>(tag));
  return v;
}
void pushFrame(mmedia::AudioJitterBuffer& jb, uint32_t ts, int tag) {
  auto f = frame(tag);
  jb.push(ts, f.data(), static_cast<int>(f.size()));
}
}  // namespace

int main() {
  // ---- 1) 顺序 + 起播深度 ----
  {
    mmedia::AudioJitterBuffer jb{2880, 5760};  // 60ms 起播
    pushFrame(jb, 0, 1);
    int16_t out[2048];
    CHECK(jb.pop(out, kF) == 0);  // 仅 1 帧(20ms) < 60ms，未起播
    pushFrame(jb, 960, 2);
    CHECK(jb.pop(out, kF) == 0);  // 2 帧(40ms) < 60ms
    pushFrame(jb, 1920, 3);       // 3 帧(60ms) → 起播
    int n = jb.pop(out, kF);
    CHECK(n == kF);
    bool allOne = true;
    for (int i = 0; i < n; ++i) allOne = allOne && (out[i] == 1);
    CHECK(allOne);  // 第一帧 tag=1
    n = jb.pop(out, kF);
    CHECK(n == kF);
    CHECK(out[0] == 2 && out[kF - 1] == 2);  // 第二帧 tag=2
    n = jb.pop(out, kF);
    CHECK(n == kF);
    CHECK(out[0] == 3);  // 第三帧 tag=3
  }
  // ---- 2) 乱序到达 → 按 ts 顺序交付 ----
  {
    mmedia::AudioJitterBuffer jb{2880, 5760};
    pushFrame(jb, 1920, 3);  // 先送第 3 帧
    pushFrame(jb, 0, 1);     // 再送第 1 帧
    pushFrame(jb, 960, 2);   // 再送第 2 帧（此时满 60ms 起播）
    int16_t out[2048];
    int n = jb.pop(out, kF);
    CHECK(n == kF);
    CHECK(out[0] == 1);  // 按 ts 顺序：先 tag=1
    n = jb.pop(out, kF);
    CHECK(n == kF);
    CHECK(out[0] == 2);
    n = jb.pop(out, kF);
    CHECK(n == kF);
    CHECK(out[0] == 3);
  }
  // ---- 3) 丢包间隙 → 静音补齐 ----
  {
    mmedia::AudioJitterBuffer jb{2880, 5760};
    pushFrame(jb, 0, 1);
    pushFrame(jb, 960, 2);
    pushFrame(jb, 1920, 3);  // 起播
    pushFrame(jb, 3840, 4);  // 跳过 ts=2880（丢一帧）→ 2880..3840 之间是间隙
    int16_t out[4096];
    // 交付前 3 帧（0,960,1920）
    int n = jb.pop(out, 3 * kF);
    CHECK(n == 3 * kF);
    CHECK(out[0] == 1);
    CHECK(out[kF] == 2);
    CHECK(out[2 * kF] == 3);
    // 下一次 pop：应先用静音补齐 2880..3840（960 个 0），再交付 tag=4
    n = jb.pop(out, 2 * kF);
    CHECK(n == 2 * kF);
    // 前 960 是静音（间隙），后 960 是 tag=4
    bool gapZero = true;
    for (int i = 0; i < kF; ++i) gapZero = gapZero && (out[i] == 0);
    CHECK(gapZero);
    CHECK(out[kF] == 4);
  }
  // ---- 4) clear 复位 ----
  {
    mmedia::AudioJitterBuffer jb{1920, 5760};
    pushFrame(jb, 0, 1);
    pushFrame(jb, 960, 2);  // 起播(1920)
    int16_t out[2048];
    jb.pop(out, kF);
    jb.clear();
    CHECK(jb.pop(out, kF) == 0);  // 复位后未起播
    CHECK(jb.bufferedFrames() == 0);
  }

  if (g_fail == 0) {
    std::printf("RESULT: OK (audio jitter buffer)\n");
    return 0;
  }
  std::printf("RESULT: FAIL (%d checks failed)\n", g_fail);
  return 1;
}
