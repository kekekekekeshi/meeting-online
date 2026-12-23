// common/h264_rtp.cpp
#include "common/h264_rtp.h"

#include <cstring>

namespace mh264 {

namespace {
// 在 [data,len) 内按起始码切分 NALU。返回每个 NALU 的 [start,end) 偏移：
// start 指向 NAL 头字节（起始码之后），end 指向下一个起始码的起点（或 len）。
struct NaluRange {
  size_t start;  // NAL 头字节
  size_t end;    // 本 NALU 数据末尾（下一起始码起点）
};

std::vector<NaluRange> parseNalus(const uint8_t* d, size_t len) {
  struct S {
    size_t sc;   // 起始码起点
    size_t hdr;  // NAL 头字节
  };
  std::vector<S> v;
  size_t p = 0;
  while (p + 2 < len) {
    if (d[p] == 0 && d[p + 1] == 0 && d[p + 2] == 1) {
      // 匹配到 00 00 01；NAL 头恒在其后第 3 字节（对 3/4 字节起始码都成立）。
      size_t sc = p;
      if (p >= 1 && d[p - 1] == 0) sc = p - 1;  // 4 字节起始码：回退到首个 0
      const size_t hdr = p + 3;
      if (hdr < len) v.push_back({sc, hdr});
      p = hdr;
    } else {
      ++p;
    }
  }
  std::vector<NaluRange> out;
  for (size_t i = 0; i < v.size(); ++i) {
    NaluRange r;
    r.start = v[i].hdr;
    r.end = (i + 1 < v.size()) ? v[i + 1].sc : len;
    if (r.end > r.start) out.push_back(r);
  }
  return out;
}

void pushStartCode(std::vector<uint8_t>& v) {
  v.push_back(0);
  v.push_back(0);
  v.push_back(1);
}
}  // namespace

std::vector<std::vector<uint8_t>> fragment(const uint8_t* data, size_t len, int mtu) {
  std::vector<std::vector<uint8_t>> out;
  if (mtu < 20) mtu = kDefaultMtu;
  const int maxNaluInPacket = mtu - 1;  // 单 NALU：1 字节头 + 数据
  const int maxFuChunk = mtu - 2;       // FU-A：2 字节头 + 数据

  for (const auto& n : parseNalus(data, len)) {
    const uint8_t* nalu = data + n.start;
    const size_t naluLen = n.end - n.start;
    if (naluLen == 0) continue;
    const uint8_t nalHeader = nalu[0];
    const uint8_t* payload = nalu + 1;
    const size_t payloadLen = naluLen - 1;
    const int nri = nalHeader & 0xE0;

    if (static_cast<int>(naluLen) <= maxNaluInPacket) {
      // 单 NALU 包
      std::vector<uint8_t> pkt(naluLen);
      std::memcpy(pkt.data(), nalu, naluLen);
      out.push_back(std::move(pkt));
    } else {
      // FU-A 分片
      const uint8_t fuIndicator = static_cast<uint8_t>(nri | kFuAType);
      size_t off = 0;
      bool first = true;
      while (off < payloadLen) {
        int chunk = static_cast<int>(payloadLen - off);
        if (chunk > maxFuChunk) chunk = maxFuChunk;
        const bool last = (off + chunk >= payloadLen);
        std::vector<uint8_t> pkt;
        pkt.reserve(2 + chunk);
        pkt.push_back(fuIndicator);
        pkt.push_back(static_cast<uint8_t>(((first ? 0x80 : 0) | (last ? 0x40 : 0)) |
                                               (nalHeader & 0x1F)));
        for (int i = 0; i < chunk; ++i) pkt.push_back(payload[off + i]);
        out.push_back(std::move(pkt));
        off += chunk;
        first = false;
      }
    }
  }
  return out;
}

bool hasIdrNalu(const uint8_t* data, size_t len) {
  if (!data || len < 5) return false;  // 起始码(3) + NAL 头(1) + 至少 1 字节
  for (const auto& n : parseNalus(data, len)) {
    if (n.end - n.start < 1) continue;
    if (((data + n.start)[0] & 0x1F) == 5) return true;  // NAL type 5 = IDR slice
  }
  return false;
}

// ---------------------------------------------------------------------------
// Reassembler
// ---------------------------------------------------------------------------
void Reassembler::appendNalu(const uint8_t* nalu, size_t naluLen) {
  if (naluLen == 0) return;
  pushStartCode(aUnit_);
  for (size_t i = 0; i < naluLen; ++i) aUnit_.push_back(nalu[i]);
}

void Reassembler::reset() {
  fuBuf_.clear();
  aUnit_.clear();
  inFu_ = false;
}

bool Reassembler::feed(const uint8_t* payload, size_t len, bool inMarker,
                       std::vector<uint8_t>& outAUnit) {
  if (len < 1) return false;
  const uint8_t type = payload[0] & 0x1F;

  if (type == kFuAType) {
    if (len < 2) return false;
    const bool s = (payload[1] & 0x80) != 0;
    const bool e = (payload[1] & 0x40) != 0;
    if (s) {
      // 新 FU 开始
      fuIndicator_ = payload[0] & 0xE0;
      fuType_ = payload[1] & 0x1F;
      fuBuf_.clear();
      inFu_ = true;
    }
    if (!inFu_) return false;  // 乱序/丢首片
    const uint8_t* chunk = payload + 2;
    const size_t chunkLen = len - 2;
    for (size_t i = 0; i < chunkLen; ++i) fuBuf_.push_back(chunk[i]);
    if (e) {
      // 重组完整 NALU
      std::vector<uint8_t> nalu;
      nalu.reserve(fuBuf_.size() + 1);
      nalu.push_back(static_cast<uint8_t>(fuIndicator_ | fuType_));
      nalu.insert(nalu.end(), fuBuf_.begin(), fuBuf_.end());
      appendNalu(nalu.data(), nalu.size());
      inFu_ = false;
      fuBuf_.clear();
    }
  } else {
    // 单 NALU 包
    if (inFu_) {
      // 上一个 FU 未结束（丢尾片），丢弃未完成 FU
      inFu_ = false;
      fuBuf_.clear();
    }
    appendNalu(payload, len);
  }

  if (inMarker && !aUnit_.empty()) {
    outAUnit.swap(aUnit_);
    aUnit_.clear();
    return true;
  }
  return false;
}

}  // namespace mh264
