// tools/rtp_test.cpp
// 单元测试：
//  1) RTP 头（RFC 3550）pack/unpack 往返一致；
//  2) H.264 FU-A 分片（RFC 6184）↔ 重组 字节级一致（含单 NALU 与 FU-A 分片混合，
//     含 SPS/PPS/IDR，IDR 足够大以触发 FU-A 分片）。
// 用法: rtp_test
#include <cstdio>
#include <vector>

#include "common/h264_rtp.h"
#include "common/rtp.h"

namespace {
int g_fail = 0;
#define CHECK(cond)                                            \
  do {                                                         \
    if (!(cond)) {                                             \
      std::printf("  FAIL: %s (line %d)\n", #cond, __LINE__); \
      ++g_fail;                                                \
    }                                                          \
  } while (0)

std::vector<uint8_t> makeNalu(uint8_t type, size_t len) {
  std::vector<uint8_t> v;
  v.push_back(type);  // NAL 头（含 5 位类型）
  for (size_t i = 0; i < len; ++i) v.push_back(static_cast<uint8_t>((i * 7 + 3) & 0xff));
  return v;
}
// 用 3 字节起始码拼接 annex-b 访问单元
std::vector<uint8_t> makeAUnit(const std::vector<std::vector<uint8_t>>& nalus) {
  std::vector<uint8_t> out;
  for (auto& n : nalus) {
    out.push_back(0);
    out.push_back(0);
    out.push_back(1);
    out.insert(out.end(), n.begin(), n.end());
  }
  return out;
}
}  // namespace

int main() {
  // ---- 1) RTP 头往返 ----
  {
    mrtp::Header h;
    h.payloadType = mrtp::kPtH264;
    h.marker = true;
    h.seq = 0xABCD;
    h.timestamp = 0x01020304;
    h.ssrc = 0xDEADBEEF;
    uint8_t buf[16] = {0};
    const size_t n = h.pack(buf);
    CHECK(n == 12);
    mrtp::Header h2;
    CHECK(mrtp::Header::unpack(buf, n, h2));
    CHECK(h2.payloadType == h.payloadType);
    CHECK(h2.marker == h.marker);
    CHECK(h2.seq == h.seq);
    CHECK(h2.timestamp == h.timestamp);
    CHECK(h2.ssrc == h.ssrc);
  }
  // ---- 边界：Opus PT / seq 回绕 ----
  {
    mrtp::Header h;
    h.payloadType = mrtp::kPtOpus;
    h.marker = false;
    h.seq = 0xFFFF;
    h.timestamp = 0;
    h.ssrc = 1;
    uint8_t buf[16] = {0};
    h.pack(buf);
    mrtp::Header h2;
    CHECK(mrtp::Header::unpack(buf, 12, h2));
    CHECK(h2.payloadType == mrtp::kPtOpus);
    CHECK(h2.seq == 0xFFFF);
    CHECK(h2.ssrc == 1);
  }
  // ---- 2) H.264 分片↔重组 ----
  {
    // SPS(短, 单 NALU 包) + PPS(短) + IDR(大, 触发 FU-A 分片)
    std::vector<std::vector<uint8_t>> nalus = {
        makeNalu(0x67, 40),   // SPS
        makeNalu(0x68, 20),   // PPS
        makeNalu(0x65, 5000), // IDR（>MTU，必然 FU-A 分片）
    };
    const std::vector<uint8_t> aunit = makeAUnit(nalus);
    auto frags = mh264::fragment(aunit.data(), aunit.size(), mh264::kDefaultMtu);
    CHECK(frags.size() > 3);  // 至少 SPS/PPS 单包 + IDR 多个 FU-A 分片
    bool haveFuA = false;
    for (auto& f : frags)
      if (!f.empty() && (f[0] & 0x1F) == mh264::kFuAType) haveFuA = true;
    CHECK(haveFuA);  // 确认确实产生了 FU-A 分片

    // 逐负载喂重组器，最后一个带 marker；仅最后一个应输出完整访问单元
    mh264::Reassembler reasm;
    std::vector<uint8_t> out;
    for (size_t i = 0; i < frags.size(); ++i) {
      const bool last = (i + 1 == frags.size());
      const bool produced = reasm.feed(frags[i].data(), frags[i].size(), last, out);
      CHECK(produced == last);  // 只有最后（marker）输出
    }
    CHECK(out.size() == aunit.size());
    bool byteEq = out.size() == aunit.size() &&
                  std::equal(out.begin(), out.end(), aunit.begin());
    if (!byteEq) {
      std::printf("  reasm len=%zu vs orig len=%zu\n", out.size(), aunit.size());
    }
    CHECK(byteEq);  // 字节级一致（3 字节起始码，NALU 内容保留）
  }
  // ---- 3) 乱序/丢首片鲁棒性：中断 FU-A 后应丢弃未完成状态 ----
  {
    std::vector<std::vector<uint8_t>> nalus = {makeNalu(0x65, 3000)};
    const std::vector<uint8_t> aunit = makeAUnit(nalus);
    auto frags = mh264::fragment(aunit.data(), aunit.size(), mh264::kDefaultMtu);
    mh264::Reassembler r;
    std::vector<uint8_t> out;
    // 只喂前 2 个 FU-A 分片（丢尾部，marker 不出现）→ 不应输出完整 aunit
    for (size_t i = 0; i + 1 < frags.size() && i < 2; ++i)
      r.feed(frags[i].data(), frags[i].size(), false, out);
    CHECK(out.empty());  // 未完成不输出
  }

  if (g_fail == 0) {
    std::printf("RESULT: OK (RTP header + H.264 FU-A fragment/reassemble)\n");
    return 0;
  }
  std::printf("RESULT: FAIL (%d checks failed)\n", g_fail);
  return 1;
}
