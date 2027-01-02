#include "net_client.h"

#include <Arduino.h>
#include <esp_heap_caps.h>
#include <time.h>

#include <NetworkClientSecure.h>
#include <ssl_client.h>

#include "config.h"
#include "log.h"
#include "root_ca.h"

namespace {

// Multipart boundary for voice-turn uploads.
constexpr char kMultipartBoundary[] = "----BuddyFormBoundary9876";

}  // namespace

// ---------------------------------------------------------------------------
// SecureConnection: NetworkClientSecure with tuned TLS timeouts.
//
// After a successful TLS connect, sets sslclient->socket_timeout to the IO
// timeout and resets _lastReadTimeout/_lastWriteTimeout so subsequent
// read/write operations use the shorter IO timeout instead of the connect
// timeout.  Overall deadlines are enforced by the caller.
// ---------------------------------------------------------------------------

class SecureConnection : public NetworkClientSecure {
 public:
  using NetworkClientSecure::NetworkClientSecure;

  // Connect to host:port with a bounded handshake.  On success, configures
  // post-connect IO timeouts.  Returns 1 on success, 0 on failure.
  int connectWithTimeout(const char* host, uint16_t port, uint32_t timeoutMs) {
    stop();  // clean any previous connection
    _timeout = static_cast<int>(timeoutMs);
    setHandshakeTimeout(20);  // 20 s TLS handshake budget

    int ret = NetworkClientSecure::connect(host, port, timeoutMs);
    if (ret == 1 && sslclient != nullptr) {
      // Post-connect: use the shorter IO timeout for stalled reads/writes.
      sslclient->socket_timeout = static_cast<unsigned long>(
          cfg::kHttpIoTimeoutMs);
      _timeout = static_cast<int>(cfg::kHttpIoTimeoutMs);
      _lastReadTimeout = 0;
      _lastWriteTimeout = 0;
    }
    return ret;
  }
};

// ---------------------------------------------------------------------------
// Low-level HTTP helpers.
// ---------------------------------------------------------------------------

