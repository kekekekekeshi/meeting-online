// common/rtp.cpp
#include "common/rtp.h"

namespace mrtp {

size_t Header::pack(uint8_t* out) const {
  out[0] = 0x80;  // V=2, P=0, X=0, CC=0
  out[1] = static_cast<uint8_t>((marker ? 0x80 : 0x00) | (payloadType & 0x7f));
  out[2] = static_cast<uint8_t>((seq >> 8) & 0xff);
  out[3] = static_cast<uint8_t>(seq & 0xff);
  out[4] = static_cast<uint8_t>((timestamp >> 24) & 0xff);
  out[5] = static_cast<uint8_t>((timestamp >> 16) & 0xff);
  out[6] = static_cast<uint8_t>((timestamp >> 8) & 0xff);
  out[7] = static_cast<uint8_t>(timestamp & 0xff);
  out[8] = static_cast<uint8_t>((ssrc >> 24) & 0xff);
  out[9] = static_cast<uint8_t>((ssrc >> 16) & 0xff);
  out[10] = static_cast<uint8_t>((ssrc >> 8) & 0xff);
  out[11] = static_cast<uint8_t>(ssrc & 0xff);
  return 12;
}

bool Header::unpack(const uint8_t* in, size_t len, Header& out) {
  if (len < 12) return false;
  out.payloadType = in[1] & 0x7f;
  out.marker = (in[1] & 0x80) != 0;
  out.seq = static_cast<uint16_t>((in[2] << 8) | in[3]);
  out.timestamp = (static_cast<uint32_t>(in[4]) << 24) |
                  (static_cast<uint32_t>(in[5]) << 16) |
                  (static_cast<uint32_t>(in[6]) << 8) | static_cast<uint32_t>(in[7]);
  out.ssrc = (static_cast<uint32_t>(in[8]) << 24) | (static_cast<uint32_t>(in[9]) << 16) |
             (static_cast<uint32_t>(in[10]) << 8) | static_cast<uint32_t>(in[11]);
  return true;
}

}  // namespace mrtp
