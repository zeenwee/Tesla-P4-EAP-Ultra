#pragma once
#include <Arduino.h>
#include <Preferences.h>

#include "vehicle_detect_pure.h"

// ─────────────────────────────────────────────────────────────────────────
// 车型自动识别 · 板上观察器
// 2026-12-22
//
// 关键约束：
//  1) 必须在 setup mode 下也运行 —— 换挡引擎在 setup mode 整个挂起
//     (automatic_shift/gear_shift_runtime.h:233)，vehicle_profile 未定时
//     can_runtime 的 BODY 分支也不进 (can_runtime.h:612)，所以识别器是
//     一条独立于 profile 的裸观察路径：只看 ID，不做任何 TX。
//  2) 只被动收帧，不向车发任何诊断请求。
//  3) 认不出就认不出：证据冲突或不足一律不给结论。
// ─────────────────────────────────────────────────────────────────────────

static portMUX_TYPE vehicleDetectMux = portMUX_INITIALIZER_UNLOCKED;

struct VehicleDetectRuntime {
  VehicleDetectAccum accum;
  uint32_t firstFrameMs = 0;
  uint32_t lastFrameMs = 0;
  bool started = false;
};

static VehicleDetectRuntime vehicleDetectRuntime{};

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
static inline void vehicleDetectObserve(uint8_t bus, uint16_t id, uint32_t nowMs) {
  if (bus >= 3) return;
  portENTER_CRITICAL(&vehicleDetectMux);
  if (!vehicleDetectRuntime.started) {
    vehicleDetectRuntime.started = true;
    vehicleDetectRuntime.firstFrameMs = nowMs;
  }
  vehicleDetectRuntime.lastFrameMs = nowMs;
  vehicleDetectAccumObserve(vehicleDetectRuntime.accum, bus, id);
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
  snap.verdict = vehicleDetectClassifyPure(snap.scores);
  return snap;
}

// ── NVS：记下「这次车型是自动识别出来的」 ──────────────────────────────
// 与车型配置同一个命名空间，只多一个 key，不动既有 key。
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

// 上次车型是不是「自动识别出来的」——只读一次，缓存住，避免每次状态轮询都碰 NVS。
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