namespace {

// Reads bytes from `conn` into `buf` until `count` bytes are read, the
// deadline passes, or the connection closes.  Returns true on success.
bool readExact(SecureConnection& conn, uint8_t* buf, size_t count,
               uint32_t deadlineMs) {
  size_t total = 0;
  while (total < count) {
    if (millis() > deadlineMs) {
      return false;
    }
    int avail = conn.available();
    if (avail <= 0) {
      delay(1);
      continue;
    }
    size_t toRead = static_cast<size_t>(avail);
    if (toRead > count - total) {
      toRead = count - total;
    }
    int n = conn.read(buf + total, toRead);
    if (n < 0) {
      return false;
    }
    if (n == 0) {
      delay(1);
      continue;
    }
    total += static_cast<size_t>(n);
  }
  return true;
}

// Reads the response head (until \r\n\r\n) into `headBuf`.  Returns the
// head length or 0 on failure/deadline.
size_t readResponseHead(SecureConnection& conn, char* headBuf,
                        size_t headCap, uint32_t deadlineMs) {
  size_t pos = 0;
  while (pos < headCap - 1) {
    if (millis() > deadlineMs) {
      return 0;
    }
    int avail = conn.available();
    if (avail <= 0) {
      delay(1);
      continue;
    }
    int n = conn.read(reinterpret_cast<uint8_t*>(headBuf + pos), 1);
    if (n < 0) {
      return 0;
    }
    if (n == 0) {
      delay(1);
      continue;
    }
    ++pos;
    headBuf[pos] = '\0';
    if (pos >= 4) {
      if (headBuf[pos - 4] == '\r' && headBuf[pos - 3] == '\n' &&
          headBuf[pos - 2] == '\r' && headBuf[pos - 1] == '\n') {
        return pos;
      }
      if (pos >= 2 && headBuf[pos - 2] == '\n' && headBuf[pos - 1] == '\n') {
        return pos;
      }
    }
  }
  return 0;
}

// Reads the body into `out` based on `meta`.  Handles Content-Length and
// chunked Transfer-Encoding.  Returns true on success.
bool readBody(SecureConnection& conn, const http::ResponseMeta& meta,
              uint8_t* out, size_t outCap, size_t& outLen,
              uint32_t deadlineMs) {
  outLen = 0;
  if (meta.chunked) {
    http::ChunkedDecoder decoder;
    uint8_t chunkBuf[1024];
    while (!decoder.done()) {
      if (millis() > deadlineMs) {
        return false;
      }
      int avail = conn.available();
      if (avail <= 0) {
        delay(1);
        continue;
      }
      size_t toRead = static_cast<size_t>(avail);
      if (toRead > sizeof(chunkBuf)) {
        toRead = sizeof(chunkBuf);
      }
      int n = conn.read(chunkBuf, toRead);
      if (n < 0) {
        return false;
      }
      if (n == 0) {
        delay(1);
        continue;
      }
      size_t inConsumed = 0;
      size_t outProduced = 0;
      http::ChunkedDecoder::Result r = decoder.feed(
          chunkBuf, static_cast<size_t>(n), inConsumed, out + outLen,
          outCap - outLen, outProduced);
      outLen += outProduced;
      if (r == http::ChunkedDecoder::Result::Error) {
        return false;
      }
      if (r == http::ChunkedDecoder::Result::Done) {
        return true;
      }
    }
    return decoder.done();
  }

  if (meta.hasContentLength) {
    return readExact(conn, out, static_cast<size_t>(meta.contentLength),
                     deadlineMs);
  }

  // No Content-Length and not chunked: read until connection closes.
  while (millis() <= deadlineMs) {
    int avail = conn.available();
    if (avail <= 0) {
      delay(1);
      continue;
    }
    size_t toRead = static_cast<size_t>(avail);
    if (outLen + toRead > outCap) {
      toRead = outCap - outLen;
    }
    if (toRead == 0) {
      return false;  // buffer full
    }
    int n = conn.read(out + outLen, toRead);
    if (n < 0) {
      return false;
    }
    if (n == 0) {
      delay(1);
      continue;
    }
    outLen += static_cast<size_t>(n);
  }
  return false;
}

// Builds the Content-Type header value for multipart upload.
void buildContentType(char* buf, size_t bufSize) {
  snprintf(buf, bufSize, "multipart/form-data; boundary=%s",
           kMultipartBoundary);
}

// Sends an HTTP request with optional body.  Returns false on send failure.
bool sendRequest(SecureConnection& conn, const char* method,
                 const char* host, uint16_t port, const char* path,
                 const char* apiKey, const char* contentType,
                 const uint8_t* body, size_t bodyLen) {
  // Build the request head.
  char head[512];
  int len = snprintf(head, sizeof(head),
                     "%s %s %s\r\n"
                     "Host: %s\r\n"
                     "X-API-Key: %s\r\n"
                     "Accept: application/json\r\n"
                     "Connection: close\r\n",
                     method, path, "HTTP/1.1", host, apiKey);
  if (len < 0 || static_cast<size_t>(len) >= sizeof(head)) {
    return false;
  }

  if (contentType != nullptr && body != nullptr) {
    int clLen = snprintf(head + len, sizeof(head) - len,
                         "Content-Type: %s\r\n"
                         "Content-Length: %zu\r\n"
                         "\r\n",
                         contentType, bodyLen);
    if (clLen < 0 || static_cast<size_t>(len + clLen) >= sizeof(head)) {
      return false;
    }
    len += clLen;
  } else {
    head[len++] = '\r';
    head[len++] = '\n';
    head[len] = '\0';
  }

  // Send the head.
  size_t sent = 0;
  while (sent < static_cast<size_t>(len)) {
    int n = conn.write(reinterpret_cast<const uint8_t*>(head + sent),
                       static_cast<size_t>(len) - sent);
    if (n < 0) {
      return false;
    }
    sent += static_cast<size_t>(n);
  }

  // Send the body in slices.
  if (body != nullptr && bodyLen > 0) {
    size_t off = 0;
    while (off < bodyLen) {
      size_t slice = bodyLen - off;
      if (slice > cfg::kHttpWriteSliceBytes) {
        slice = cfg::kHttpWriteSliceBytes;
      }
      int n = conn.write(body + off, slice);
      if (n < 0) {
        return false;
      }
      off += static_cast<size_t>(n);
    }
  }

  return true;
}

}  // namespace

