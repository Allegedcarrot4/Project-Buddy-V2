// Host test for the http_utils module.
// Compile: clang++ -std=c++17 -I../src -I. test_http.cpp http_utils.cpp -o test_http
#include <cstdio>
#include <cstring>

#include "http_utils.h"

static int gTests = 0;
static int gPassed = 0;

#define TEST(name)                                                            \
  printf("TEST: %s ... ", name);                                              \
  ++gTests
#define PASS()                                                                \
  do {                                                                        \
    printf("PASS\n");                                                         \
    ++gPassed;                                                                \
  } while (0)
#define FAIL(msg)                                                             \
  do {                                                                        \
    printf("FAIL: %s\n", msg);                                                \
  } while (0)
#define ASSERT(cond, msg)                                                     \
  do {                                                                        \
    if (!(cond)) {                                                            \
      FAIL(msg);                                                              \
      return;                                                                 \
    }                                                                         \
  } while (0)

void testFindHeaderEnd() {
  TEST("findHeaderEnd - CRLF");
  const char* head = "HTTP/1.1 200 OK\r\nContent-Length: 5\r\n\r\nbody";
  size_t off = http::findHeaderEnd(head, 40);
  ASSERT(off == 38, "should find header end after CRLFCRLF");
  PASS();

  TEST("findHeaderEnd - LF");
  const char* head2 = "HTTP/1.1 200 OK\nContent-Length: 5\n\nbody";
  off = http::findHeaderEnd(head2, 40);
  ASSERT(off != 0, "should find header end after LF LF");
  PASS();

  TEST("findHeaderEnd - incomplete");
  const char* head3 = "HTTP/1.1 200 OK\r\n";
  off = http::findHeaderEnd(head3, 16);
  ASSERT(off == 0, "incomplete head should return 0");
  PASS();
}

void testParseResponseHead() {
  TEST("parseResponseHead - 200 OK");
  const char* head = "HTTP/1.1 200 OK\r\n"
                     "Content-Type: application/json\r\n"
                     "Content-Length: 12\r\n"
                     "Connection: close\r\n"
                     "X-Request-Id: abc123\r\n"
                     "\r\n";
  size_t headLen = strlen(head);
  http::ResponseMeta meta;
  http::ParseError err = http::parseResponseHead(head, headLen, meta);
  ASSERT(err == http::ParseError::None, "parse should succeed");
  ASSERT(meta.statusCode == 200, "status should be 200");
  ASSERT(!meta.chunked, "should not be chunked");
  ASSERT(meta.hasContentLength, "should have Content-Length");
  ASSERT(meta.contentLength == 12, "content length should be 12");
  ASSERT(strcmp(meta.contentType, "application/json") == 0, "content type should match");
  ASSERT(meta.connectionClose, "connection should be close");
  ASSERT(strcmp(meta.requestId, "abc123") == 0, "request id should match");
  PASS();

  TEST("parseResponseHead - chunked");
  const char* head2 = "HTTP/1.1 200 OK\r\n"
                      "Transfer-Encoding: chunked\r\n"
                      "\r\n";
  http::ResponseMeta meta2;
  err = http::parseResponseHead(head2, strlen(head2), meta2);
  ASSERT(err == http::ParseError::None, "parse should succeed");
  ASSERT(meta2.chunked, "should be chunked");
  PASS();

  TEST("parseResponseHead - bad status line");
  const char* head3 = "BAD STATUS\r\n\r\n";
  http::ResponseMeta meta3;
  err = http::parseResponseHead(head3, strlen(head3), meta3);
  ASSERT(err == http::ParseError::BadStatusLine, "should be BadStatusLine");
  PASS();

  TEST("parseResponseHead - conflicting content length");
  const char* head4 = "HTTP/1.1 200 OK\r\n"
                      "Content-Length: 10\r\n"
                      "Content-Length: 20\r\n"
                      "\r\n";
  http::ResponseMeta meta4;
  err = http::parseResponseHead(head4, strlen(head4), meta4);
  ASSERT(err == http::ParseError::ConflictingContentLength, "should be ConflictingContentLength");
  PASS();
}

void testChunkedDecoder() {
  TEST("ChunkedDecoder - single chunk");
  // "5\r\nHello\r\n0\r\n\r\n"
  const uint8_t data[] = {0x35, 0x0D, 0x0A, 'H', 'e', 'l', 'l', 'o',
                          0x0D, 0x0A, 0x30, 0x0D, 0x0A, 0x0D, 0x0A};
  http::ChunkedDecoder dec;
  uint8_t out[16];
  size_t inConsumed = 0, outProduced = 0;
  auto r = dec.feed(data, sizeof(data), inConsumed, out, sizeof(out), outProduced);
  ASSERT(r == http::ChunkedDecoder::Result::Done, "should be Done");
  ASSERT(outProduced == 5, "should produce 5 bytes");
  ASSERT(memcmp(out, "Hello", 5) == 0, "data should match");
  PASS();

  TEST("ChunkedDecoder - multiple feeds");
  const uint8_t part1[] = {0x35, 0x0D, 0x0A, 'H', 'e'};
  const uint8_t part2[] = {'l', 'l', 'o', 0x0D, 0x0A, 0x30, 0x0D, 0x0A, 0x0D, 0x0A};
  http::ChunkedDecoder dec2;
  uint8_t out2[16];
  size_t ic1 = 0, op1 = 0;
  auto r1 = dec2.feed(part1, sizeof(part1), ic1, out2, sizeof(out2), op1);
  ASSERT(r1 == http::ChunkedDecoder::Result::NeedMore, "should need more");
  ASSERT(op1 == 2, "should produce 2 bytes (He)");
  size_t ic2 = 0, op2 = 0;
  auto r2 = dec2.feed(part2, sizeof(part2), ic2, out2 + op1, sizeof(out2) - op1, op2);
  ASSERT(r2 == http::ChunkedDecoder::Result::Done, "should be Done");
  ASSERT(op1 + op2 == 5, "should produce 5 bytes total");
  ASSERT(memcmp(out2, "Hello", 5) == 0, "data should match");
  PASS();

  TEST("ChunkedDecoder - chunk extensions");
  const uint8_t data3[] = {'5', ';', 'e', 'x', 't', '=',
                           '1', 0x0D, 0x0A, 'H', 'e', 'l', 'l', 'o',
                           0x0D, 0x0A, '0', 0x0D, 0x0A, 0x0D, 0x0A};
  http::ChunkedDecoder dec3;
  uint8_t out3[16];
  size_t ic3 = 0, op3 = 0;
  auto r3 = dec3.feed(data3, sizeof(data3), ic3, out3, sizeof(out3), op3);
  ASSERT(r3 == http::ChunkedDecoder::Result::Done, "should be Done");
  ASSERT(op3 == 5, "should produce 5 bytes");
  PASS();
}

int main() {
  testFindHeaderEnd();
  testParseResponseHead();
  testChunkedDecoder();

  printf("\n%d/%d tests passed\n", gPassed, gTests);
  return gPassed == gTests ? 0 : 1;
}
