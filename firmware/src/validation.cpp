#include "validation.h"

#include <string.h>

#include "config.h"

namespace validation {
namespace {

char asciiLower(char c) {
  return (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c;
}

bool startsWithHttps(const char* s) {
  static const char kPrefix[] = "https://";
  for (size_t i = 0; i < 8; ++i) {
    if (s[i] == '\0' || asciiLower(s[i]) != kPrefix[i]) {
      return false;
    }
  }
  return true;
}

bool startsWithHttp(const char* s) {
  static const char kPrefix[] = "http://";
  for (size_t i = 0; i < 7; ++i) {
    if (s[i] == '\0' || asciiLower(s[i]) != kPrefix[i]) {
      return false;
    }
  }
  return true;
}

// Length of a NUL-terminated string, or limit+1 when the NUL is not found
// within the first `limit` bytes.
size_t boundedLength(const char* s, size_t limit) {
  size_t n = 0;
  while (n <= limit && s[n] != '\0') {
    ++n;
  }
  return n;
}

bool isDigit(char c) {
  return c >= '0' && c <= '9';
}

bool isAlpha(char c) {
  return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
}

bool isAlnum(char c) {
  return isAlpha(c) || isDigit(c);
}

bool isHex(char c) {
  return isDigit(c) || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
}

bool isVisibleAscii(char c) {
  const unsigned char u = static_cast<unsigned char>(c);
  return u >= 0x21 && u <= 0x7E;
}

bool isPrintableAscii(char c) {
  const unsigned char u = static_cast<unsigned char>(c);
  return u >= 0x20 && u <= 0x7E;
}

bool isValidIpv4(const char* host) {
  int parts = 0;
  const char* p = host;
  while (true) {
    const char* dot = strchr(p, '.');
    const size_t len = dot ? static_cast<size_t>(dot - p) : strlen(p);
    if (len == 0 || len > 3) {
      return false;
    }
    unsigned value = 0;
    for (size_t i = 0; i < len; ++i) {
      if (!isDigit(p[i])) {
        return false;
      }
      value = value * 10u + static_cast<unsigned>(p[i] - '0');
    }
    if (value > 255u) {
      return false;
    }
    ++parts;
    if (!dot) {
      break;
    }
    p = dot + 1;
  }
  return parts == 4;
}

bool isValidHostname(const char* host, size_t len) {
  if (len == 0 || len > cfg::kMaxHostLen) {
    return false;
  }
  size_t labelLen = 0;
  bool labelHasAlnum = false;
  for (size_t i = 0; i < len; ++i) {
    const char c = host[i];
    if (c == '.') {
      if (labelLen == 0 || labelLen > 63 || !labelHasAlnum) {
        return false;
      }
      labelLen = 0;
      labelHasAlnum = false;
      continue;
    }
    if (!(isAlnum(c) || c == '-')) {
      return false;
    }
    if (labelLen == 0 && c == '-') {
      return false;
    }
    if (isAlnum(c)) {
      labelHasAlnum = true;
    }
    ++labelLen;
    if (labelLen > 63) {
      return false;
    }
  }
  if (labelLen == 0 || labelLen > 63 || !labelHasAlnum) {
    return false;
  }
  // Reject an all-numeric final label unless the host is a valid IPv4.
  const char* lastDot = strrchr(host, '.');
  const char* lastLabel = lastDot ? lastDot + 1 : host;
  bool lastAllDigits = true;
  for (const char* p = lastLabel; *p; ++p) {
    if (!isDigit(*p)) {
      lastAllDigits = false;
      break;
    }
  }
  const bool allDigitsAndDots = strspn(host, "0123456789.") == len;
  if (allDigitsAndDots) {
    return false;  // handled by isValidIpv4()
  }
  if (lastAllDigits) {
    return false;
  }
  return true;
}

bool isSafePath(const char* path, size_t len) {
  if (len == 0 || len >= 256) {
    return false;
  }
  if (path[0] != '/') {
    return false;
  }
  for (size_t i = 0; i < len; ++i) {
    const char c = path[i];
    if (!(isAlnum(c) || c == '-' || c == '.' || c == '_' || c == '~' || c == '/')) {
      return false;
    }
  }
  if (strstr(path, "//") != nullptr || strstr(path, "/..") != nullptr ||
      strstr(path, "/.") != nullptr) {
    return false;
  }
  return true;
}

}  // namespace

const char* validateApiKey(const char* key) {
  if (key == nullptr || key[0] == '\0') {
    return "API key is empty";
  }
  const size_t len = boundedLength(key, cfg::kMaxApiKeyLen);
  if (len > cfg::kMaxApiKeyLen) {
    return "API key is too long (max 128 characters)";
  }
  for (size_t i = 0; i < len; ++i) {
    if (!isVisibleAscii(key[i])) {
      return "API key may only contain visible non-space ASCII characters";
    }
  }
  return nullptr;
}

const char* validateSsid(const char* ssid) {
  if (ssid == nullptr || ssid[0] == '\0') {
    return "Wi-Fi SSID is empty";
  }
  const size_t len = boundedLength(ssid, cfg::kMaxSsidLen);
  if (len > cfg::kMaxSsidLen) {
    return "Wi-Fi SSID is too long (max 32 characters)";
  }
  for (size_t i = 0; i < len; ++i) {
    if (!isPrintableAscii(ssid[i])) {
      return "Wi-Fi SSID may only contain printable ASCII characters";
    }
  }
  return nullptr;
}

const char* validateWifiPassword(const char* pass) {
  if (pass == nullptr) {
    return "Wi-Fi password is missing";
  }
  const size_t len = boundedLength(pass, 64);
  if (len > 64) {
    return "Wi-Fi password is too long (max 64 characters)";
  }
  if (len == 0) {
    return nullptr;  // open network
  }
  if (len == 64) {
    for (size_t i = 0; i < len; ++i) {
      if (!isHex(pass[i])) {
        return "64-character Wi-Fi password must be hexadecimal (raw PSK)";
      }
    }
    return nullptr;
  }
  if (len < 8) {
    return "Wi-Fi password must be 8-63 characters (or 64 hex digits)";
  }
  for (size_t i = 0; i < len; ++i) {
    if (!isPrintableAscii(pass[i])) {
      return "Wi-Fi password may only contain printable ASCII characters";
    }
  }
  return nullptr;
}

const char* parseHttpsUrl(const char* url, ParsedUrl& out, bool allowPath) {
  memset(&out, 0, sizeof(out));
  out.port = 443;
  if (url == nullptr) {
    return "URL is missing";
  }
  const size_t len = boundedLength(url, cfg::kMaxUrlLen);
  if (len == 0) {
    return "URL is empty";
  }
  if (len > cfg::kMaxUrlLen) {
    return "URL is too long";
  }
  for (size_t i = 0; i < len; ++i) {
    if (!isVisibleAscii(url[i])) {
      return "URL contains invalid characters";
    }
  }
  if (!startsWithHttps(url)) {
    if (startsWithHttp(url)) {
      return "Only https:// URLs are allowed";
    }
    return "URL must start with https://";
  }
  if (strchr(url, '?') != nullptr || strchr(url, '#') != nullptr) {
    return "URL must not contain a query string or fragment";
  }
  const char* authority = url + 8;
  const char* slash = strchr(authority, '/');
  const size_t authLen = slash ? static_cast<size_t>(slash - authority) : strlen(authority);
  if (authLen == 0) {
    return "URL has no host";
  }
  if (memchr(authority, '@', authLen) != nullptr) {
    return "URL must not contain user info";
  }
  if (authority[0] == '[') {
    return "IPv6 URLs are not supported";
  }

  const char* colon = static_cast<const char*>(memchr(authority, ':', authLen));
  const size_t hostLen = colon ? static_cast<size_t>(colon - authority)
                               : authLen;
  if (hostLen == 0 || hostLen > cfg::kMaxHostLen) {
    return "Host name is empty or too long";
  }
  char hostBuf[128];
  for (size_t i = 0; i < hostLen; ++i) {
    hostBuf[i] = asciiLower(authority[i]);
  }
  hostBuf[hostLen] = '\0';
  const bool ipv4 = isValidIpv4(hostBuf);
  if (!ipv4 && !isValidHostname(hostBuf, hostLen)) {
    return "Host name is invalid";
  }
  memcpy(out.host, hostBuf, hostLen + 1);

  if (colon != nullptr) {
    const size_t portLen = authLen - hostLen - 1;
    if (portLen == 0 || portLen > 5) {
      return "Port is invalid";
    }
    unsigned value = 0;
    for (size_t i = 0; i < portLen; ++i) {
      const char c = colon[1 + i];
      if (!isDigit(c)) {
        return "Port is invalid";
      }
      value = value * 10u + static_cast<unsigned>(c - '0');
    }
    if (value == 0 || value > 65535u) {
      return "Port is out of range";
    }
    out.port = static_cast<uint16_t>(value);
  }

  const char* path = slash ? slash : "";
  const size_t pathLen = strlen(path);
  if (!allowPath) {
    if (pathLen == 1 && path[0] == '/') {
      out.path[0] = '\0';
    } else if (pathLen != 0) {
      return "Base URL must not include a path";
    }
    return nullptr;
  }
  if (pathLen == 0) {
    out.path[0] = '\0';
    return nullptr;
  }
  if (!isSafePath(path, pathLen)) {
    return "URL path contains unsupported characters";
  }
  if (pathLen >= sizeof(out.path)) {
    return "URL path is too long";
  }
  memcpy(out.path, path, pathLen + 1);
  return nullptr;
}

const char* validateBaseUrl(const char* url) {
  if (url == nullptr) {
    return "Base URL is missing";
  }
  const size_t len = boundedLength(url, cfg::kMaxBaseUrlLen);
  if (len > cfg::kMaxBaseUrlLen) {
    return "Base URL is too long (max 192 characters)";
  }
  ParsedUrl parsed;
  return parseHttpsUrl(url, parsed, false);
}

const char* validateAudioUrl(const char* audioUrl, const ParsedUrl& base,
                             ParsedUrl& out) {
  const char* err = parseHttpsUrl(audioUrl, out, true);
  if (err != nullptr) {
    return err;
  }
  if (!hostEquals(out.host, base.host) || out.port != base.port) {
    return "Audio URL host does not match the configured backend";
  }
  static const char kPrefix[] = "/v1/audio/";
  const size_t prefixLen = sizeof(kPrefix) - 1;
  if (strncmp(out.path, kPrefix, prefixLen) != 0) {
    return "Audio URL path is not a backend audio path";
  }
  const char* name = out.path + prefixLen;
  const size_t nameLen = strlen(name);
  if (nameLen == 0 || strchr(name, '/') != nullptr) {
    return "Audio URL file name is invalid";
  }
  return nullptr;
}

bool hostEquals(const char* a, const char* b) {
  if (a == nullptr || b == nullptr) {
    return false;
  }
  while (*a != '\0' && *b != '\0') {
    if (asciiLower(*a) != asciiLower(*b)) {
      return false;
    }
    ++a;
    ++b;
  }
  return *a == '\0' && *b == '\0';
}

}  // namespace validation