// ===========================================================================
// NetClient
// ===========================================================================

NetClient::NetClient() = default;

NetClient::~NetClient() {
  delete conn_;
  conn_ = nullptr;
}

bool NetClient::begin() {
  if (conn_ == nullptr) {
    conn_ = new SecureConnection();
    if (conn_ == nullptr) {
      return false;
    }
  }

  // Set the pinned CA cert.
  conn_->setCACert(certs::kIsrgRootX1Pem);

  // Initialise SNTP so TLS certificate validity can be checked.
  configTime(0, 0, "pool.ntp.org", "time.google.com", "time.windows.com");

  if (!waitForSntp(cfg::kSntpWaitMs)) {
    logLine("net: SNTP sync failed; TLS may fail");
    return false;
  }

  tlsReady_ = true;
  logLine("net: TLS ready (time synced)");
  return true;
}

bool NetClient::waitForSntp(uint32_t timeoutMs) {
  uint32_t start = millis();
  while (millis() - start < timeoutMs) {
    time_t now = time(nullptr);
    if (now >= static_cast<time_t>(cfg::kMinValidEpoch)) {
      char timeBuf[32];
      strftime(timeBuf, sizeof(timeBuf), "%Y-%m-%d %H:%M:%S", gmtime(&now));
      logLine("net: SNTP synced: %s", timeBuf);
      return true;
    }
    delay(500);
  }
  logLine("net: SNTP sync timeout");
  return false;
}

bool NetClient::sntpSynced() const {
  return time(nullptr) >= static_cast<time_t>(cfg::kMinValidEpoch);
}

