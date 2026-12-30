#include <cstdint>
#include <cstdio>
#include <cstring>
#include "../../P4-CAN-Universal-v3.29.3/blackbox_pure.h"

static int checks = 0, failures = 0;
#define CHECK(x) do { ++checks; if (!(x)) { ++failures; std::printf("FAIL %d: %s\n", __LINE__, #x); } } while (0)

static BlackboxEvent ring[BLACKBOX_CAPACITY];
static void put(uint32_t write, uint32_t seq, uint16_t code, uint8_t kind, uint8_t level, uint32_t ms) {
  BlackboxEvent &e = ring[write];
  e = {seq, ms, uint32_t(code), 0, code, kind, level};
}

int main() {
  // Empty and zero capacities must not dereference or fabricate rows.
  BlackboxEvent out[BLACKBOX_CAPACITY] = {};
  CHECK(blackboxCollect(ring, BLACKBOX_CAPACITY, 0, 0, BB_LEVEL_INFO, BLACKBOX_KIND_ANY, 0, out, 8) == 0);
  CHECK(blackboxCollect(nullptr, BLACKBOX_CAPACITY, 0, 1, 1, BLACKBOX_KIND_ANY, 0, out, 8) == 0);
  CHECK(blackboxCollect(ring, 0, 0, 1, 1, BLACKBOX_KIND_ANY, 0, out, 8) == 0);
  CHECK(blackboxCollect(ring, BLACKBOX_CAPACITY, 0, 1, 1, BLACKBOX_KIND_ANY, 0, nullptr, 8) == 0);
  CHECK(blackboxCollect(ring, BLACKBOX_CAPACITY, 0, 1, 1, BLACKBOX_KIND_ANY, 0, out, 0) == 0);
  CHECK(blackboxRingCount(5, BLACKBOX_CAPACITY) == 5);
  CHECK(blackboxRingCount(200, BLACKBOX_CAPACITY) == BLACKBOX_CAPACITY);
  CHECK(blackboxOldestIndex(5, 5, BLACKBOX_CAPACITY) == 0);
  CHECK(blackboxOldestIndex(3, 100, BLACKBOX_CAPACITY) == 3); // full ring starts at next write slot

  // 240 events force multiple wraps. Retain newest 96 in chronological order.
  uint32_t write = 0, seq = 0, dropped = 0;
  for (uint32_t i = 1; i <= 240; ++i) {
    put(write, i, uint16_t(i), uint8_t((i % 6) + 1), uint8_t((i % 4) + 1), i * 10);
    write = blackboxNextIndex(write, BLACKBOX_CAPACITY);
    if (seq >= BLACKBOX_CAPACITY) ++dropped;
    seq = i;
  }
  CHECK(write == 240 % BLACKBOX_CAPACITY);
  CHECK(dropped == 144);
  uint32_t n = blackboxCollect(ring, BLACKBOX_CAPACITY, write, seq, BB_LEVEL_INFO, BLACKBOX_KIND_ANY, 0, out, BLACKBOX_CAPACITY);
  CHECK(n == BLACKBOX_CAPACITY);
  CHECK(out[0].seq == 145 && out[95].seq == 240); // oldest 144 overwritten
  for (uint32_t i = 1; i < n; ++i) CHECK(out[i].seq == out[i - 1].seq + 1);

  // Last 4 rows match a small output capacity; oldest among those must be dropped.
  n = blackboxCollect(ring, BLACKBOX_CAPACITY, write, seq, BB_LEVEL_INFO, BLACKBOX_KIND_ANY, 0, out, 4);
  CHECK(n == 4 && out[0].seq == 237 && out[3].seq == 240);

  // Level, kind, afterSeq filtering and no accidental out-of-order copy.
  n = blackboxCollect(ring, BLACKBOX_CAPACITY, write, seq, BB_LEVEL_ERROR, BB_KIND_OTA, 180, out, 8);
  CHECK(n > 0 && n <= 8);
  for (uint32_t i = 0; i < n; ++i) {
    CHECK(out[i].level == BB_LEVEL_ERROR && out[i].kind == BB_KIND_OTA && out[i].seq > 180);
    if (i) CHECK(out[i].seq > out[i - 1].seq);
  }
  // Exact cursor: no duplicate replay after an export.
  const uint32_t cursor = out[n - 1].seq;
  CHECK(blackboxCollect(ring, BLACKBOX_CAPACITY, write, seq, BB_LEVEL_INFO, BLACKBOX_KIND_ANY, cursor, out, 8) > 0);
  CHECK(blackboxCollect(ring, BLACKBOX_CAPACITY, write, seq, BB_LEVEL_INFO, BLACKBOX_KIND_ANY, seq, out, 8) == 0);
  // Full ring with nothing matching must not invent output.
  CHECK(blackboxCollect(ring, BLACKBOX_CAPACITY, write, seq, BB_LEVEL_INFO, BLACKBOX_KIND_ANY, 240, out, 8) == 0);
  std::printf("blackbox pure checks=%d failures=%d\n", checks, failures);
  return failures ? 1 : 0;
}
