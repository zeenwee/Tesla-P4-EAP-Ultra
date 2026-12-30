#include <cstdint>
#include <cstdio>

#include "../../P4-CAN-Universal-v3.29.3/vehicle_detect_pure.h"

static int checks = 0, failures = 0;
#define CHECK(x) do { ++checks; if (!(x)) { ++failures; std::printf("FAIL %d: %s\n", __LINE__, #x); } } while (0)

// 喂一整张角色标记表到某条控制器上。
static void feedTable(VehicleDetectAccum &a, uint8_t bus, const uint16_t *table, uint8_t count) {
  for (uint8_t i = 0; i < count; ++i) vehicleDetectAccumObserve(a, bus, table[i]);
}

// 标准 3/Y 接线：CAN1=车身、CAN2=底盘、CAN3=扩展。
static void feedStandardWiring(VehicleDetectAccum &a, bool withRadar) {
  feedTable(a, 0, VEHICLE_DETECT_BODY_MARKERS, VEHICLE_DETECT_BODY_MARKER_COUNT);
  feedTable(a, 2, VEHICLE_DETECT_PARTY_MARKERS, VEHICLE_DETECT_PARTY_MARKER_COUNT);
  if (withRadar) {
    feedTable(a, 1, VEHICLE_DETECT_CHASSIS_MARKERS, VEHICLE_DETECT_CHASSIS_MARKER_COUNT);
  } else {
    // 新平台没有雷达 USS：底盘标记里去掉 0x22E / 0x32E / 0x33E。
    static const uint16_t chassisNoRadar[] = {0x24E, 0x410, 0x413, 0x415, 0x425, 0x3CB,
                                               0x3CA, 0x3FC, 0x39E, 0x30E, 0x259, 0x26E,
                                               0x4FE, 0x505, 0x131, 0x141, 0x1C6, 0x2F8};
    feedTable(a, 1, chassisNoRadar, (uint8_t)(sizeof(chassisNoRadar) / sizeof(chassisNoRadar[0])));
  }
}

