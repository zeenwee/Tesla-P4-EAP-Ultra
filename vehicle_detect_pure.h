#pragma once
#include <stdint.h>

// ─────────────────────────────────────────────────────────────────────────
// 车型自动识别 · 纯逻辑层（可离线回放，宿主单测直接包含本文件）
// 2026-12-22
//
// 只做被动观察：收帧 → 记指纹 → 判定「行为类」。
// 不向车发任何诊断请求（已明确暂不允许 UDS 读 VIN）。
//
// 指纹表来源：capture/live_autopark_ready_20261218.csv、
// capture/live_p_to_d_slot_ready_20261218.csv、
// capture/door_open_20261218_2347.csv 三份实车抓包逐总线 ID 统计：
// BODY 独占 251 个 / CHASSIS 独占 70 个 / PARTY 独占 44 个，
// 三路共有的 18 个（0x118 0x129 0x102 0x293 0x20E 0x7FF …）不作判据。
//
// 固件真正的行为只有三类（vehicle_profile.h 的分支只有 YL 与 Legacy 两组，
// Juniper≡Highland、Y Legacy≡3 Legacy）：
//   STANDARD_LEGACY  标准拓扑 + V12 老雷达平台 → 老款 3/Y（profile 3 / 5 行为一致）
//   STANDARD_NEW     标准拓扑 + V13/V14 焕新平台 → 焕新 3/Y（profile 2 / 4 行为一致）
//   YL               Model Y L 拓扑（暂无实测指纹表，保持手动选择）
//
// 判定刻意保守：证据冲突或不足一律不给结论，宁可让用户手选。
// ─────────────────────────────────────────────────────────────────────────

enum VehicleDetectRole : uint8_t {
  VEHICLE_DETECT_ROLE_UNKNOWN = 0,
  VEHICLE_DETECT_ROLE_BODY = 1,
  VEHICLE_DETECT_ROLE_CHASSIS = 2,
  VEHICLE_DETECT_ROLE_PARTY = 3,
};

enum VehicleDetectGeneration : uint8_t {
  VEHICLE_DETECT_GENERATION_UNKNOWN = 0,
  VEHICLE_DETECT_GENERATION_LEGACY = 1,  // V12 老雷达平台：0x229 / 0x39B / 雷达 USS
  VEHICLE_DETECT_GENERATION_V13 = 2,     // V13·V14 焕新平台：0x678 / 0x255 / 0x12B / 0x2BA
};

enum VehicleDetectClass : uint8_t {
  VEHICLE_DETECT_CLASS_NONE = 0,
  VEHICLE_DETECT_CLASS_STANDARD_LEGACY = 1,
  VEHICLE_DETECT_CLASS_STANDARD_NEW = 2,
  VEHICLE_DETECT_CLASS_YL = 3,
};

// ── 判定阈值 ───────────────────────────────────────────────────────────
// 单条控制器至少命中这么多种角色标记才认这条线的角色。
static constexpr uint8_t VEHICLE_DETECT_ROLE_MIN_HITS = 3;
// 最强角色必须比次强角色多这么多，避免「两三种子都沾」时乱认。
static constexpr uint8_t VEHICLE_DETECT_ROLE_MARGIN = 2;
// 平台代际至少命中这么多种标记。
static constexpr uint8_t VEHICLE_DETECT_GEN_MIN_HITS = 2;
// 自动套用的最低置信度。
static constexpr uint8_t VEHICLE_DETECT_AUTO_MIN_CONFIDENCE = 70;
// 采到多少帧才算「有流量」（车 Ready 后总线才会起流）。
static constexpr uint32_t VEHICLE_DETECT_MIN_FRAMES = 200;

// ── 角色标记表（按位索引，命中即置位） ─────────────────────────────────
static constexpr uint8_t VEHICLE_DETECT_BODY_MARKER_COUNT = 20;
static constexpr uint16_t VEHICLE_DETECT_BODY_MARKERS[VEHICLE_DETECT_BODY_MARKER_COUNT] = {
    0x212, 0x300, 0x2F2, 0x132, 0x292, 0x3DB, 0x39A, 0x545, 0x6C8, 0x381,
    0x719, 0x441, 0x243, 0x1F8, 0x3C8, 0x40A, 0x122, 0x123, 0x789, 0x2A7,
};

static constexpr uint8_t VEHICLE_DETECT_CHASSIS_MARKER_COUNT = 21;
static constexpr uint16_t VEHICLE_DETECT_CHASSIS_MARKERS[VEHICLE_DETECT_CHASSIS_MARKER_COUNT] = {
    0x24E, 0x410, 0x413, 0x415, 0x425, 0x3CB, 0x3CA, 0x3FC, 0x39E, 0x30E,
    0x259, 0x26E, 0x4FE, 0x505, 0x22E, 0x32E, 0x33E, 0x131, 0x141, 0x1C6, 0x2F8,
};

