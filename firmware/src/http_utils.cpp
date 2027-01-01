#include "http_utils.h"

#include <string.h>

#include "config.h"

namespace http {
namespace {

char lowerAscii(char c) {
  return (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c;
}

bool equalsIgnoreCase(const char* a, size_t aLen, const char* b) {
  const size_t bLen = strlen(b);
  if (aLen != bLen) {
    return false;
  }
  for (size_t i = 0; i < aLen; ++i) {
    if (lowerAscii(a[i]) != lowerAscii(b[i])) {
      return false;
    }
  }
  return true;
}

bool isTokenChar(char c) {
  if ((c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') ||
      (c >= 'A' && c <= 'Z')) {
    return true;
  }
  switch (c) {
    case '!':
    case '#':
    case '$':
    case '%':
    case '&':
    case '\'':
    case '*':
    case '+':
    case '-':
    case '.':
    case '^':
    case '_':
    case '`':
    case '|':
    case '~':
      return true;
    default:
      return false;
  }
}

bool isOws(char c) { return c == ' ' || c == '\t'; }

bool isValidHeaderValue(const char* v, size_t len) {
  for (size_t i = 0; i < len; ++i) {
    const unsigned char c = static_cast<unsigned char>(v[i]);
    if ((c < 0x20 && c != '\t') || c == 0x7F) {
      return false;
    }
  }
  return true;
}

// Matches a comma-separated token list (e.g. Connection: keep-alive, close).
bool headerListContains(const char* value, size_t len, const char* token) {
  size_t i = 0;
  while (i < len) {
    while (i < len && (isOws(value[i]) || value[i] == ',')) {
      ++i;
    }
    const size_t start = i;
    while (i < len && value[i] != ',') {
      ++i;
    }
    size_t end = i;
    while (end > start && isOws(value[end - 1])) {
      --end;
    }
    if (equalsIgnoreCase(value + start, end - start, token)) {
      return true;
    }
  }
  return false;
}

bool parseContentLength(const char* value, size_t len, uint64_t& out) {
  if (len == 0) {
    return false;
  }
  uint64_t acc = 0;
  for (size_t i = 0; i < len; ++i) {
    const char c = value[i];
    if (c < '0' || c > '9') {
      return false;
    }
    const uint64_t digit = static_cast<uint64_t>(c - '0');
    if (acc > (UINT64_MAX - digit) / 10u) {
      return false;
    }
    acc = acc * 10u + digit;
  }
  out = acc;
  return true;
}

void copyField(char* dst, size_t cap, const char* src, size_t len) {
  if (cap == 0) {
    return;
  }
  if (len >= cap) {
    len = cap - 1;
  }
  memcpy(dst, src, len);
  dst[len] = '\0';
}

}  // namespace

const char* parseErrorString(ParseError err) {
  switch (err) {
    case ParseError::None:
      return "ok";
    case ParseError::Incomplete:
      return "response head is incomplete";
    case ParseError::BadStatusLine:
      return "malformed HTTP status line";
    case ParseError::BadHeader:
      return "malformed HTTP header";
    case ParseError::TooManyHeaders:
      return "too many HTTP headers";
    case ParseError::LineTooLong:
      return "HTTP header line too long";
    case ParseError::UnsupportedTransferEncoding:
      return "unsupported Transfer-Encoding";
    case ParseError::ConflictingContentLength:
      return "conflicting Content-Length headers";
    case ParseError::InvalidContentLength:
      return "invalid Content-Length header";
  }
  return "unknown HTTP parse error";
}

size_t findHeaderEnd(const char* data, size_t len) {
  if (data == nullptr) {
    return 0;
  }
  for (size_t i = 0; i < len; ++i) {
    if (data[i] == '\n') {
      if (i >= 3 && data[i - 1] == '\r' && data[i - 2] == '\n' &&
          data[i - 3] == '\r') {
        return i + 1;
      }
      if (i >= 1 && data[i - 1] == '\n') {
        return i + 1;
      }
    }
  }
  return 0;
}

ParseError parseResponseHead(const char* data, size_t headerLen,
                             ResponseMeta& out) {
  out = ResponseMeta();
  if (data == nullptr || headerLen == 0) {
    return ParseError::Incomplete;
  }

  size_t pos = 0;
  size_t lineIndex = 0;
  size_t headerCount = 0;
  bool sawEnd = false;

  while (pos < headerLen) {
    size_t lineEnd = pos;
    while (lineEnd < headerLen && data[lineEnd] != '\n') {
      ++lineEnd;
    }
    if (lineEnd >= headerLen) {
      return ParseError::Incomplete;
    }
    size_t lineLen = lineEnd - pos;
    if (lineLen > 0 && data[pos + lineLen - 1] == '\r') {
      --lineLen;
    }
    if (lineLen > cfg::kMaxHttpHeaderLineBytes) {
      return ParseError::LineTooLong;
    }
    if (lineLen == 0) {
      sawEnd = true;
      break;
    }
    const char* line = data + pos;
    if (lineIndex == 0) {
      // "HTTP/1.1 200 OK" (reason phrase optional)
      if (lineLen < 12 || memcmp(line, "HTTP/", 5) != 0 ||
          line[5] < '0' || line[5] > '9' || line[6] != '.' ||
          line[7] < '0' || line[7] > '9' || line[8] != ' ') {
        return ParseError::BadStatusLine;
      }
      if (line[9] < '1' || line[9] > '5' || line[10] < '0' || line[10] > '9' ||
          line[11] < '0' || line[11] > '9') {
        return ParseError::BadStatusLine;
      }
      if (lineLen > 12 && line[12] != ' ') {
        return ParseError::BadStatusLine;
      }
      out.statusCode = (line[9] - '0') * 100 + (line[10] - '0') * 10 +
                       (line[11] - '0');
      if (out.statusCode < 100 || out.statusCode > 599) {
        return ParseError::BadStatusLine;
      }
    } else {
      ++headerCount;
      if (headerCount > cfg::kMaxHttpHeaders) {
        return ParseError::TooManyHeaders;
      }
      const char* colon = static_cast<const char*>(memchr(line, ':', lineLen));
      if (colon == nullptr || colon == line) {
        return ParseError::BadHeader;
      }
      const size_t nameLen = static_cast<size_t>(colon - line);
      for (size_t i = 0; i < nameLen; ++i) {
        if (!isTokenChar(line[i])) {
          return ParseError::BadHeader;
        }
      }
      const char* value = colon + 1;
      size_t valueLen = lineLen - nameLen - 1;
      while (valueLen > 0 && isOws(value[0])) {
        ++value;
        --valueLen;
      }
      while (valueLen > 0 && isOws(value[valueLen - 1])) {
        --valueLen;
      }
      if (!isValidHeaderValue(value, valueLen)) {
        return ParseError::BadHeader;
      }

      if (equalsIgnoreCase(line, nameLen, "content-length")) {
        uint64_t parsed = 0;
        if (!parseContentLength(value, valueLen, parsed)) {
          return ParseError::InvalidContentLength;
        }
        if (out.hasContentLength && out.contentLength != parsed) {
          return ParseError::ConflictingContentLength;
        }
        out.hasContentLength = true;
        out.contentLength = parsed;
      } else if (equalsIgnoreCase(line, nameLen, "transfer-encoding")) {
        if (!equalsIgnoreCase(value, valueLen, "chunked")) {
          return ParseError::UnsupportedTransferEncoding;
        }
        out.chunked = true;
      } else if (equalsIgnoreCase(line, nameLen, "content-type")) {
        if (out.contentType[0] == '\0') {
          copyField(out.contentType, sizeof(out.contentType), value, valueLen);
        }
      } else if (equalsIgnoreCase(line, nameLen, "connection")) {
        if (headerListContains(value, valueLen, "close")) {
          out.connectionClose = true;
        }
      } else if (equalsIgnoreCase(line, nameLen, "x-request-id")) {
        if (out.requestId[0] == '\0') {
          copyField(out.requestId, sizeof(out.requestId), value, valueLen);
        }
      } else if (equalsIgnoreCase(line, nameLen, "retry-after")) {
        uint64_t seconds = 0;
        if (out.retryAfterSec == 0 &&
            parseContentLength(value, valueLen, seconds) && seconds <= 86400u) {
          out.retryAfterSec = static_cast<uint32_t>(seconds);
        }
      }
    }
    ++lineIndex;
    pos = lineEnd + 1;
  }

  if (!sawEnd) {
    return ParseError::Incomplete;
  }
  if (out.statusCode == 0) {
    return ParseError::BadStatusLine;
  }
  return ParseError::None;
}

ChunkedDecoder::ChunkedDecoder() { reset(); }

void ChunkedDecoder::reset() {
  state_ = State::Size;
  chunkRemaining_ = 0;
  sizeAccum_ = 0;
  sizeDigits_ = 0;
  lineLen_ = 0;
  error_ = nullptr;
}

ChunkedDecoder::Result ChunkedDecoder::fail(const char* reason) {
  state_ = State::Error;
  error_ = reason;
  return Result::Error;
}

ChunkedDecoder::Result ChunkedDecoder::beginChunk(uint64_t size) {
  sizeAccum_ = 0;
  sizeDigits_ = 0;
  if (size == 0) {
    lineLen_ = 0;
    state_ = State::Trailer;
  } else {
    chunkRemaining_ = size;
    state_ = State::Data;
  }
  return Result::NeedMore;
}

ChunkedDecoder::Result ChunkedDecoder::feed(const uint8_t* in, size_t inLen,
                                            size_t& inConsumed, uint8_t* out,
                                            size_t outCap, size_t& outProduced) {
  inConsumed = 0;
  outProduced = 0;
  if (in == nullptr && inLen > 0) {
    return fail("null input");
  }
  if (out == nullptr && outCap > 0) {
    return fail("null output");
  }

  while (inConsumed < inLen) {
    const uint8_t b = in[inConsumed];
    switch (state_) {
      case State::Size: {
        int hv = -1;
        if (b >= '0' && b <= '9') {
          hv = b - '0';
        } else if (b >= 'a' && b <= 'f') {
          hv = b - 'a' + 10;
        } else if (b >= 'A' && b <= 'F') {
          hv = b - 'A' + 10;
        }
        if (hv >= 0) {
          if (sizeDigits_ >= 8) {
            return fail("chunk size is too large");
          }
          sizeAccum_ = (sizeAccum_ << 4) | static_cast<uint64_t>(hv);
          ++sizeDigits_;
          ++inConsumed;
        } else if (b == ';') {
          if (sizeDigits_ == 0) {
            return fail("missing chunk size");
          }
          ++inConsumed;
          state_ = State::SizeExt;
        } else if (b == '\r') {
          if (sizeDigits_ == 0) {
            return fail("missing chunk size");
          }
          ++inConsumed;
          state_ = State::SizeLf;
        } else if (b == '\n') {
          if (sizeDigits_ == 0) {
            return fail("missing chunk size");
          }
          ++inConsumed;
          const uint64_t size = sizeAccum_;
          Result r = beginChunk(size);
          if (r == Result::Error) {
            return r;
          }
        } else {
          return fail("invalid chunk size character");
        }
        break;
      }
      case State::SizeExt:
        if (b == '\r') {
          ++inConsumed;
          state_ = State::SizeLf;
        } else if (b == '\n') {
          ++inConsumed;
          const uint64_t size = sizeAccum_;
          Result r = beginChunk(size);
          if (r == Result::Error) {
            return r;
          }
        } else if (b < 0x20 || b == 0x7F) {
          return fail("invalid chunk extension");
        } else {
          ++inConsumed;
        }
        break;
      case State::SizeLf:
        if (b != '\n') {
          return fail("missing LF after chunk size");
        }
        ++inConsumed;
        {
          const uint64_t size = sizeAccum_;
          Result r = beginChunk(size);
          if (r == Result::Error) {
            return r;
          }
        }
        break;
      case State::Data: {
        if (chunkRemaining_ == 0) {
          state_ = State::DataCr;
          break;
        }
        if (outProduced >= outCap) {
          return Result::NeedMore;
        }
        uint64_t n = chunkRemaining_;
        const uint64_t outSpace = outCap - outProduced;
        const uint64_t inSpace = inLen - inConsumed;
        if (n > outSpace) {
          n = outSpace;
        }
        if (n > inSpace) {
          n = inSpace;
        }
        memcpy(out + outProduced, in + inConsumed, static_cast<size_t>(n));
        outProduced += static_cast<size_t>(n);
        inConsumed += static_cast<size_t>(n);
        chunkRemaining_ -= n;
        if (chunkRemaining_ == 0) {
          state_ = State::DataCr;
        }
        break;
      }
      case State::DataCr:
        if (b != '\r') {
          return fail("missing CR after chunk data");
        }
        ++inConsumed;
        state_ = State::DataLf;
        break;
      case State::DataLf:
        if (b != '\n') {
          return fail("missing LF after chunk data");
        }
        ++inConsumed;
        sizeAccum_ = 0;
        sizeDigits_ = 0;
        state_ = State::Size;
        break;
      case State::Trailer:
        if (b == '\r') {
          ++inConsumed;
          state_ = State::TrailerLf;
        } else if (b == '\n') {
          ++inConsumed;
          if (lineLen_ == 0) {
            state_ = State::Done;
          } else {
            lineLen_ = 0;
          }
        } else if (b < 0x20 || b == 0x7F) {
          return fail("invalid trailer character");
        } else {
          ++inConsumed;
          ++lineLen_;
          if (lineLen_ > cfg::kMaxHttpHeaderLineBytes) {
            return fail("trailer line too long");
          }
        }
        break;
      case State::TrailerLf:
        if (b != '\n') {
          return fail("missing LF after trailer");
        }
        ++inConsumed;
        if (lineLen_ == 0) {
          state_ = State::Done;
        } else {
          lineLen_ = 0;
          state_ = State::Trailer;
        }
        break;
      case State::Done:
        return Result::Done;
      case State::Error:
        return Result::Error;
    }
    if (state_ == State::Done) {
      return Result::Done;
    }
  }
  return state_ == State::Done ? Result::Done : Result::NeedMore;
}

}  // namespace http
