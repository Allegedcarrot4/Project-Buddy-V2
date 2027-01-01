// Persistent device settings stored in NVS (Preferences namespace "buddy").
//
// Wi-Fi SSID/password, API key and base URL are persisted so the device can
// reconnect and resume without re-provisioning on every boot.  Secrets are
// never logged or echoed to the serial console.
// No Arduino dependencies in this header: only fixed-size buffers.
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace settings {

// Loaded from NVS at startup; empty strings mean "not configured".
extern char wifiSsid[33];
extern char wifiPassword[65];
extern char apiKey[129];
extern char baseUrl[193];

// Initialises Preferences and loads all stored values.  Call once from setup().
// Returns false if NVS could not be opened (non-fatal; defaults are used).
bool load();

// Persists every field that differs from its default/empty state.
bool save();

// Clears Wi-Fi credentials only.
void clearWifi();

// Clears the API key only.
void clearApiKey();

// Clears everything and resets the base URL to its factory default.
void clearAll();

// Returns true when an API key is configured (non-empty, passes validation).
bool hasApiKey();

// Returns true when Wi-Fi SSID is configured.
bool hasWifi();

// Serial console redaction helper: prints the field name but masks the value.
void redactPrint(const char* name, const char* value);

}  // namespace settings
