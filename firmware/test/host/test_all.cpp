// Combined host test runner for all pure modules.
// Compile: clang++ -std=c++17 -O2 -I../src -I. -I<ArduinoJson/src> test_all.cpp
//   validation.cpp wav_utils.cpp http_utils.cpp protocol.cpp touch_math.cpp
//   audio_convert.cpp -o test_all
#include <cstdio>
#include <cstring>

// Test declarations (each test returns 0 on success, non-zero on failure)
int test_validation();
int test_wav();
int test_http();
int test_touch();
int test_audio();
int test_protocol();

int main() {
  int failed = 0;
  printf("=== Validation ===\n"); if (test_validation() != 0) { ++failed; printf("FAILED\n"); }
  printf("=== WAV ===\n"); if (test_wav() != 0) { ++failed; printf("FAILED\n"); }
  printf("=== HTTP ===\n"); if (test_http() != 0) { ++failed; printf("FAILED\n"); }
  printf("=== Touch ===\n"); if (test_touch() != 0) { ++failed; printf("FAILED\n"); }
  printf("=== Audio ===\n"); if (test_audio() != 0) { ++failed; printf("FAILED\n"); }
  printf("=== Protocol ===\n"); if (test_protocol() != 0) { ++failed; printf("FAILED\n"); }
  printf("\n%d test groups failed\n", failed);
  return failed;
}

// Include test implementations directly
#include "test_validation.cpp"
#include "test_wav.cpp"
#include "test_http.cpp"
#include "test_touch.cpp"
#include "test_audio.cpp"
#include "test_protocol.cpp"
