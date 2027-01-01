// Pure HTTP/1.1 response-head parsing and chunked decoding helpers.
// No Arduino dependencies: compiled by the firmware and host tests.
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace http {

struct ResponseMeta {
  int statusCode = 0;
  bool chunked = false;
  bool hasContentLength = false;
  uint64_t contentLength = 0;
  char contentType[64] = {};
  bool connectionClose = false;
  static constexpr size_t kMaxRequestIdLen = 48;
  char requestId[kMaxRequestIdLen + 1] = {};
  uint32_t retryAfterSec = 0;  // parsed delta-seconds, 0 when absent/invalid
};

enum class ParseError : uint8_t {
  None = 0,
  Incomplete,
  BadStatusLine,
  BadHeader,
  TooManyHeaders,
  LineTooLong,
  UnsupportedTransferEncoding,
  ConflictingContentLength,
  InvalidContentLength,
};

const char* parseErrorString(ParseError err);

// Returns the offset just past the blank line terminating the response head
// ("\r\n\r\n", or "\n\n" for tolerant parsing), or 0 when not yet complete.
size_t findHeaderEnd(const char* data, size_t len);

// Parses a complete response head (headerLen bytes including the blank line).
ParseError parseResponseHead(const char* data, size_t headerLen,
                             ResponseMeta& out);

// Incremental decoder for Transfer-Encoding: chunked bodies.
//
// Usage: feed raw bytes; decoded bytes are written to `out`.  Caller must
// drain `out` between feeds when outProduced > 0.  `outCap` may be zero to
// advance control state (trailer, CRLF) after the output buffer is full;
// if state is Data with pending payload bytes the decoder consumes nothing and
// returns NeedMore (hasPendingData() is then true).
class ChunkedDecoder {
 public:
  enum class Result : uint8_t { NeedMore, Done, Error };

  ChunkedDecoder();
  void reset();

  Result feed(const uint8_t* in, size_t inLen, size_t& inConsumed, uint8_t* out,
              size_t outCap, size_t& outProduced);

  bool done() const { return state_ == State::Done; }
  bool error() const { return state_ == State::Error; }
  bool hasPendingData() const {
    return state_ == State::Data && chunkRemaining_ > 0;
  }
  const char* errorString() const { return error_; }

 private:
  enum class State : uint8_t {
    Size,
    SizeExt,
    SizeLf,
    Data,
    DataCr,
    DataLf,
    Trailer,
    TrailerLf,
    Done,
    Error,
  };

  Result fail(const char* reason);
  Result beginChunk(uint64_t size);

  State state_;
  uint64_t chunkRemaining_;
  uint64_t sizeAccum_;
  uint8_t sizeDigits_;
  uint32_t lineLen_;
  const char* error_;
};

}  // namespace http
