#pragma once
#include <Arduino.h>
#include <esp_system.h>
#include "blackbox_pure.h"

// Low-priority callers only (setup/loop/web/monitor). Each record() is a short
// spinlock around a scalar copy. No blocking, allocation, I/O or CAN TX work.
static portMUX_TYPE blackboxMux = portMUX_INITIALIZER_UNLOCKED;
static BlackboxEvent blackboxRing[BLACKBOX_CAPACITY] = {};
static uint32_t blackboxWrite = 0u;
static uint32_t blackboxSeq = 0u;
static uint32_t blackboxDropped = 0u;

static void blackboxResetForTest() {
  portENTER_CRITICAL(&blackboxMux);
  blackboxWrite = blackboxSeq = blackboxDropped = 0u;
  memset(blackboxRing, 0, sizeof(blackboxRing));
  portEXIT_CRITICAL(&blackboxMux);
}

static void blackboxRecord(uint8_t kind, uint16_t code, uint8_t level,
                           uint32_t arg0 = 0u, uint32_t arg1 = 0u) {
  const uint32_t now = (uint32_t)millis();
  portENTER_CRITICAL(&blackboxMux);
  BlackboxEvent &slot = blackboxRing[blackboxWrite];
  const uint32_t seq = blackboxSeq;
  slot.seq = seq + 1u;
  slot.uptimeMs = now;
  slot.code = code;
  slot.kind = kind;
  slot.level = level;
  slot.arg0 = arg0;
  slot.arg1 = arg1;
  blackboxWrite = blackboxNextIndex(blackboxWrite, BLACKBOX_CAPACITY);
  if (seq >= BLACKBOX_CAPACITY) ++blackboxDropped;
  blackboxSeq = seq + 1u;
  portEXIT_CRITICAL(&blackboxMux);
}

struct BlackboxSnapshotStats {
  uint32_t total, retained, dropped;
};
static uint32_t blackboxSnapshot(BlackboxEvent *out, uint32_t outCapacity,
                                 uint8_t minLevel, uint8_t kind, uint32_t afterSeq,
                                 BlackboxSnapshotStats &stats) {
  portENTER_CRITICAL(&blackboxMux);
  stats.total = blackboxSeq;
  stats.retained = blackboxRingCount(blackboxSeq, BLACKBOX_CAPACITY);
  stats.dropped = blackboxDropped;
  const uint32_t n = blackboxCollect(blackboxRing, BLACKBOX_CAPACITY, blackboxWrite,
                                     blackboxSeq, minLevel, kind, afterSeq, out, outCapacity);
  portEXIT_CRITICAL(&blackboxMux);
  return n;
}

static uint8_t blackboxResetReasonCode(esp_reset_reason_t r) {
  switch (r) {
    case ESP_RST_POWERON: return 1u;
    case ESP_RST_SW: return 2u;
    case ESP_RST_PANIC: return 3u;
    case ESP_RST_INT_WDT: return 4u;
    case ESP_RST_TASK_WDT: return 5u;
    case ESP_RST_WDT: return 6u;
    case ESP_RST_DEEPSLEEP: return 7u;
    case ESP_RST_BROWNOUT: return 8u;
    case ESP_RST_EXT: return 9u;
    case ESP_RST_SDIO: return 10u;
    default: return 0u;
  }
}
