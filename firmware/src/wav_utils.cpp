#include "wav_utils.h"

#include <string.h>

#include "config.h"

namespace wav {
namespace {

uint16_t readU16(const uint8_t* p) {
  return static_cast<uint16_t>(p[0]) |
         static_cast<uint16_t>(static_cast<uint16_t>(p[1]) << 8);
}

uint32_t readU32(const uint8_t* p) {
  return static_cast<uint32_t>(p[0]) |
         (static_cast<uint32_t>(p[1]) << 8) |
         (static_cast<uint32_t>(p[2]) << 16) |
         (static_cast<uint32_t>(p[3]) << 24);
}

void writeU16(uint8_t* p, uint16_t v) {
  p[0] = static_cast<uint8_t>(v & 0xFF);
  p[1] = static_cast<uint8_t>((v >> 8) & 0xFF);
}

void writeU32(uint8_t* p, uint32_t v) {
  p[0] = static_cast<uint8_t>(v & 0xFF);
  p[1] = static_cast<uint8_t>((v >> 8) & 0xFF);
  p[2] = static_cast<uint8_t>((v >> 16) & 0xFF);
  p[3] = static_cast<uint8_t>((v >> 24) & 0xFF);
}

bool tagEquals(const uint8_t* p, const char* tag) {
  return memcmp(p, tag, 4) == 0;
}

bool isPcmSubFormat(const uint8_t* guid) {
  // KSDATAFORMAT_SUBTYPE_PCM:
  // 00000001-0000-0010-8000-00aa00389b71
  static const uint8_t kPcmGuid[16] = {
      0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x10, 0x00,
      0x80, 0x00, 0x00, 0xAA, 0x00, 0x38, 0x9B, 0x71};
  return memcmp(guid, kPcmGuid, sizeof(kPcmGuid)) == 0;
}

}  // namespace

const char* errorString(ParseError err) {
  switch (err) {
    case ParseError::None:
      return "ok";
    case ParseError::TooShort:
      return "WAV is too short";
    case ParseError::NotRiff:
      return "missing RIFF header";
    case ParseError::NotWave:
      return "not a WAVE file";
    case ParseError::Truncated:
      return "truncated chunk";
    case ParseError::TooManyChunks:
      return "too many chunks";
    case ParseError::MissingFmt:
      return "missing fmt chunk";
    case ParseError::MissingData:
      return "missing data chunk";
    case ParseError::InvalidFmt:
      return "invalid fmt chunk";
    case ParseError::UnsupportedFormat:
      return "unsupported WAV parameters";
    case ParseError::InvalidFormatTag:
      return "audio format is not PCM";
    case ParseError::InvalidChannels:
      return "unsupported channel count";
    case ParseError::InvalidSampleRate:
      return "unsupported sample rate";
    case ParseError::InvalidBits:
      return "unsupported bit depth";
    case ParseError::InvalidBlockAlign:
      return "invalid block alignment";
    case ParseError::InvalidByteRate:
      return "invalid byte rate";
    case ParseError::InvalidData:
      return "invalid data chunk";
  }
  return "unknown WAV error";
}

ParseError parseHeader(const uint8_t* data, size_t len, WavInfo& out) {
  memset(&out, 0, sizeof(out));
  if (data == nullptr || len < 12) {
    return ParseError::TooShort;
  }
  if (!tagEquals(data, "RIFF")) {
    return ParseError::NotRiff;
  }
  if (!tagEquals(data + 8, "WAVE")) {
    return ParseError::NotWave;
  }

  bool haveFmt = false;
  WavInfo info;
  memset(&info, 0, sizeof(info));
  size_t offset = 12;
  for (uint32_t chunkIndex = 0; chunkIndex < 32; ++chunkIndex) {
    if (offset + 8 > len) {
      return haveFmt ? ParseError::MissingData : ParseError::Truncated;
    }
    const uint8_t* id = data + offset;
    const uint32_t chunkSize = readU32(data + offset + 4);
    const size_t payload = offset + 8;
    const size_t avail = len - payload;
    if (static_cast<size_t>(chunkSize) > avail) {
      return ParseError::Truncated;
    }

    if (tagEquals(id, "fmt ")) {
      if (chunkSize < 16) {
        return ParseError::InvalidFmt;
      }
      const uint8_t* f = data + payload;
      uint16_t tag = readU16(f + 0);
      const uint16_t channels = readU16(f + 2);
      const uint32_t sampleRate = readU32(f + 4);
      const uint32_t byteRate = readU32(f + 8);
      const uint16_t blockAlign = readU16(f + 12);
      const uint16_t bits = readU16(f + 14);
      if (tag == 0xFFFE) {
        if (chunkSize < 40) {
          return ParseError::InvalidFmt;
        }
        if (!isPcmSubFormat(f + 24)) {
          return ParseError::InvalidFormatTag;
        }
        tag = 1;
      }
      if (tag != 1) {
        return ParseError::InvalidFormatTag;
      }
      if (channels != 1 && channels != 2) {
        return ParseError::InvalidChannels;
      }
      if (sampleRate < cfg::kMinPlaybackSampleRate ||
          sampleRate > cfg::kMaxPlaybackSampleRate) {
        return ParseError::InvalidSampleRate;
      }
      if (bits != 16) {
        return ParseError::InvalidBits;
      }
      if (blockAlign != channels * 2) {
        return ParseError::InvalidBlockAlign;
      }
      if (byteRate != sampleRate * blockAlign) {
        return ParseError::InvalidByteRate;
      }
      info.formatTag = tag;
      info.channels = channels;
      info.sampleRate = sampleRate;
      info.byteRate = byteRate;
      info.blockAlign = blockAlign;
      info.bitsPerSample = bits;
      haveFmt = true;
    } else if (tagEquals(id, "data")) {
      if (!haveFmt) {
        return ParseError::MissingFmt;
      }
      if (chunkSize < 2 || (chunkSize % info.blockAlign) != 0) {
        return ParseError::InvalidData;
      }
      info.dataOffset = static_cast<uint32_t>(payload);
      info.dataBytes = chunkSize;
      info.frames = chunkSize / info.blockAlign;
      out = info;
      return ParseError::None;
    }

    size_t next = payload + static_cast<size_t>(chunkSize);
    if ((chunkSize & 1u) != 0) {
      next += 1;  // RIFF chunks are word-aligned; the pad byte may be absent at EOF.
    }
    if (next > len) {
      // Allow a missing final pad byte after a non-data chunk.
      if ((chunkSize & 1u) != 0 && next == len + 1) {
        offset = len;
        continue;
      }
      return ParseError::Truncated;
    }
    offset = next;
  }
  return ParseError::TooManyChunks;
}

void writeHeader(uint8_t* dst, uint32_t dataBytes, uint32_t sampleRate,
                 uint16_t channels, uint16_t bitsPerSample) {
  if (dst == nullptr) {
    return;
  }
  const uint16_t blockAlign = static_cast<uint16_t>(channels * (bitsPerSample / 8));
  const uint32_t byteRate = sampleRate * blockAlign;
  memcpy(dst + 0, "RIFF", 4);
  writeU32(dst + 4, 36u + dataBytes);
  memcpy(dst + 8, "WAVE", 4);
  memcpy(dst + 12, "fmt ", 4);
  writeU32(dst + 16, 16u);
  writeU16(dst + 20, 1u);  // PCM
  writeU16(dst + 22, channels);
  writeU32(dst + 24, sampleRate);
  writeU32(dst + 28, byteRate);
  writeU16(dst + 32, blockAlign);
  writeU16(dst + 34, bitsPerSample);
  memcpy(dst + 36, "data", 4);
  writeU32(dst + 40, dataBytes);
}

}  // namespace wav
