#pragma once
#include <stdint.h>
#include <stddef.h>

// Bounded, RAM-only event journal. Values are fixed-size integers; no strings,
// allocation or I/O. The CAN tasks never call the writer.
static constexpr uint32_t BLACKBOX_CAPACITY = 96u;
static constexpr uint8_t BLACKBOX_KIND_ANY = 0xFFu;

enum BlackboxKind : uint8_t {
  BB_KIND_SYSTEM = 1,
  BB_KIND_NETWORK = 2,
  BB_KIND_CAN = 3,
  BB_KIND_FEATURE = 4,
  BB_KIND_CONFIG = 5,
  BB_KIND_OTA = 6,
};
enum BlackboxLevel : uint8_t {
  BB_LEVEL_INFO = 1,
  BB_LEVEL_NOTICE = 2,
  BB_LEVEL_WARN = 3,
  BB_LEVEL_ERROR = 4,
};
enum BlackboxCode : uint16_t {
  BB_CODE_BOOT = 1,             // arg0 reset reason code, arg1 boot count
  BB_CODE_BOARD = 2,            // arg0 board code
  BB_CODE_NETWORK = 3,          // arg0 phase code, arg1 link up
  BB_CODE_CAN_LINK = 4,         // arg0 bus (0..2), arg1 1=online 0=offline
  BB_CODE_CAN_BUSOFF = 5,       // arg0 bus, arg1 accumulated bus-off count
  BB_CODE_CAN_RECOVERY = 6,     // arg0 bus, arg1 accumulated recovery count
  BB_CODE_CAN_MAINTENANCE = 7,  // arg0 1=entered maintenance 0=left
  BB_CODE_AWAYPARK = 8,         // arg0 phase, arg1 reason
  BB_CODE_OTA = 9,              // arg0 stage (1 start, 2 success, 3 fail), arg1 error
  BB_CODE_SYSTEM_ACTION = 10,   // arg0 action (1 reboot 2 factory reset 3 board force 4 CAN reinit), arg1 result
  BB_CODE_CONFIG = 11,          // arg0 key id (1 away-park enable, 2 away-park DAS bits), arg1 value
  BB_CODE_POWER = 12,           // arg0 vehicle power state, arg1 (reason<<8)|faultReason
};

struct BlackboxEvent {
  uint32_t seq;
  uint32_t uptimeMs;
  uint32_t arg0;
  uint32_t arg1;
  uint16_t code;
  uint8_t kind;
  uint8_t level;
};

static inline uint32_t blackboxRingCount(uint32_t seq, uint32_t capacity) {
  return seq < capacity ? seq : capacity;
}

// Sequence increases monotonically. write is the next slot to replace.
static inline uint32_t blackboxOldestIndex(uint32_t write, uint32_t seq, uint32_t capacity) {
  if (capacity == 0u) return 0u;
  const uint32_t count = blackboxRingCount(seq, capacity);
  return (write + capacity - count) % capacity;
}

static inline uint32_t blackboxNextIndex(uint32_t index, uint32_t capacity) {
  return capacity == 0u ? 0u : (index + 1u) % capacity;
}

static inline bool blackboxEventMatches(const BlackboxEvent &e, uint8_t minLevel,
                                        uint8_t kind, uint32_t afterSeq) {
  return e.seq > afterSeq && e.level >= minLevel &&
         (kind == BLACKBOX_KIND_ANY || e.kind == kind);
}

// Oldest -> newest, skipping filtered rows. Never fabricates entries. When more
// rows match than fit, retains the NEWEST matching rows in chronological order.
static inline uint32_t blackboxCollect(const BlackboxEvent *ring, uint32_t capacity,
                                       uint32_t write, uint32_t seq, uint8_t minLevel,
                                       uint8_t kind, uint32_t afterSeq,
                                       BlackboxEvent *out, uint32_t outCapacity) {
  if (!ring || !out || capacity == 0u || outCapacity == 0u) return 0u;
  const uint32_t count = blackboxRingCount(seq, capacity);
  uint32_t first = blackboxOldestIndex(write, seq, capacity), n = 0u;
  for (uint32_t i = 0u; i < count; ++i) {
    const BlackboxEvent &e = ring[first];
    first = blackboxNextIndex(first, capacity);
    if (!blackboxEventMatches(e, minLevel, kind, afterSeq)) continue;
    if (n >= outCapacity) {
      // Drop the oldest retained entry, keep chronological order.
      for (uint32_t k = 1u; k < outCapacity; ++k) out[k - 1u] = out[k];
      out[outCapacity - 1u] = e;
    } else {
      out[n++] = e;
    }
  }
  return n;
}
