#pragma once
#include <Arduino.h>
#include <Preferences.h>

#include "vehicle_detect_pure.h"

// ─────────────────────────────────────────────────────────────────────────
// 车型自动识别 · 板上观察器（移植自 P4-CAN Universal vehicle_detect.h，适配 2 路 CAN）
//
// 槽位沿用 P4 的约定：slot 0 = BODY / slot 1 = CHASSIS / slot 2 = PARTY；
// 本板的物理 CAN A / CAN B 按当前拓扑的角色映射到槽位（见 vehicleDetectSlotForPhysBus）。
// 只被动收帧记 ID 指纹，不向车发任何帧。
// 注意：本固件在车型未配置（setup mode）时不启动 CAN 任务，所以识别器在
// 已配置车型并运行起来后才有帧可采。
// ─────────────────────────────────────────────────────────────────────────

static portMUX_TYPE vehicleDetectMux = portMUX_INITIALIZER_UNLOCKED;

struct VehicleDetectRuntime {
  VehicleDetectAccum accum;
  uint32_t firstFrameMs = 0;
  uint32_t lastFrameMs = 0;
  bool started = false;
};

static VehicleDetectRuntime vehicleDetectRuntime{};

// 物理 CAN → 槽位（1 = CAN A / MCP2515，2 = CAN B / TWAI）。
static inline uint8_t vehicleDetectSlotForPhysBus(uint8_t physBus) {
  if (vehicleProfileTopologyValid(activeVehicleProfile, activeVehicleTopology)) {
    const VehicleBusRole role = physBus == 1u
        ? vehicleProfileCanARole(activeVehicleProfile, activeVehicleTopology)
        : vehicleProfileCanBRole(activeVehicleProfile, activeVehicleTopology);
    if (role == VEHICLE_ROLE_BODY) return 0u;
    if (role == VEHICLE_ROLE_CHASSIS) return 1u;
    if (role == VEHICLE_ROLE_PARTY) return 2u;
    return 3u;  // 未知角色：不参与指纹
  }
  // 没有有效车型配置时按标准双路接线假设：CAN A = BODY，CAN B = CHASSIS。
  return physBus == 1u ? 0u : 1u;
}

// 当前拓扑是否真的带 PARTY 槽（带则分类器要求 party 槽角色匹配）。
static inline bool vehicleDetectPartySlotPresent() {
  if (!vehicleProfileTopologyValid(activeVehicleProfile, activeVehicleTopology)) return false;
  return vehicleProfileCanARole(activeVehicleProfile, activeVehicleTopology) == VEHICLE_ROLE_PARTY ||
         vehicleProfileCanBRole(activeVehicleProfile, activeVehicleTopology) == VEHICLE_ROLE_PARTY;
}

// 采样窗口：重新识别时清空计数重新计。
static inline void vehicleDetectReset() {
  portENTER_CRITICAL(&vehicleDetectMux);
  vehicleDetectRuntime.accum = VehicleDetectAccum{};
  vehicleDetectRuntime.firstFrameMs = 0;
  vehicleDetectRuntime.lastFrameMs = 0;
  vehicleDetectRuntime.started = false;
  portEXIT_CRITICAL(&vehicleDetectMux);
}

// 收帧观察：只记 ID 指纹，热路径上只有一次 switch。
static inline void vehicleDetectObserve(uint8_t slot, uint16_t id, uint32_t nowMs) {
  if (slot >= 3u) return;
  portENTER_CRITICAL(&vehicleDetectMux);
  if (!vehicleDetectRuntime.started) {
    vehicleDetectRuntime.started = true;
    vehicleDetectRuntime.firstFrameMs = nowMs;
  }
  vehicleDetectRuntime.lastFrameMs = nowMs;
  vehicleDetectAccumObserve(vehicleDetectRuntime.accum, slot, id);
  portEXIT_CRITICAL(&vehicleDetectMux);
}

struct VehicleDetectSnapshot {
  VehicleDetectVerdict verdict{};
  VehicleDetectScores scores{};
  VehicleDetectAccum accum{};
  uint32_t totalFrames = 0;
  uint32_t elapsedMs = 0;
  bool started = false;
};

static inline VehicleDetectSnapshot vehicleDetectSnapshot(uint32_t nowMs) {
  VehicleDetectSnapshot snap{};
  portENTER_CRITICAL(&vehicleDetectMux);
  snap.accum = vehicleDetectRuntime.accum;
  snap.started = vehicleDetectRuntime.started;
  if (vehicleDetectRuntime.started && nowMs >= vehicleDetectRuntime.firstFrameMs)
    snap.elapsedMs = nowMs - vehicleDetectRuntime.firstFrameMs;
  portEXIT_CRITICAL(&vehicleDetectMux);
  vehicleDetectAccumScores(snap.accum, snap.scores);
  snap.totalFrames = snap.scores.totalFrames;
  snap.verdict = vehicleDetectClassifyPure(snap.scores, vehicleDetectPartySlotPresent());
  return snap;
}

// ── NVS：记下「这次车型是自动识别出来的」 ──────────────────────────────
static constexpr const char *VEHICLE_DETECT_NVS_NAMESPACE = "v3profile";
static constexpr const char *VEHICLE_DETECT_NVS_AUTO_KEY = "autoDet";

static inline bool vehicleDetectSaveAutoFlag(bool value) {
  Preferences p;
  if (!p.begin(VEHICLE_DETECT_NVS_NAMESPACE, false)) return false;
  const bool ok = p.putBool(VEHICLE_DETECT_NVS_AUTO_KEY, value) > 0;
  p.end();
  return ok;
}

static inline bool vehicleDetectReadAutoFlag() {
  Preferences p;
  if (!p.begin(VEHICLE_DETECT_NVS_NAMESPACE, true)) return false;
  const bool value = p.getBool(VEHICLE_DETECT_NVS_AUTO_KEY, false);
  p.end();
  return value;
}

static bool vehicleDetectAutoFlagCache = false;
static bool vehicleDetectAutoFlagLoaded = false;

static inline bool vehicleDetectAutoFlag() {
  if (!vehicleDetectAutoFlagLoaded) {
    vehicleDetectAutoFlagCache = vehicleDetectReadAutoFlag();
    vehicleDetectAutoFlagLoaded = true;
  }
  return vehicleDetectAutoFlagCache;
}

static inline void vehicleDetectSetAutoFlag(bool value) {
  vehicleDetectAutoFlagCache = value;
  vehicleDetectAutoFlagLoaded = true;
}
