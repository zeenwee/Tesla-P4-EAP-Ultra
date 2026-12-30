#pragma once
#include <stdint.h>

// 测试桩：与宿主工程同名的外部依赖头（真实文件在完整固件工程中）。
// 只提供 away_park_pure.h 用到的加性校验和实现。
static inline uint8_t teslaAdditiveChecksumPure(uint16_t canId, const uint8_t *data) {
  uint16_t sum = (uint16_t)(canId >> 8) + (uint16_t)(canId & 0xFFu);
  for (uint8_t i = 0; i < 7u; ++i) sum += data[i];
  return (uint8_t)sum;
}
