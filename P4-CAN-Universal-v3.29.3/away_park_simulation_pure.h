#pragma once
#include <cstdint>

static constexpr uint8_t AWAY_PARK_SIM_SEATBELT_PURE = 1u, AWAY_PARK_SIM_SEAT_PURE = 2u;
static constexpr uint32_t AWAY_PARK_SIM_TEMPLATE_FRESH_MS_PURE = 3000u;
static constexpr uint32_t AWAY_PARK_SIM_RESEND_MS_PURE = 20u;
// 0x3C2 兜底重发周期：原车 0x3C2 正常约 100ms 一帧，停流时用 100ms 补一帧。
static constexpr uint32_t AWAY_PARK_SIM_3C2_RESEND_MS_PURE = 100u;
// 0x3A1 兜底重发周期：倒车阶段原车 0x3A1 换成其它页（mux1）收不到合格 mux0 帧时，
// 用缓存模板按 100ms 补发一帧（计数器递增）。
static constexpr uint32_t AWAY_PARK_SIM_3A1_RESEND_MS_PURE = 100u;
// 0x3A1 加法校验种子：
//   0x14 = 本车实测（2026-12-16 倒车抓包 10/10 帧 + 12-09 历史样本 1/1 都是这个种子）；
//   0xC0 = 旧参考固件种子（保留兼容其它年款/平台）。
static constexpr uint8_t AWAY_PARK_SIM_3A1_SEED_PURE = 0x14u;
static constexpr uint8_t AWAY_PARK_SIM_3A1_SEED_LEGACY_PURE = 0xC0u;
// 2026-12-27 安全带保持：注入期间每 25ms 补发一帧「占位+带扣=1」的 0x30A（原车约 50ms 一帧）。
static constexpr uint32_t AWAY_PARK_SEAT_HOLD_30A_MS_PURE = 25u;

static inline uint8_t awayParkSimulationChecksum30aPure(const uint8_t *d) {
  uint16_t s = 0x0D;
  for (uint8_t i = 0; i < 7; i++) s += d[i];
  return (uint8_t)s;
}

static inline uint8_t awayParkSimulationChecksum30a4Pure(const uint8_t *d) {
  uint16_t s = 0x0D;
  for (uint8_t i = 0; i < 3; i++) s += d[i];
  return (uint8_t)s;
}

static inline uint8_t awayParkSimulationChecksum3a1SeedPure(const uint8_t *d, uint8_t seed) {
  uint16_t s = seed;
  for (uint8_t i = 0; i < 7; i++) s += d[i];
  return (uint8_t)s;
}

static inline uint8_t awayParkSimulationChecksum3a1Pure(const uint8_t *d) {
  return awayParkSimulationChecksum3a1SeedPure(d, AWAY_PARK_SIM_3A1_SEED_PURE);
}

// 返回匹配成功的种子；0xFF 表示两种种子都不匹配（不是合格的 0x3A1 帧）。
static inline uint8_t awayParkSimulation3a1SeedMatchPure(const uint8_t *d) {
  if (!d) return 0xFFu;
  if (awayParkSimulationChecksum3a1SeedPure(d, AWAY_PARK_SIM_3A1_SEED_PURE) == d[7])
    return AWAY_PARK_SIM_3A1_SEED_PURE;
  if (awayParkSimulationChecksum3a1SeedPure(d, AWAY_PARK_SIM_3A1_SEED_LEGACY_PURE) == d[7])
    return AWAY_PARK_SIM_3A1_SEED_LEGACY_PURE;
  return 0xFFu;
}

static inline bool awayParkSimulationApply30aPure(uint8_t *d, uint8_t n, uint8_t m,
                                                  bool adv) {
  if (!d) return false;
  if (n == 4) {
    if (awayParkSimulationChecksum30a4Pure(d) != d[3]) return false;
    if (m & 2) d[0] = (d[0] & 0xF8) | 1;
    if (m & 1) d[0] = (d[0] & 0xE7) | 8;
    if (adv) d[2] = (d[2] & 0x0F) | ((((d[2] >> 4) + 1) & 15) << 4);
    d[3] = awayParkSimulationChecksum30a4Pure(d);
    return true;
  }
  if (n != 8 || awayParkSimulationChecksum30aPure(d) != d[7]) return false;
  if (m & 2) d[0] = (d[0] & 0xF8) | 1;
  if (m & 1) d[0] = (d[0] & 0xE7) | 8;
  if (adv) d[6] = (d[6] & 0x0F) | ((((d[6] >> 4) + 1) & 15) << 4);
  d[7] = awayParkSimulationChecksum30aPure(d);
  return true;
}