static constexpr uint8_t VEHICLE_DETECT_PARTY_MARKER_COUNT = 15;
static constexpr uint16_t VEHICLE_DETECT_PARTY_MARKERS[VEHICLE_DETECT_PARTY_MARKER_COUNT] = {
    0x30A, 0x248, 0x34F, 0x38E, 0x38F, 0x39C, 0x3E1, 0x104, 0x105,
    0x11B, 0x032, 0x370, 0x38C, 0x3B5, 0x299,
};

// ── 平台代际标记表 ─────────────────────────────────────────────────────
static constexpr uint8_t VEHICLE_DETECT_LEGACY_MARKER_COUNT = 7;
static constexpr uint16_t VEHICLE_DETECT_LEGACY_MARKERS[VEHICLE_DETECT_LEGACY_MARKER_COUNT] = {
    0x229, 0x39B, 0x20E, 0x22E, 0x32E, 0x33E, 0x389,
};

static constexpr uint8_t VEHICLE_DETECT_V13_MARKER_COUNT = 4;
static constexpr uint16_t VEHICLE_DETECT_V13_MARKERS[VEHICLE_DETECT_V13_MARKER_COUNT] = {
    0x678, 0x255, 0x12B, 0x2BA,
};

// ── 转向方式证据帧（只作佐证，不单独下结论） ───────────────────────────
static constexpr uint16_t VEHICLE_DETECT_STALK_EVIDENCE_ID = 0x249;    // 转向拨杆
static constexpr uint16_t VEHICLE_DETECT_VC_SWITCH_EVIDENCE_ID = 0x3C2; // 方向盘开关

// 返回 (role << 5) | bitIndex；0 表示不是角色标记。
static inline uint8_t vehicleDetectMarkerOf(uint16_t id) {
  switch (id) {
    // BODY
    case 0x212: return (1u << 5) | 0;  case 0x300: return (1u << 5) | 1;
    case 0x2F2: return (1u << 5) | 2;  case 0x132: return (1u << 5) | 3;
    case 0x292: return (1u << 5) | 4;  case 0x3DB: return (1u << 5) | 5;
    case 0x39A: return (1u << 5) | 6;  case 0x545: return (1u << 5) | 7;
    case 0x6C8: return (1u << 5) | 8;  case 0x381: return (1u << 5) | 9;
    case 0x719: return (1u << 5) | 10; case 0x441: return (1u << 5) | 11;
    case 0x243: return (1u << 5) | 12; case 0x1F8: return (1u << 5) | 13;
    case 0x3C8: return (1u << 5) | 14; case 0x40A: return (1u << 5) | 15;
    case 0x122: return (1u << 5) | 16; case 0x123: return (1u << 5) | 17;
    case 0x789: return (1u << 5) | 18; case 0x2A7: return (1u << 5) | 19;
    // CHASSIS
    case 0x24E: return (2u << 5) | 0;  case 0x410: return (2u << 5) | 1;
    case 0x413: return (2u << 5) | 2;  case 0x415: return (2u << 5) | 3;
    case 0x425: return (2u << 5) | 4;  case 0x3CB: return (2u << 5) | 5;
    case 0x3CA: return (2u << 5) | 6;  case 0x3FC: return (2u << 5) | 7;
    case 0x39E: return (2u << 5) | 8;  case 0x30E: return (2u << 5) | 9;
    case 0x259: return (2u << 5) | 10; case 0x26E: return (2u << 5) | 11;
    case 0x4FE: return (2u << 5) | 12; case 0x505: return (2u << 5) | 13;
    case 0x22E: return (2u << 5) | 14; case 0x32E: return (2u << 5) | 15;
    case 0x33E: return (2u << 5) | 16; case 0x131: return (2u << 5) | 17;
    case 0x141: return (2u << 5) | 18; case 0x1C6: return (2u << 5) | 19;
    case 0x2F8: return (2u << 5) | 20;
    // PARTY
    case 0x30A: return (3u << 5) | 0;  case 0x248: return (3u << 5) | 1;
    case 0x34F: return (3u << 5) | 2;  case 0x38E: return (3u << 5) | 3;
    case 0x38F: return (3u << 5) | 4;  case 0x39C: return (3u << 5) | 5;
    case 0x3E1: return (3u << 5) | 6;  case 0x104: return (3u << 5) | 7;
    case 0x105: return (3u << 5) | 8;  case 0x11B: return (3u << 5) | 9;
    case 0x032: return (3u << 5) | 10; case 0x370: return (3u << 5) | 11;
    case 0x38C: return (3u << 5) | 12; case 0x3B5: return (3u << 5) | 13;
    case 0x299: return (3u << 5) | 14;
    default: return 0;
  }
}

