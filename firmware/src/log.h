// Serial log helper: one complete line at a time, safe across tasks.
#pragma once

#include <stdarg.h>

// Creates the log mutex.  Call once from setup() after Serial.begin().
void logInit();

// Formats and prints one line terminated by "\r\n".  Never pass secrets
// (API key, Wi-Fi password) to this function.
void logLine(const char* fmt, ...) __attribute__((format(printf, 1, 2)));