int main() {
  // ── 1) 老平台（V12 雷达）标准接线 → B 类（老款 3/Y）──────────────────
  {
    VehicleDetectAccum a{};
    feedStandardWiring(a, true);
    vehicleDetectAccumObserve(a, 0, 0x229);   // V12 档位模板
    vehicleDetectAccumObserve(a, 0, 0x39B);   // 网关翻译 DAS_status
    vehicleDetectAccumObserve(a, 1, 0x20E);   // 前雷达
    vehicleDetectAccumObserve(a, 1, 0x389);   // USS
    VehicleDetectScores s{};
    vehicleDetectAccumScores(a, s);
    const VehicleDetectVerdict v = vehicleDetectClassifyPure(s);
    CHECK(v.cls == VEHICLE_DETECT_CLASS_STANDARD_LEGACY);
    CHECK(v.generation == VEHICLE_DETECT_GENERATION_LEGACY);
    CHECK(v.role[0] == VEHICLE_DETECT_ROLE_BODY);
    CHECK(v.role[1] == VEHICLE_DETECT_ROLE_CHASSIS);
    CHECK(v.role[2] == VEHICLE_DETECT_ROLE_PARTY);
    CHECK(v.wiringStandard == 1);
    CHECK(v.profile == 3);          // Model Y Legacy（与 Model 3 Legacy 行为一致）
    CHECK(v.turn == 1);             // 老平台：有拨杆
    CHECK(v.determined == 1);
    CHECK(v.confidence == 100);
    // 只喂了 60 帧标记，达不到自动套用的帧数门槛 —— 结论对，但先不自动写 NVS。
    CHECK(!vehicleDetectAutoEligiblePure(v, a.totalFrames));
    CHECK(vehicleDetectAutoEligiblePure(v, VEHICLE_DETECT_MIN_FRAMES));
  }

  // ── 2) 新平台（V13/V14）标准接线 → C 类（焕新 3/Y）────────────────────
  {
    VehicleDetectAccum a{};
    feedStandardWiring(a, false);
    vehicleDetectAccumObserve(a, 0, 0x678);   // V13 档位模板
    vehicleDetectAccumObserve(a, 2, 0x255);   // gear suggestion
    vehicleDetectAccumObserve(a, 2, 0x12B);   // 扭矩方向
    vehicleDetectAccumObserve(a, 1, 0x2BA);   // 前雷达/摄像头
    VehicleDetectScores s{};
    vehicleDetectAccumScores(a, s);
    const VehicleDetectVerdict v = vehicleDetectClassifyPure(s);
    CHECK(v.cls == VEHICLE_DETECT_CLASS_STANDARD_NEW);
    CHECK(v.generation == VEHICLE_DETECT_GENERATION_V13);
    CHECK(v.role[0] == VEHICLE_DETECT_ROLE_BODY);
    CHECK(v.role[1] == VEHICLE_DETECT_ROLE_CHASSIS);
    CHECK(v.role[2] == VEHICLE_DETECT_ROLE_PARTY);
    CHECK(v.profile == 4);          // Model 3 Highland（与 Model Y Juniper 行为一致）
    CHECK(v.turn == 2);             // 焕新平台：无拨杆
    CHECK(v.determined == 1);
    CHECK(v.confidence == 100);
  }

  // ── 3) 老/新平台证据同时出现 → 不判定（宁可让用户手选）──────────────
  {
    VehicleDetectAccum a{};
    feedStandardWiring(a, true);
    vehicleDetectAccumObserve(a, 0, 0x229);
    vehicleDetectAccumObserve(a, 0, 0x39B);
    vehicleDetectAccumObserve(a, 0, 0x678);
    vehicleDetectAccumObserve(a, 2, 0x255);
    VehicleDetectScores s{};
    vehicleDetectAccumScores(a, s);
    const VehicleDetectVerdict v = vehicleDetectClassifyPure(s);
    CHECK(v.generation == VEHICLE_DETECT_GENERATION_UNKNOWN);
    CHECK(v.cls == VEHICLE_DETECT_CLASS_NONE);
    CHECK(v.determined == 0);
    CHECK(!vehicleDetectAutoEligiblePure(v, a.totalFrames));
  }

  // ── 4) 接线不是标准 3/Y（扩展线接到 CAN1）→ 不判定 ──────────────────
  {
    VehicleDetectAccum a{};
    feedTable(a, 0, VEHICLE_DETECT_PARTY_MARKERS, VEHICLE_DETECT_PARTY_MARKER_COUNT);
    feedTable(a, 1, VEHICLE_DETECT_CHASSIS_MARKERS, VEHICLE_DETECT_CHASSIS_MARKER_COUNT);
    feedTable(a, 2, VEHICLE_DETECT_BODY_MARKERS, VEHICLE_DETECT_BODY_MARKER_COUNT);
    vehicleDetectAccumObserve(a, 0, 0x229);
    vehicleDetectAccumObserve(a, 0, 0x39B);
    VehicleDetectScores s{};
    vehicleDetectAccumScores(a, s);
    const VehicleDetectVerdict v = vehicleDetectClassifyPure(s);
    CHECK(v.role[0] == VEHICLE_DETECT_ROLE_PARTY);
    CHECK(v.role[2] == VEHICLE_DETECT_ROLE_BODY);
    CHECK(v.wiringStandard == 0);
    CHECK(v.cls == VEHICLE_DETECT_CLASS_NONE);
  }

  // ── 5) 角色证据太少（只有 2 种）→ 不判定 ─────────────────────────────
  {
    VehicleDetectAccum a{};
    vehicleDetectAccumObserve(a, 0, 0x212);
    vehicleDetectAccumObserve(a, 0, 0x300);
    VehicleDetectScores s{};
    vehicleDetectAccumScores(a, s);
    const VehicleDetectVerdict v = vehicleDetectClassifyPure(s);
    CHECK(v.role[0] == VEHICLE_DETECT_ROLE_UNKNOWN);
    CHECK(v.cls == VEHICLE_DETECT_CLASS_NONE);
  }

  // ── 6) 同一条线上两种角色证据打平 → 不判定（margin 规则）────────────
  {
    VehicleDetectAccum a{};
    vehicleDetectAccumObserve(a, 0, 0x212);
    vehicleDetectAccumObserve(a, 0, 0x300);
    vehicleDetectAccumObserve(a, 0, 0x2F2);
    vehicleDetectAccumObserve(a, 0, 0x24E);
    vehicleDetectAccumObserve(a, 0, 0x410);
    vehicleDetectAccumObserve(a, 0, 0x413);
    VehicleDetectScores s{};
    vehicleDetectAccumScores(a, s);
    const VehicleDetectVerdict v = vehicleDetectClassifyPure(s);
    CHECK(v.role[0] == VEHICLE_DETECT_ROLE_UNKNOWN);
    CHECK(v.cls == VEHICLE_DETECT_CLASS_NONE);
  }

  // ── 7) 帧数不够时不允许自动套用 ─────────────────────────────────────
  {
    VehicleDetectAccum a{};
    feedStandardWiring(a, true);
    vehicleDetectAccumObserve(a, 0, 0x229);
    vehicleDetectAccumObserve(a, 0, 0x39B);
    VehicleDetectScores s{};
    vehicleDetectAccumScores(a, s);
    const VehicleDetectVerdict v = vehicleDetectClassifyPure(s);
    CHECK(v.determined == 1);
    CHECK(!vehicleDetectAutoEligiblePure(v, a.totalFrames));       // 帧数远小于门槛
    CHECK(vehicleDetectAutoEligiblePure(v, VEHICLE_DETECT_MIN_FRAMES));
  }

  // ── 8) 只接了一路（CAN2 没接）也算标准接线 ──────────────────────────
  {
    VehicleDetectAccum a{};
    feedTable(a, 0, VEHICLE_DETECT_BODY_MARKERS, VEHICLE_DETECT_BODY_MARKER_COUNT);
    feedTable(a, 2, VEHICLE_DETECT_PARTY_MARKERS, VEHICLE_DETECT_PARTY_MARKER_COUNT);
    vehicleDetectAccumObserve(a, 0, 0x229);
    vehicleDetectAccumObserve(a, 0, 0x39B);
    VehicleDetectScores s{};
    vehicleDetectAccumScores(a, s);
    const VehicleDetectVerdict v = vehicleDetectClassifyPure(s);
    CHECK(v.role[1] == VEHICLE_DETECT_ROLE_UNKNOWN);
    CHECK(v.wiringStandard == 1);
    CHECK(v.cls == VEHICLE_DETECT_CLASS_STANDARD_LEGACY);
    CHECK(v.confidence == 90);   // 35 接线 + 35 代际 + 20（两条线认出来）
  }

  // ── 9) 转向证据只作佐证，不改变判定 ─────────────────────────────────
  {
    VehicleDetectAccum a{};
    feedStandardWiring(a, true);
    vehicleDetectAccumObserve(a, 0, 0x229);
    vehicleDetectAccumObserve(a, 0, 0x39B);
    vehicleDetectAccumObserve(a, 0, VEHICLE_DETECT_STALK_EVIDENCE_ID);
    vehicleDetectAccumObserve(a, 1, VEHICLE_DETECT_VC_SWITCH_EVIDENCE_ID);
    VehicleDetectScores s{};
    vehicleDetectAccumScores(a, s);
    const VehicleDetectVerdict v = vehicleDetectClassifyPure(s);
    CHECK(a.stalkSeen == 1);
    CHECK(a.vcSwitchSeen == 1);
    CHECK(v.turn == 1);          // 仍然按平台代际给结论
  }

  // ── 10) 非法总线号不污染统计 ───────────────────────────────────────
  {
    VehicleDetectAccum a{};
    vehicleDetectAccumObserve(a, 3, 0x212);
    vehicleDetectAccumObserve(a, 9, 0x300);
    CHECK(a.totalFrames == 0);
    CHECK(a.bodyMask[0] == 0);
  }

  std::printf("vehicle detect checks=%d failures=%d\n", checks, failures);
  return failures == 0 ? 0 : 1;
}