static inline int vehicleDetectLegacyBit(uint16_t id) {
  switch (id) {
    case 0x229: return 0; case 0x39B: return 1; case 0x20E: return 2;
    case 0x22E: return 3; case 0x32E: return 4; case 0x33E: return 5;
    case 0x389: return 6;
    default: return -1;
  }
}

static inline int vehicleDetectV13Bit(uint16_t id) {
  switch (id) {
    case 0x678: return 0; case 0x255: return 1; case 0x12B: return 2; case 0x2BA: return 3;
    default: return -1;
  }
}

// ── 累加器（无线程模型，宿主可直接回放） ───────────────────────────────
struct VehicleDetectAccum {
  uint32_t bodyMask[3] = {};
  uint32_t chassisMask[3] = {};
  uint32_t partyMask[3] = {};
  uint32_t legacyMask = 0;
  uint32_t v13Mask = 0;
  uint32_t frames[3] = {};
  uint32_t totalFrames = 0;
  uint8_t stalkSeen = 0;
  uint8_t vcSwitchSeen = 0;
};

static inline void vehicleDetectAccumObserve(VehicleDetectAccum &a, uint8_t bus, uint16_t id) {
  if (bus >= 3) return;
  a.frames[bus]++;
  a.totalFrames++;
  const uint8_t marker = vehicleDetectMarkerOf(id);
  if (marker) {
    const uint8_t role = (uint8_t)(marker >> 5);
    const uint32_t bit = 1u << (marker & 0x1fu);
    if (role == VEHICLE_DETECT_ROLE_BODY) a.bodyMask[bus] |= bit;
    else if (role == VEHICLE_DETECT_ROLE_CHASSIS) a.chassisMask[bus] |= bit;
    else if (role == VEHICLE_DETECT_ROLE_PARTY) a.partyMask[bus] |= bit;
  }
  const int legacyBit = vehicleDetectLegacyBit(id);
  if (legacyBit >= 0) a.legacyMask |= 1u << legacyBit;
  const int v13Bit = vehicleDetectV13Bit(id);
  if (v13Bit >= 0) a.v13Mask |= 1u << v13Bit;
  if (id == VEHICLE_DETECT_STALK_EVIDENCE_ID) a.stalkSeen = 1;
  else if (id == VEHICLE_DETECT_VC_SWITCH_EVIDENCE_ID) a.vcSwitchSeen = 1;
}

static inline uint8_t vehicleDetectPopcount32(uint32_t v) {
  uint8_t n = 0;
  while (v) { v &= v - 1u; n++; }
  return n;
}

// ── 判定输入 ───────────────────────────────────────────────────────────
struct VehicleDetectScores {
  uint8_t body[3] = {};
  uint8_t chassis[3] = {};
  uint8_t party[3] = {};
  uint8_t legacy = 0;
  uint8_t v13 = 0;
  uint32_t totalFrames = 0;
};

static inline void vehicleDetectAccumScores(const VehicleDetectAccum &a, VehicleDetectScores &out) {
  for (unsigned b = 0; b < 3; ++b) {
    out.body[b] = vehicleDetectPopcount32(a.bodyMask[b]);
    out.chassis[b] = vehicleDetectPopcount32(a.chassisMask[b]);
    out.party[b] = vehicleDetectPopcount32(a.partyMask[b]);
  }
  out.legacy = vehicleDetectPopcount32(a.legacyMask);
  out.v13 = vehicleDetectPopcount32(a.v13Mask);
  out.totalFrames = a.totalFrames;
}

// ── 判定结果 ───────────────────────────────────────────────────────────
struct VehicleDetectVerdict {
  uint8_t cls = VEHICLE_DETECT_CLASS_NONE;
  uint8_t generation = VEHICLE_DETECT_GENERATION_UNKNOWN;
  uint8_t role[3] = {VEHICLE_DETECT_ROLE_UNKNOWN, VEHICLE_DETECT_ROLE_UNKNOWN,
                     VEHICLE_DETECT_ROLE_UNKNOWN};
  uint8_t wiringStandard = 0;   // 1 = 接线符合标准 3/Y（CAN1=BODY, CAN2=CHASSIS, CAN3=PARTY）
  uint8_t confidence = 0;        // 0..100
  uint8_t profile = 0;           // 推荐的 profile id（0 = 无）
  uint8_t turn = 0;              // 推荐的转向方式（0 未定 / 1 有拨杆 / 2 无拨杆）
  uint8_t determined = 0;        // 1 = 给出结论
};

