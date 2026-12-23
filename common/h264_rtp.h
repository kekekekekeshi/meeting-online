// common/h264_rtp.h
// H.264 的 RTP 封装/解封装（RFC 6184）。
//  - 分片器：把一个 annex-b 访问单元(含 00 00 01 起始码)切成若干 RTP 负载
//    （单 NALU 或 FU-A 分片，每个负载含 1/2 字节 H.264 RTP 头）。
//  - 重组器：把 RTP 负载(已去掉 12 字节 RTP 头、保留 H.264 头)重组回
//    annex-b 访问单元（marker 位表示访问单元结束）。
#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace mh264 {

constexpr int kFuAType = 28;            // FU-A
constexpr int kDefaultMtu = 1200;       // 单个 RTP 负载上限(含 H.264 头)

// 分片一个 annex-b 访问单元。
// data/len: 访问单元字节(可含起始码)。返回每个 RTP 负载(含 H.264 头)。
std::vector<std::vector<uint8_t>> fragment(const uint8_t* data, size_t len, int mtu = kDefaultMtu);

// 检测 annex-b 访问单元是否包含 IDR 帧(NAL type 5)。
// 晚加入者据此"等首个关键帧再解码"：编码器 repeat-headers=1 保证 IDR 自带 SPS/PPS，
// 拿到首个 IDR 即可干净起解，避免此前 P 帧因缺 SPS/PPS 报 non-existing PPS。
bool hasIdrNalu(const uint8_t* data, size_t len);

class Reassembler {
public:
  Reassembler() = default;
  // 喂入一个 RTP 负载(已去掉 RTP 头、保留 H.264 头)。inMarker 为 RTP marker 位。
  // 若本包使某个访问单元完整，则输出 annex-b 到 outAUnit 并返回 true。
  bool feed(const uint8_t* payload, size_t len, bool inMarker, std::vector<uint8_t>& outAUnit);
  // 丢弃未完成状态（源切换/重置时调用）。
  void reset();

private:
  void appendNalu(const uint8_t* nalu, size_t naluLen);  // 加起始码写入 aUnit_

  std::vector<uint8_t> fuBuf_;  // FU-A 负载重组
  uint8_t fuIndicator_ = 0;     // 保留 NRI 位
  uint8_t fuType_ = 0;
  bool inFu_ = false;
  std::vector<uint8_t> aUnit_;  // 当前访问单元(annex-b)
};

}  // namespace mh264
