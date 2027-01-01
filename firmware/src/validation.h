// Pure validation / URL parsing helpers shared by the firmware and tests.
//
// No Arduino dependencies: this module is also compiled by the host test env.
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace validation {

// Parsed https:// URL.  Only visible-ASCII, credential-free URLs are accepted.
struct ParsedUrl {
  char host[128];   // normalised lower-case host (DNS name or IPv4)
  uint16_t port;    // explicit port or 443
  char path[256];   // path ("" for an empty/root base URL path)
};

// Each validator returns nullptr on success or a static human-readable error.
const char* validateApiKey(const char* key);
const char* validateSsid(const char* ssid);
const char* validateWifiPassword(const char* pass);
const char* validateBaseUrl(const char* url);

// Parses an https URL with optional port.  When allowPath is false only an
// empty path or a single trailing "/" is accepted (path is returned as "").
const char* parseHttpsUrl(const char* url, ParsedUrl& out, bool allowPath);

// Validates a backend audio_url against the configured base origin.
// Requires https, same host and port, and a safe "/v1/audio/<one-segment>" path.
const char* validateAudioUrl(const char* audioUrl, const ParsedUrl& base,
                             ParsedUrl& out);

bool hostEquals(const char* a, const char* b);

}  // namespace validation