// 2026-12-27 安全带保持用：用指定计数器重写 0x30A（m=2 占位位、m=1 带扣位），校验重算。
// 计数器写在高半字节：bit48 起的高 4 位（dlc8 的 d[6]、dlc4 的 d[2]）。
static inline bool awayParkSimulationEncode30aPure(uint8_t *d, uint8_t n, uint8_t m,
                                                  uint8_t counter) {
  if (!d || (n != 4u && n != 8u)) return false;
  const uint8_t ci = (n == 4u) ? 2u : 6u;
  if (m & 2) d[0] = (uint8_t)((d[0] & 0xF8u) | 1u);
  if (m & 1) d[0] = (uint8_t)((d[0] & 0xE7u) | 8u);
  d[ci] = (uint8_t)((d[ci] & 0x0Fu) | (uint8_t)((counter & 0x0Fu) << 4));
  if (n == 4u) d[3] = awayParkSimulationChecksum30a4Pure(d);
  else d[7] = awayParkSimulationChecksum30aPure(d);
  return true;
}

// 已知校验种子时直接生成改写帧（不做页门/校验检查；重复调用是幂等的，只有 adv 会推进计数器）。
static inline bool awayParkSimulationEncode3a1Pure(uint8_t *d, uint8_t m, bool adv, uint8_t seed) {
  if (!d) return false;
  if (m & 2) d[0] |= 0x80;
  if (m & 1) {
    d[1] &= 0xDF;
    d[3] |= 0x40;
    d[3] &= 0xEF;
    d[4] &= 0xFC;
  }
  if (m & 4) d[3] |= 0x80;
  if (adv) d[6] = (d[6] & 0x0F) | ((((d[6] >> 4) + 1) & 15) << 4);
  d[7] = awayParkSimulationChecksum3a1SeedPure(d, seed);
  return true;
}

static inline bool awayParkSimulationApply3a1Pure(uint8_t *d, uint8_t n, uint8_t m,
                                                  bool adv) {
  if (!d || n != 8 || (d[6] & 15) != 2) return false;
  const uint8_t seed = awayParkSimulation3a1SeedMatchPure(d);
  if (seed == 0xFFu) return false;
  return awayParkSimulationEncode3a1Pure(d, m, adv, seed);
}

// 0x3C2 m0 的原始座椅开关：frontBuckleSwitch=byte6 bit0-1，
// frontOccupancySwitch=byte6 bit2-3；2=ON，1=OFF。
static inline bool awayParkSimulationApply3c2Pure(uint8_t *d, uint8_t n, uint8_t m) {
  if (!d || n != 8 || (d[0] & 3u) != 0u || m == 0u) return false;
  uint8_t low = d[6] & 0x0F;
  if (m & 2) low = (uint8_t)((low & 0x03u) | 0x08u);
  if (m & 1) low = (uint8_t)((low & 0x0Cu) | 0x02u);
  d[6] = (uint8_t)((d[6] & 0xF0u) | low);
  return true;
}

// 0x102 VCLEFT_doorStatus：byte0 bit0-3 = doorClosureStatusFront，2=CLOSED；
// byte0 bit4-7 是后门，保持原样。开门时 frontLatchStatus（bits14..17）也会从 2 变 1，
// 这里一并压回 CLOSED(2)（byte1 bit6-7 = 2，byte2 bit0-1 = 0），缓存整帧不可用时也有兜底。
static inline bool awayParkSimulationApply102Pure(uint8_t *d, uint8_t n, uint8_t m) {
  if (!d || n != 8 || m == 0u) return false;
  d[0] = (uint8_t)((d[0] & 0xF0u) | 0x02u);
  d[1] = (uint8_t)((d[1] & 0x3Fu) | (uint8_t)(2u << 6));
  d[2] = (uint8_t)(d[2] & 0xFCu);
  return true;
}

// 0x2E1 VCFRONT_status 只有 mux0（byte0 & 0x07 == 0）的 byte6 bit1=anyClosureOpen、
// bit2=anyDoorOpen 有效；其它 mux 页的 byte6 是别的信号，绝不能改写。
static inline bool awayParkSimulationApply2e1Pure(uint8_t *d, uint8_t n, uint8_t m) {
  if (!d || n != 8 || m == 0u || (d[0] & 0x07u) != 0u) return false;
  d[6] = (uint8_t)(d[6] & (uint8_t)~0x06u);
  return true;
}

// 0x3A1 在座页判据（实车 2026-12-18 抓包：司机在座/就绪时 d6 低 4 位=2；
// 司机开门离座后原车切到其它页，d6 低 4 位=0，driverPresent 位清 0）。
// 收到“离座页”时必须用缓存“在座页”改写回发，否则车机会看到真实离座状态直接挂 P。
static inline bool awayParkSimulation3a1PresentPagePure(const uint8_t *d) {
  return d && (d[6] & 0x0Fu) == 0x02u;
}

// 0x102 整帧“确实关门”：门闭合状态=2(CLOSED) 且前门锁扣状态 bits14..17=2(CLOSED)。
// 只改 byte0 低 4 位的半改帧挡不住开门瞬间同时变化的 d1/d2；缓存整帧关门模板前必须两处都确认。
static inline bool awayParkDoor102LatchClosedPure(const uint8_t *d, uint8_t dlc) {
  if (!d || dlc != 8u) return false;
  if ((d[0] & 0x0Fu) != 0x02u) return false;
  const uint8_t latch = (uint8_t)(((d[1] >> 6) & 0x03u) | ((d[2] & 0x03u) << 2));
  return latch == 0x02u;
}
