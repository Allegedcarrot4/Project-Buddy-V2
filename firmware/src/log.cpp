#include "log.h"

#include <Arduino.h>
#include <stdio.h>

static SemaphoreHandle_t s_logMutex = nullptr;

void logInit() {
  if (s_logMutex == nullptr) {
    s_logMutex = xSemaphoreCreateMutex();
  }
}

void logLine(const char* fmt, ...) {
  char buf[320];
  va_list args;
  va_start(args, fmt);
  const int n = vsnprintf(buf, sizeof(buf), fmt, args);
  va_end(args);
  if (n <= 0) {
    return;
  }
  size_t len = static_cast<size_t>(n);
  if (len >= sizeof(buf)) {
    len = sizeof(buf) - 1;
  }
  if (s_logMutex != nullptr) {
    xSemaphoreTake(s_logMutex, portMAX_DELAY);
  }
  Serial.write(reinterpret_cast<const uint8_t*>(buf), len);
  Serial.write('\r');
  Serial.write('\n');
  if (s_logMutex != nullptr) {
    xSemaphoreGive(s_logMutex);
  }
}
