// client/media/opus_stream.cpp
#include "client/media/opus_stream.h"

extern "C" {
#include <opus.h>
}

namespace mmedia {

OpusStream::~OpusStream() {
  if (enc_) opus_encoder_destroy(enc_);
  if (dec_) opus_decoder_destroy(dec_);
}

bool OpusStream::initEncoder(int bitrate) {
  int err = 0;
  enc_ = opus_encoder_create(kRate, 1, OPUS_APPLICATION_VOIP, &err);
  if (err != OPUS_OK || !enc_) return false;
  opus_encoder_ctl(enc_, OPUS_SET_BITRATE(bitrate));
  opus_encoder_ctl(enc_, OPUS_SET_DTX(0));
  return true;
}

bool OpusStream::initDecoder() {
  int err = 0;
  dec_ = opus_decoder_create(kRate, 1, &err);
  return err == OPUS_OK && dec_ != nullptr;
}

int OpusStream::encode(const int16_t* pcm, int frames, uint8_t* out, int maxBytes) {
  if (!enc_ || frames <= 0) return 0;
  if (frames > kFrame) frames = kFrame;
  return opus_encode(enc_, pcm, frames, out, maxBytes);
}

int OpusStream::decode(const uint8_t* data, int len, int16_t* out, int maxFrames) {
  if (!dec_) return -1;
  if (maxFrames > kFrame) maxFrames = kFrame;
  return opus_decode(dec_, data, len, out, maxFrames, 0);
}

}  // namespace mmedia
