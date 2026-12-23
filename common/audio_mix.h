// common/audio_mix.h
// 多路语音混音的"软限幅"（header-only，供 AudioPlayback 回调与单元测试共用）。
// 正常范围 [−32768, 32767] 内基本恒等；超出时平滑压缩回范围内，避免硬削波（爆音）。
#pragma once

#include <cmath>
#include <cstdint>

namespace mmedia {

// 软膝（soft-knee）软限幅：
//  · |s| <= kKnee（28000）：恒等（正常单路/多路信号不受影响）；
//  · |s| > kKnee：用 tanh 平滑压缩，|s|→∞ 时趋于 ±32767（不硬削波、不越界）。
// 相比硬截幅（爆音）或全段 tanh（连正常信号都衰减），软膝只在接近/超过满幅时介入。
inline int16_t softLimit(int32_t s) {
  constexpr double kKnee = 28000.0;      // 软膝起点
  constexpr double kHead = 32767.0 - kKnee;  // 4767，压缩可用余量
  if (s >= -kKnee && s <= kKnee) return static_cast<int16_t>(s);  // 正常范围恒等
  const double sign = (s >= 0) ? 1.0 : -1.0;
  const double a = std::fabs(static_cast<double>(s));
  double out = kKnee + kHead * std::tanh((a - kKnee) / kHead);
  if (out > 32767.0) out = 32767.0;
  out *= sign;
  if (out > 32767.0) out = 32767.0;
  if (out < -32768.0) out = -32768.0;
  return static_cast<int16_t>(std::lround(out));
}

// 把一个累加和（多路叠加，可能越界）软限幅成 int16。
inline int16_t limitAccum(int32_t acc) { return softLimit(acc); }

}  // namespace mmedia
