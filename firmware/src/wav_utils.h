// Pure WAV header writer + chunk-aware parser (host-testable).
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace wav {

constexpr uint32_t kHeaderBytes = 44;

struct WavInfo {
  uint16_t formatTag;      // effective format, always 1 (PCM) on success
  uint16_t channels;       // 1 or 2
  uint32_t sampleRate;     // 8000..48000
  uint16_t bitsPerSample;  // always 16 on success
  uint16_t blockAlign;
  uint32_t byteRate;
  uint32_t dataOffset;     // byte offset of PCM data inside the buffer
  uint32_t dataBytes;      // byte length of PCM data
  uint32_t frames;         // dataBytes / blockAlign
};

enum class ParseError : uint8_t {
  None = 0,
  TooShort,
  NotRiff,
  NotWave,
  Truncated,
  TooManyChunks,
  MissingFmt,
  MissingData,
  InvalidFmt,
  UnsupportedFormat,
  InvalidFormatTag,
  InvalidChannels,
  InvalidSampleRate,
  InvalidBits,
  InvalidBlockAlign,
  InvalidByteRate,
  InvalidData,
};

const char* errorString(ParseError err);

// Parses a complete in-memory WAV file.  Supports PCM (format tag 1) and
// WAVE_FORMAT_EXTENSIBLE with a PCM sub-format, 16-bit samples, mono or
// stereo, 8-48 kHz.  Extra chunks (LIST, JUNK, fact, ...) before `data` are
// skipped with word-alignment.  The declared data chunk must be fully present
// in `len` bytes.
ParseError parseHeader(const uint8_t* data, size_t len, WavInfo& out);

// Writes the canonical 44-byte RIFF/WAVE PCM header.
void writeHeader(uint8_t* dst, uint32_t dataBytes, uint32_t sampleRate,
                 uint16_t channels, uint16_t bitsPerSample);

}  // namespace wav