static inline VehicleDetectVerdict vehicleDetectClassifyPure(const VehicleDetectScores &s,
                                                             bool requireParty = true) {
  VehicleDetectVerdict v{};
  uint8_t resolved = 0;
  for (unsigned b = 0; b < 3; ++b) {
    const uint8_t candidates[3] = {s.body[b], s.chassis[b], s.party[b]};
    uint8_t bestRole = VEHICLE_DETECT_ROLE_UNKNOWN;
    uint8_t best = 0;
    uint8_t second = 0;
    for (unsigned r = 0; r < 3; ++r) {
      if (candidates[r] > best) {
        second = best;
        best = candidates[r];
        bestRole = (uint8_t)(r + 1u);
      } else if (candidates[r] > second) {
        second = candidates[r];
      }
    }
    if (best >= VEHICLE_DETECT_ROLE_MIN_HITS && best >= (uint8_t)(second + VEHICLE_DETECT_ROLE_MARGIN)) {
      v.role[b] = bestRole;
      resolved++;
    }
  }

  if (s.legacy >= VEHICLE_DETECT_GEN_MIN_HITS && s.v13 == 0)
    v.generation = VEHICLE_DETECT_GENERATION_LEGACY;
  else if (s.v13 >= VEHICLE_DETECT_GEN_MIN_HITS && s.legacy == 0)
    v.generation = VEHICLE_DETECT_GENERATION_V13;

  // 标准接线：CAN1(BODY 控制器) 必须是车身、CAN3(PARTY 控制器) 必须是扩展线；
  // CAN2 没接或角色未定都可以，只有角色冲突才判为非标。
  const bool bodyOk = v.role[0] == VEHICLE_DETECT_ROLE_BODY;
  // T2CAN 是 2 路板（CAN A / CAN B）：只有当前拓扑真的带 PARTY 路时才要求 party 槽。
  const bool partyOk = !requireParty || v.role[2] == VEHICLE_DETECT_ROLE_PARTY;
  const bool chassisOk = v.role[1] == VEHICLE_DETECT_ROLE_CHASSIS ||
                         v.role[1] == VEHICLE_DETECT_ROLE_UNKNOWN;
  v.wiringStandard = (bodyOk && partyOk && chassisOk) ? 1u : 0u;

  if (v.wiringStandard && v.generation == VEHICLE_DETECT_GENERATION_LEGACY) {
    v.cls = VEHICLE_DETECT_CLASS_STANDARD_LEGACY;
    v.profile = 3;  // Model Y Legacy：与 Model 3 Legacy 在固件内行为一致
    v.turn = 1;     // 老平台：有转向拨杆
  } else if (v.wiringStandard && v.generation == VEHICLE_DETECT_GENERATION_V13) {
    v.cls = VEHICLE_DETECT_CLASS_STANDARD_NEW;
    v.profile = 4;  // Model 3 Highland：与 Model Y Juniper 在固件内行为一致
    v.turn = 2;     // 焕新平台：无转向拨杆
  }

  if (v.wiringStandard) v.confidence = 35;
  if (v.generation != VEHICLE_DETECT_GENERATION_UNKNOWN) v.confidence = (uint8_t)(v.confidence + 35);
  v.confidence = (uint8_t)(v.confidence + resolved * 10);
  if (v.confidence > 100) v.confidence = 100;
  v.determined = v.cls != VEHICLE_DETECT_CLASS_NONE ? 1u : 0u;
  return v;
}

// 自动套用（写入 NVS）的门槛：结论明确 + 置信度够 + 采样量够。
static inline bool vehicleDetectAutoEligiblePure(const VehicleDetectVerdict &v, uint32_t totalFrames) {
  return v.determined && v.confidence >= VEHICLE_DETECT_AUTO_MIN_CONFIDENCE &&
         totalFrames >= VEHICLE_DETECT_MIN_FRAMES;
}

static inline const char *vehicleDetectRoleName(uint8_t role) {
  switch (role) {
    case VEHICLE_DETECT_ROLE_BODY: return "BODY";
    case VEHICLE_DETECT_ROLE_CHASSIS: return "CHASSIS";
    case VEHICLE_DETECT_ROLE_PARTY: return "PARTY";
    default: return "UNKNOWN";
  }
}

static inline const char *vehicleDetectGenerationName(uint8_t generation) {
  switch (generation) {
    case VEHICLE_DETECT_GENERATION_LEGACY: return "LEGACY";
    case VEHICLE_DETECT_GENERATION_V13: return "V13";
    default: return "UNKNOWN";
  }
}

static inline const char *vehicleDetectClassName(uint8_t cls) {
  switch (cls) {
    case VEHICLE_DETECT_CLASS_STANDARD_LEGACY: return "STANDARD_LEGACY";
    case VEHICLE_DETECT_CLASS_STANDARD_NEW: return "STANDARD_NEW";
    case VEHICLE_DETECT_CLASS_YL: return "YL";
    default: return "NONE";
  }
}
