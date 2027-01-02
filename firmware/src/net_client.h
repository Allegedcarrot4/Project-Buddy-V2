// HTTPS client for the Project Buddy voice backend.
//
// Wraps NetworkClientSecure with tuned TLS timeouts (bounded handshake +
// post-connect socket timeouts) and a small custom HTTP/1.1 client that
// enforces per-operation deadlines, supports multipart upload and chunked /
// content-length response bodies.  TLS uses the pinned ISRG Root X1 anchor;
// setInsecure() is never called.
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "config.h"
#include "http_utils.h"
#include "protocol.h"
#include "validation.h"

// Forward declaration: defined in net_client.cpp.
class SecureConnection;

class NetClient {
 public:
  NetClient();
  ~NetClient();

  NetClient(const NetClient&) = delete;
  NetClient& operator=(const NetClient&) = delete;

  // Loads the pinned CA cert and initialises SNTP.  Call once from setup()
  // after Wi-Fi is connected.  Returns false on failure.
  bool begin();

  // POST {base}/v1/ai-voice-turn with a WAV audio upload. Evaluates the JSON
  // response and returns a TurnResult.  `base` must already be validated.
  protocol::TurnResult voiceTurn(const uint8_t* wavData, size_t wavBytes,
                                 const char* apiKey,
                                 const validation::ParsedUrl& base);

  // GET `audioUrl` (must validate against `base`) and store the WAV payload
  // into `audioBuf` (cap `audioBufSize`).  Returns a TurnResult with
  // outcome::Success when the audio was fully downloaded.
  protocol::TurnResult downloadAudio(const char* audioUrl, const char* apiKey,
                                     uint8_t* audioBuf, size_t audioBufSize,
                                     size_t& audioDataLen);

  // Simple GET returning the HTTP status code and body.  Used for /health.
  int get(const char* url, const char* apiKey, uint8_t* respBuf,
          size_t respBufSize, size_t& respLen);

  bool tlsReady() const { return tlsReady_; }

 private:
  bool waitForSntp(uint32_t timeoutMs);
  bool sntpSynced() const;

  SecureConnection* conn_ = nullptr;
  bool tlsReady_ = false;
};
