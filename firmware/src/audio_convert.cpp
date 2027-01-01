#include "audio_convert.h"

namespace audio {

int16_t micSampleToInt16(int32_t raw, uint8_t shift) {
  const int32_t shifted = static_cast<int32_t>(raw) >> static_cast<int>(shift);
  if (shifted > 32767) return 32767;
  if (shifted < -32768) return -32768;
  return static_cast<int16_t>(shifted);
}

size_t convertMicBlock(const int32_t* in, int16_t* out, size_t count,
                       uint8_t shift) {
  for (size_t i = 0; i < count; ++i) {
    out[i] = micSampleToInt16(in[i], shift);
  }
  return count;
}

void duplicateMonoToStereo(const int16_t* src, int16_t* dst, size_t count) {
  for (size_t i = 0; i < count; ++i) {
    dst[i * 2] = src[i];
    dst[i * 2 + 1] = src[i];
  }
}

int16_t applyVolumeQ15(int16_t sample, int32_t volumeQ15) {
  int32_t v = static_cast<int32_t>(sample) * volumeQ15;
  v += 16384;  // rounding to nearest
  v >>= 15;
  if (v > 32767) v = 32767;
  if (v < -32768) v = -32768;
  return static_cast<int16_t>(v);
}

}  // namespace audio
