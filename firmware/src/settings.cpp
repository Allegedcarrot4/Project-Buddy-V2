#include "settings.h"

#include <Preferences.h>

#include "config.h"
#include "log.h"
#include "validation.h"

namespace {

Preferences gPrefs;
bool gPrefsOpened = false;

// Copies a Preferences string into a fixed buffer, truncating safely.
void prefGetString(Preferences& prefs, const char* key, const char* def,
                   char* dst, size_t dstSize) {
  String val = prefs.getString(key, def);
  size_t n = val.length();
  if (n >= dstSize) {
    n = dstSize - 1;
  }
  memcpy(dst, val.c_str(), n);
  dst[n] = '\0';
}

void prefPutString(Preferences& prefs, const char* key, const char* value) {
  prefs.putString(key, value);
}

}  // namespace

char settings::wifiSsid[33] = {};
char settings::wifiPassword[65] = {};
char settings::apiKey[129] = {};
char settings::baseUrl[193] = {};

bool settings::load() {
  if (!gPrefsOpened) {
    gPrefs.begin("buddy", false);
    gPrefsOpened = true;
  }
  prefGetString(gPrefs, "wifi_ssid", "", wifiSsid, sizeof(wifiSsid));
  prefGetString(gPrefs, "wifi_pass", "", wifiPassword, sizeof(wifiPassword));
  prefGetString(gPrefs, "api_key", "", apiKey, sizeof(apiKey));
  prefGetString(gPrefs, "base_url", cfg::kDefaultBaseUrl, baseUrl,
                sizeof(baseUrl));
  // Always normalise: an empty base URL falls back to the default.
  if (baseUrl[0] == '\0') {
    const size_t n = strlen(cfg::kDefaultBaseUrl);
    memcpy(baseUrl, cfg::kDefaultBaseUrl, n + 1);
  }
  return true;
}

bool settings::save() {
  if (!gPrefsOpened) {
    return false;
  }
  prefPutString(gPrefs, "wifi_ssid", wifiSsid);
  prefPutString(gPrefs, "wifi_pass", wifiPassword);
  prefPutString(gPrefs, "api_key", apiKey);
  prefPutString(gPrefs, "base_url", baseUrl);
  return true;
}

void settings::clearWifi() {
  wifiSsid[0] = '\0';
  wifiPassword[0] = '\0';
  if (gPrefsOpened) {
    gPrefs.remove("wifi_ssid");
    gPrefs.remove("wifi_pass");
  }
}

void settings::clearApiKey() {
  apiKey[0] = '\0';
  if (gPrefsOpened) {
    gPrefs.remove("api_key");
  }
}

void settings::clearAll() {
  wifiSsid[0] = '\0';
  wifiPassword[0] = '\0';
  apiKey[0] = '\0';
  const size_t defLen = strlen(cfg::kDefaultBaseUrl);
  memcpy(baseUrl, cfg::kDefaultBaseUrl, defLen + 1);
  if (gPrefsOpened) {
    gPrefs.remove("wifi_ssid");
    gPrefs.remove("wifi_pass");
    gPrefs.remove("api_key");
    gPrefs.remove("base_url");
  }
}

bool settings::hasApiKey() {
  return apiKey[0] != '\0' && validation::validateApiKey(apiKey) == nullptr;
}

bool settings::hasWifi() {
  return wifiSsid[0] != '\0';
}

void settings::redactPrint(const char* name, const char* value) {
  const bool set = value != nullptr && value[0] != '\0';
  logLine("  %s: %s", name, set ? "*** (set)" : "(not set)");
}
