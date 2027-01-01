// Pure audio conversion helpers (no IDF/Arduino dependencies; host-testable).
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace audio {

// Saturating arithmetic shift right: raw 32-bit sample -> int16.
int16_t micSampleToInt16(int32_t raw, uint8_t shift);

// Convert a block of raw 32-bit samples to int16.  `out` may alias `in`.
size_t convertMicBlock(const int32_t* in, int16_t* out, size_t count,
                       uint8_t shift);

// Duplicate a mono int16 frame into stereo L+R.
void duplicateMonoToStereo(const int16_t* src, int16_t* dst, size_t count);

// Apply Q15 volume (0..32767) to an int16 sample with saturation.
int16_t applyVolumeQ15(int16_t sample, int32_t volumeQ15);

}  // namespace audio