protocol::TurnResult NetClient::voiceTurn(const uint8_t* wavData,
                                          size_t wavBytes,
                                          const char* apiKey,
                                          const validation::ParsedUrl& base) {
  protocol::TurnResult result;
  result.outcome = protocol::TurnOutcome::Error;
  result.httpStatus = 0;

  if (!tlsReady_ || conn_ == nullptr) {
    snprintf(result.code, sizeof(result.code), "net_not_ready");
    snprintf(result.message, sizeof(result.message), "network not initialised");
    return result;
  }

  // Build multipart body in a PSRAM buffer.
  uint8_t* uploadBuf = static_cast<uint8_t*>(heap_caps_malloc(
      cfg::kUploadBufferBytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
  if (uploadBuf == nullptr) {
    snprintf(result.code, sizeof(result.code), "no_memory");
    snprintf(result.message, sizeof(result.message),
             "upload buffer allocation failed");
    return result;
  }

  size_t bodyLen = 0;

  // Opening boundary + headers.
  int headLen = snprintf(reinterpret_cast<char*>(uploadBuf),
                         cfg::kUploadBufferBytes,
                         "--%s\r\n"
                         "Content-Disposition: form-data; name=\"file\"; "
                         "filename=\"utterance.wav\"\r\n"
                         "Content-Type: audio/wav\r\n"
                         "\r\n",
                         kMultipartBoundary);
  if (headLen < 0 ||
      static_cast<size_t>(headLen) >= cfg::kUploadBufferBytes) {
    heap_caps_free(uploadBuf);
    snprintf(result.code, sizeof(result.code), "body_error");
    snprintf(result.message, sizeof(result.message), "multipart head too long");
    return result;
  }
  bodyLen += static_cast<size_t>(headLen);

  // WAV data.
  if (bodyLen + wavBytes > cfg::kUploadBufferBytes - 128) {
    heap_caps_free(uploadBuf);
    snprintf(result.code, sizeof(result.code), "audio_too_large");
    snprintf(result.message, sizeof(result.message),
             "WAV exceeds upload buffer");
    return result;
  }
  memcpy(uploadBuf + bodyLen, wavData, wavBytes);
  bodyLen += wavBytes;

  // Closing boundary.
  const char* tail = "\r\n----BuddyFormBoundary9876--\r\n";
  size_t tailLen = strlen(tail);
  if (bodyLen + tailLen > cfg::kUploadBufferBytes) {
    heap_caps_free(uploadBuf);
    snprintf(result.code, sizeof(result.code), "body_error");
    snprintf(result.message, sizeof(result.message), "multipart tail too long");
    return result;
  }
  memcpy(uploadBuf + bodyLen, tail, tailLen);
  bodyLen += tailLen;

  // Connect.
  uint32_t startMs = millis();
  uint32_t deadlineMs = startMs + cfg::kHttpVoiceTotalTimeoutMs;

  if (conn_->connectWithTimeout(base.host, base.port,
                                cfg::kHttpConnectTimeoutMs) != 1) {
    heap_caps_free(uploadBuf);
    result.outcome = protocol::TurnOutcome::Unavailable;
    snprintf(result.code, sizeof(result.code), "connect_failed");
    snprintf(result.message, sizeof(result.message), "TLS connect failed");
    return result;
  }

  // Send request.
  const char* path = "/v1/ai-voice-turn";
  char contentType[128];
  buildContentType(contentType, sizeof(contentType));
  if (!sendRequest(*conn_, "POST", base.host, base.port, path, apiKey,
                   contentType, uploadBuf, bodyLen)) {
    conn_->stop();
    heap_caps_free(uploadBuf);
    result.outcome = protocol::TurnOutcome::Error;
    snprintf(result.code, sizeof(result.code), "send_failed");
    snprintf(result.message, sizeof(result.message),
             "HTTP request send failed");
    return result;
  }

  heap_caps_free(uploadBuf);
  uploadBuf = nullptr;

  // Read response head.
  char headBuf[cfg::kHttpHeaderBufferBytes];
  size_t headLen2 =
      readResponseHead(*conn_, headBuf, sizeof(headBuf), deadlineMs);
  if (headLen2 == 0) {
    conn_->stop();
    result.outcome = protocol::TurnOutcome::Error;
    snprintf(result.code, sizeof(result.code), "read_failed");
    snprintf(result.message, sizeof(result.message),
             "response head read failed");
    return result;
  }

  http::ResponseMeta meta;
  http::ParseError perr = http::parseResponseHead(headBuf, headLen2, meta);
  if (perr != http::ParseError::None) {
    conn_->stop();
    result.outcome = protocol::TurnOutcome::Error;
    snprintf(result.code, sizeof(result.code), "head_parse_failed");
    snprintf(result.message, sizeof(result.message), "%s",
             http::parseErrorString(perr));
    return result;
  }

  // Read body.
  uint8_t respBuf[cfg::kMaxJsonResponseBytes];
  size_t respLen = 0;
  if (!readBody(*conn_, meta, respBuf, sizeof(respBuf), respLen, deadlineMs)) {
    conn_->stop();
    result.outcome = protocol::TurnOutcome::Error;
    snprintf(result.code, sizeof(result.code), "body_read_failed");
    snprintf(result.message, sizeof(result.message),
             "response body read failed");
    return result;
  }

  conn_->stop();

  // Evaluate the response.
  result = protocol::evaluateTurnResponse(
      meta.statusCode, reinterpret_cast<const char*>(respBuf), respLen, base,
      meta.requestId[0] != '\0' ? meta.requestId : nullptr);
  return result;
}

protocol::TurnResult NetClient::downloadAudio(const char* audioUrl,
                                              const char* apiKey,
                                              uint8_t* audioBuf,
                                              size_t audioBufSize,
                                              size_t& audioDataLen) {
  audioDataLen = 0;
  protocol::TurnResult result;
  result.outcome = protocol::TurnOutcome::Error;
  result.httpStatus = 0;

  if (!tlsReady_ || conn_ == nullptr) {
    snprintf(result.code, sizeof(result.code), "net_not_ready");
    snprintf(result.message, sizeof(result.message), "network not initialised");
    return result;
  }

  // Parse the audio URL.
  validation::ParsedUrl audioParsed;
  const char* urlErr = validation::parseHttpsUrl(audioUrl, audioParsed, true);
  if (urlErr != nullptr) {
    snprintf(result.code, sizeof(result.code), "invalid_audio_url");
    snprintf(result.message, sizeof(result.message), "%s", urlErr);
    return result;
  }

  uint32_t startMs = millis();
  uint32_t deadlineMs = startMs + cfg::kHttpAudioTotalTimeoutMs;

  if (conn_->connectWithTimeout(audioParsed.host, audioParsed.port,
                                cfg::kHttpConnectTimeoutMs) != 1) {
    result.outcome = protocol::TurnOutcome::Unavailable;
    snprintf(result.code, sizeof(result.code), "connect_failed");
    snprintf(result.message, sizeof(result.message), "audio TLS connect failed");
    return result;
  }

  const char* path = audioParsed.path[0] != '\0' ? audioParsed.path : "/";
  if (!sendRequest(*conn_, "GET", audioParsed.host, audioParsed.port, path,
                   apiKey, nullptr, nullptr, 0)) {
    conn_->stop();
    result.outcome = protocol::TurnOutcome::Error;
    snprintf(result.code, sizeof(result.code), "send_failed");
    snprintf(result.message, sizeof(result.message), "audio GET send failed");
    return result;
  }

  // Read response head.
  char headBuf[cfg::kHttpHeaderBufferBytes];
  size_t headLen =
      readResponseHead(*conn_, headBuf, sizeof(headBuf), deadlineMs);
  if (headLen == 0) {
    conn_->stop();
    result.outcome = protocol::TurnOutcome::Error;
    snprintf(result.code, sizeof(result.code), "read_failed");
    snprintf(result.message, sizeof(result.message),
             "audio response head read failed");
    return result;
  }

  http::ResponseMeta meta;
  http::ParseError perr = http::parseResponseHead(headBuf, headLen, meta);
  if (perr != http::ParseError::None) {
    conn_->stop();
    result.outcome = protocol::TurnOutcome::Error;
    snprintf(result.code, sizeof(result.code), "head_parse_failed");
    snprintf(result.message, sizeof(result.message), "%s",
             http::parseErrorString(perr));
    return result;
  }

  // Check for error status codes before reading body.
  if (meta.statusCode >= 400) {
    // Read error body (small).
    uint8_t errBuf[512];
    size_t errLen = 0;
    readBody(*conn_, meta, errBuf, sizeof(errBuf), errLen, deadlineMs);
    conn_->stop();
    result = protocol::evaluateErrorResponse(
        meta.statusCode,
        reinterpret_cast<const char*>(errBuf), errLen,
        meta.requestId[0] != '\0' ? meta.requestId : nullptr);
    return result;
  }

  // Read audio body.
  if (!readBody(*conn_, meta, audioBuf, audioBufSize, audioDataLen,
                deadlineMs)) {
    conn_->stop();
    result.outcome = protocol::TurnOutcome::Error;
    snprintf(result.code, sizeof(result.code), "body_read_failed");
    snprintf(result.message, sizeof(result.message), "audio body read failed");
    return result;
  }

  conn_->stop();

  result.outcome = protocol::TurnOutcome::Success;
  result.httpStatus = meta.statusCode;
  return result;
}

int NetClient::get(const char* url, const char* apiKey, uint8_t* respBuf,
                   size_t respBufSize, size_t& respLen) {
  respLen = 0;

  if (!tlsReady_ || conn_ == nullptr) {
    return -1;
  }

  validation::ParsedUrl parsed;
  const char* err = validation::parseHttpsUrl(url, parsed, true);
  if (err != nullptr) {
    return -1;
  }

  uint32_t deadlineMs = millis() + cfg::kHttpVoiceTotalTimeoutMs;

  if (conn_->connectWithTimeout(parsed.host, parsed.port,
                                cfg::kHttpConnectTimeoutMs) != 1) {
    return -1;
  }

  const char* path = parsed.path[0] != '\0' ? parsed.path : "/";
  if (!sendRequest(*conn_, "GET", parsed.host, parsed.port, path, apiKey,
                   nullptr, nullptr, 0)) {
    conn_->stop();
    return -1;
  }

  char headBuf[cfg::kHttpHeaderBufferBytes];
  size_t headLen =
      readResponseHead(*conn_, headBuf, sizeof(headBuf), deadlineMs);
  if (headLen == 0) {
    conn_->stop();
    return -1;
  }

  http::ResponseMeta meta;
  http::ParseError perr = http::parseResponseHead(headBuf, headLen, meta);
  if (perr != http::ParseError::None) {
    conn_->stop();
    return -1;
  }

  if (!readBody(*conn_, meta, respBuf, respBufSize, respLen, deadlineMs)) {
    conn_->stop();
    return -1;
  }

  conn_->stop();
  return meta.statusCode;
}
