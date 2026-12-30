#pragma once
#include <stdint.h>
#include <stddef.h>

// ─────────────────────────────────────────────────────────────
// 车辆电源状态机（纯逻辑，无 Arduino/RTOS 依赖，主机端可离线测试）
//
// 依据报文：0x2E1 VCFRONT_status（工程自带 capture/ref/Model3CAN.dbc，
//   BO_ 737 ID2E1VCFRONT_status: 8 VehicleBus）
//   data[0] & 0x07 == 1  → VCFRONT_statusIndex = 1（mux1 页）
//   data[1] & 0x1F       → VCFRONT_vehicleStatusDBG
// 值表（VAL_ 737 VCFRONT_vehicleStatusDBG，来自公共参考 DBC，实车未验证）：
//   0 INIT                1 LOW_POWER_STANDBY   2 SILENT_WAKE
//   3 BATTERY_POST_WAKE   4 SYSTEM_CHECKS       5 SLEEP_SHUTDOWN
//   6 SLEEP_STANDBY       7 LV_SHUTDOWN         8 LV_AWAKE
//   9 HV_UP_STANDBY       10 ACCESSORY          11 ACCESSORY_PLUS
//   12 CONDITIONING       13 DRIVE              14 CRASH
//   15 OTA                16 TURN_ON_RAILS      17 RESET
// 视频参考里出现的 06 休眠待机 / 07 低压关闭 / 08 低压已唤醒 与此表一致。
// 注意：DBG 字段定义与其它车型/固件版本的兼容性未实车验证；一旦报文缺失或
// 值不在表内，状态机只会停留在受限状态（UNKNOWN/FAULT，禁止额外发送）。
//
// 安全原则：
//   * 只有 ACTIVE 允许额外发送（vehiclePowerIsSendPermittedPure）。
//   * 冷启动默认 UNKNOWN/INITIALIZING，没有明确且经确认的 AWAKE 不开放发送。
//   * 收到普通 CAN 报文 ≠ 车辆唤醒；只有 0x2E1 mux1 的有效电源分类才参与切换。
//   * 休眠期间保持被动监听，不因零星/持续配置报文恢复发送。
// ─────────────────────────────────────────────────────────────

static constexpr uint32_t VEH_PWR_2E1_ID = 0x2E1u;

// 连续确认所需帧数 / 窗口 / 去重（同一次广播在双路各被看到一帧不能算两帧）
static constexpr uint8_t  VEH_PWR_WAKE_CONFIRM_FRAMES = 2u;
static constexpr uint32_t VEH_PWR_WAKE_CONFIRM_WINDOW_MS = 8000u;
static constexpr uint8_t  VEH_PWR_SLEEP_CONFIRM_FRAMES = 2u;
static constexpr uint32_t VEH_PWR_CONFIRM_MAX_GAP_MS = 8000u;
static constexpr uint32_t VEH_PWR_CONFIRM_DEDUPE_MS = 20u;
// 进入准备休眠后留给业务层收尾的时间，随后落 SLEEPING
static constexpr uint32_t VEH_PWR_PREPARE_TO_SLEEP_MS = 1500u;
// ACTIVE 下电源状态页 10 s 没更新 → 安全受限（FAULT STATUS_STALE）
static constexpr uint32_t VEH_PWR_STATUS_STALE_MS = 10000u;
// 三路总线 5 s 无任何帧 → 进入休眠准备（BUS_SILENT）
static constexpr uint32_t VEH_PWR_BUS_SILENT_MS = 5000u;
// 唤醒被取消后的防抖保持时间，避免状态抖动造成频繁切换
static constexpr uint32_t VEH_PWR_WAKE_RETRY_HOLD_MS = 1000u;

enum VehiclePowerState : uint8_t {
  VEH_POWER_UNKNOWN = 0,
  VEH_POWER_INITIALIZING = 1,
  VEH_POWER_ACTIVE = 2,
  VEH_POWER_PREPARING_SLEEP = 3,
  VEH_POWER_SLEEPING = 4,
  VEH_POWER_WAKING = 5,
  VEH_POWER_FAULT = 6,
};

enum VehiclePowerClass : uint8_t {
  VEH_POWER_CLS_NONE = 0,
  VEH_POWER_CLS_SLEEP = 1,
  VEH_POWER_CLS_AWAKE = 2,
  VEH_POWER_CLS_NEUTRAL = 3,
  VEH_POWER_CLS_INVALID = 4,
};

enum VehiclePowerFaultReason : uint8_t {
  VEH_POWER_FAULT_NONE = 0,
  VEH_POWER_FAULT_ABNORMAL_RESET = 1,
  VEH_POWER_FAULT_INVALID_STATUS = 2,
  VEH_POWER_FAULT_STATUS_STALE = 3,
  VEH_POWER_FAULT_CAN_UNHEALTHY = 4,
};

enum VehiclePowerTransitionReason : uint8_t {
  VEH_POWER_TR_NONE = 0,
  VEH_POWER_TR_INIT = 1,
  VEH_POWER_TR_INIT_DONE = 2,
  VEH_POWER_TR_AWAKE_OBSERVED = 3,
  VEH_POWER_TR_AWAKE_CONFIRMED = 4,
  VEH_POWER_TR_SLEEP_CONFIRMED = 5,
  VEH_POWER_TR_PREPARE_DONE = 6,
  VEH_POWER_TR_BUS_SILENT = 7,
  VEH_POWER_TR_WAKE_CANCELLED = 8,
  VEH_POWER_TR_WAKE_TIMEOUT = 9,
  VEH_POWER_TR_STATUS_STALE = 10,
  VEH_POWER_TR_CAN_UNHEALTHY = 11,
  VEH_POWER_TR_INVALID_STATUS = 12,
  VEH_POWER_TR_ABNORMAL_RESET = 13,
};

struct VehiclePowerSample {
  bool statusPage;   // 0x2E1 且 statusIndex=1（mux1）
  bool malformed;    // DLC/指针异常：不得越界、不得据此切换
  uint8_t mux;       // data[0] & 0x07
  uint8_t raw;       // data[1] & 0x1F
  uint8_t cls;       // VehiclePowerClass
};

// 时间比较全部使用无符号差值，millis 回绕时仍然正确（T18）。
static inline uint32_t vpNormTime(uint32_t ms) { return ms ? ms : 1u; }
static inline bool vpBeforeDeadline(uint32_t now, uint32_t deadline) {
  return deadline != 0u && (int32_t)(now - deadline) < 0;
}

struct VehiclePowerFsm {
  uint8_t state;
  uint8_t prevState;
  uint8_t lastReason;        // VehiclePowerTransitionReason
  uint8_t lastFaultReason;   // VehiclePowerFaultReason
  uint8_t lastClass;
  uint8_t lastRaw;
  uint8_t wakeFromState;     // WAKING 取消/超时后回到的状态
  uint8_t confirmClass;      // 连续确认中的类别
  uint8_t confirmCount;
  uint8_t wakeFrames;
  uint8_t invalidSamples;
  uint8_t reserved0;
  bool initDone;
  bool everValidStatus;
  bool reserved1;
  bool reserved2;
  uint32_t stateEnterMs;
  uint32_t lastTransitionMs;
  uint32_t lastValidMs;
  uint32_t firstValidMs;
  uint32_t confirmFirstMs;
  uint32_t confirmLastMs;
  uint32_t wakeStartMs;
  uint32_t wakeLastFrameMs;
  uint32_t wakeRetryAfterMs;
  uint32_t lastAwakeSeenMs;
  uint32_t lastSleepSeenMs;
  uint32_t wakeConfirmMs;
  uint32_t sleepEnterMs;
  uint32_t transitionCount;
  uint32_t wakeAttempts;
  uint32_t wakeConfirms;
  uint32_t wakeCancels;
  uint32_t faultCount;
  uint32_t sleepTransitions;
  uint32_t activeEntrySeq;
  uint32_t sampleCount;
  uint32_t ignoredFrames;
};

static inline uint8_t vehiclePowerClassifyRawPure(uint8_t raw) {
  switch (raw) {
    case 1u: case 5u: case 6u: case 7u:
      return VEH_POWER_CLS_SLEEP;
    case 2u: case 3u: case 4u: case 8u: case 9u: case 10u: case 11u:
    case 12u: case 13u: case 14u: case 15u: case 16u:
      return VEH_POWER_CLS_AWAKE;
    case 0u: case 17u:
      return VEH_POWER_CLS_NEUTRAL;
    default:
      return VEH_POWER_CLS_INVALID;
  }
}

// 只有标准帧 0x2E1 参与电源状态判断（设备自己发的 0x331/0x399/0x3FD 等不会被误判）。
static inline bool vehiclePowerIsStatusFramePure(uint32_t canId, bool extended,
                                                 bool rtr) {
  return !extended && !rtr && canId == VEH_PWR_2E1_ID;
}

// 解码 0x2E1。DLC 不是 8 / 指针为空 → malformed，调用方必须忽略且不得越界读数据（T12）。
static inline VehiclePowerSample vehiclePowerDecode2e1Pure(const uint8_t *data,
                                                           uint8_t dlc) {
  VehiclePowerSample s = {};
  s.cls = VEH_POWER_CLS_NONE;
  if (!data || dlc != 8u) {
    s.malformed = true;
    return s;
  }
  s.mux = (uint8_t)(data[0] & 0x07u);
  if (s.mux != 1u) return s;  // 非 mux1 页：不含 vehicleStatusDBG，忽略
  s.statusPage = true;
  s.raw = (uint8_t)(data[1] & 0x1Fu);
  s.cls = vehiclePowerClassifyRawPure(s.raw);
  return s;
}

static inline void vpResetConfirm(VehiclePowerFsm &f) {
  f.confirmClass = VEH_POWER_CLS_NONE;
  f.confirmCount = 0u;
  f.confirmFirstMs = 0u;
  f.confirmLastMs = 0u;
}

static inline void vpEnter(VehiclePowerFsm &f, uint8_t next, uint32_t now,
                           uint8_t reason) {
  if (f.state == next) return;
  f.prevState = f.state;
  f.state = next;
  f.stateEnterMs = vpNormTime(now);
  f.lastTransitionMs = vpNormTime(now);
  f.lastReason = reason;
  f.transitionCount++;
  if (next == VEH_POWER_ACTIVE) {
    f.activeEntrySeq++;
    f.lastFaultReason = VEH_POWER_FAULT_NONE;
  }
  if (next == VEH_POWER_SLEEPING) {
    f.sleepTransitions++;
    f.sleepEnterMs = vpNormTime(now);
  }
  if (next == VEH_POWER_FAULT) f.faultCount++;
  // 任何状态切换都清空连续确认计数，避免旧计数跨状态沿用（T15/T22）。
  vpResetConfirm(f);
}

// 启动初始化：正常复位进入 INITIALIZING；异常复位（看门狗/掉电/软复位等）直接 FAULT，
// 不默认恢复发送。休眠期间重启也走同一路径（T14）。
static inline void vehiclePowerInitPure(VehiclePowerFsm &f, uint32_t now,
                                        bool abnormalReset) {
  f = VehiclePowerFsm{};
  const uint32_t t = vpNormTime(now);
  f.stateEnterMs = t;
  f.lastTransitionMs = t;
  f.transitionCount = 1u;
  if (abnormalReset) {
    f.state = VEH_POWER_FAULT;
    f.prevState = VEH_POWER_UNKNOWN;
    f.lastReason = VEH_POWER_TR_ABNORMAL_RESET;
    f.lastFaultReason = VEH_POWER_FAULT_ABNORMAL_RESET;
    f.faultCount = 1u;
  } else {
    f.state = VEH_POWER_INITIALIZING;
    f.prevState = VEH_POWER_UNKNOWN;
    f.lastReason = VEH_POWER_TR_INIT;
  }
}

// 初始化完成（NVS/配置/CAN 任务就绪后由监督任务调用一次）。
// 只把 INITIALIZING 落到 UNKNOWN；异常复位保持 FAULT，等待真实 AWAKE 帧。
static inline void vehiclePowerOnInitDonePure(VehiclePowerFsm &f, uint32_t now) {
  if (f.initDone) return;
  f.initDone = true;
  if (f.state == VEH_POWER_INITIALIZING)
    vpEnter(f, VEH_POWER_UNKNOWN, now, VEH_POWER_TR_INIT_DONE);
}

static inline uint8_t vpAdvanceConfirm(VehiclePowerFsm &f, uint8_t cls, uint32_t now) {
  const uint32_t t = vpNormTime(now);
  if (f.confirmClass != cls) {
    f.confirmClass = cls;
    f.confirmCount = 1u;
    f.confirmFirstMs = t;
    f.confirmLastMs = t;
    return f.confirmCount;
  }
  if (f.confirmCount != 0u &&
      (uint32_t)(t - f.confirmLastMs) < VEH_PWR_CONFIRM_DEDUPE_MS) {
    return f.confirmCount;  // 同一次广播的重复/双路副本：不重复计数
  }
  if (f.confirmCount == 0u ||
      (uint32_t)(t - f.confirmFirstMs) > VEH_PWR_CONFIRM_MAX_GAP_MS) {
    f.confirmCount = 1u;
    f.confirmFirstMs = t;
  } else if (f.confirmCount < 255u) {
    f.confirmCount++;
  }
  f.confirmLastMs = t;
  return f.confirmCount;
}

static inline uint8_t vpWakeFallbackState(const VehiclePowerFsm &f) {
  if (f.wakeFromState == VEH_POWER_FAULT) return VEH_POWER_FAULT;
  if (f.wakeFromState == VEH_POWER_SLEEPING) return VEH_POWER_SLEEPING;
  if (f.wakeFromState == VEH_POWER_PREPARING_SLEEP) return VEH_POWER_PREPARING_SLEEP;
  return VEH_POWER_UNKNOWN;
}

// 处理一帧已识别为 0x2E1 的电源样本。所有时间参数均为 millis() 口径。
static inline void vehiclePowerOnSamplePure(VehiclePowerFsm &f, uint32_t now,
                                            const VehiclePowerSample &s) {
  const uint32_t t = vpNormTime(now);
  f.sampleCount++;
  if (s.malformed || !s.statusPage) {
    f.ignoredFrames++;
    return;  // T12：DLC 异常 / 非 mux1 页不参与切换
  }
  if (f.state == VEH_POWER_INITIALIZING) {
    f.ignoredFrames++;
    return;  // T02：初始化期间收到任何报文都不直接进入活动状态
  }
  f.everValidStatus = true;
  if (f.firstValidMs == 0u) f.firstValidMs = t;
  f.lastValidMs = t;
  f.lastRaw = s.raw;
  f.lastClass = s.cls;

  if (s.cls == VEH_POWER_CLS_INVALID) {
    // T11：电源状态值异常 → 立即进入受限状态，撤销发送权限。
    f.invalidSamples++;
    if (f.state != VEH_POWER_FAULT) {
      f.lastFaultReason = VEH_POWER_FAULT_INVALID_STATUS;
      vpEnter(f, VEH_POWER_FAULT, t, VEH_POWER_TR_INVALID_STATUS);
    }
    return;
  }
  if (s.cls == VEH_POWER_CLS_NEUTRAL) {
    // INIT(0)/RESET(17) 是过渡值：既不算醒也不算睡，清掉半截确认。
    vpResetConfirm(f);
    return;
  }

  if (s.cls == VEH_POWER_CLS_AWAKE) {
    f.lastAwakeSeenMs = t;
    if (f.state == VEH_POWER_WAKING) {
      if (f.wakeFrames != 0u &&
          (uint32_t)(t - f.wakeLastFrameMs) < VEH_PWR_CONFIRM_DEDUPE_MS) return;
      if ((uint32_t)(t - f.wakeStartMs) >= VEH_PWR_WAKE_CONFIRM_WINDOW_MS) {
        // 窗口内没等到第二帧：重新开始一轮（超时回退由 tick 判定）
        f.wakeStartMs = t;
        f.wakeLastFrameMs = t;
        f.wakeFrames = 1u;
        f.wakeAttempts++;
        return;
      }
      if (f.wakeFrames < 255u) f.wakeFrames++;
      f.wakeLastFrameMs = t;
      if (f.wakeFrames >= VEH_PWR_WAKE_CONFIRM_FRAMES) {
        f.wakeConfirms++;
        f.wakeConfirmMs = t;
        f.wakeFrames = 0u;
        vpEnter(f, VEH_POWER_ACTIVE, t, VEH_POWER_TR_AWAKE_CONFIRMED);
      }
      return;
    }
    if (f.state == VEH_POWER_ACTIVE) {
      // 已处于活动状态：AWAKE 也刷新连续确认类别，使 SLEEP/AWAKE 交替无法拼成
      // 两帧「连续 SLEEP」误触发休眠准备（T15）。
      (void)vpAdvanceConfirm(f, VEH_POWER_CLS_AWAKE, t);
      return;
    }
    if (f.state == VEH_POWER_PREPARING_SLEEP) {
      // 休眠准备期间持续清醒：取消休眠并恢复活动（发送权限重新打开）。
      if (vpAdvanceConfirm(f, VEH_POWER_CLS_AWAKE, t) >= VEH_PWR_WAKE_CONFIRM_FRAMES) {
        f.wakeConfirms++;
        f.wakeConfirmMs = t;
        vpEnter(f, VEH_POWER_ACTIVE, t, VEH_POWER_TR_WAKE_CANCELLED);
      }
      return;
    }
    // UNKNOWN / SLEEPING / FAULT：首个有效 AWAKE → 进入唤醒确认（WAKING）。
    // 取消唤醒后的防抖保持期内忽略 AWAKE 起跳（T15）。
    if (vpBeforeDeadline(t, f.wakeRetryAfterMs)) return;
    f.wakeFromState = f.state;
    f.wakeStartMs = t;
    f.wakeLastFrameMs = t;
    f.wakeFrames = 1u;
    f.wakeAttempts++;
    vpEnter(f, VEH_POWER_WAKING, t, VEH_POWER_TR_AWAKE_OBSERVED);
    return;
  }

  if (s.cls == VEH_POWER_CLS_SLEEP) {
    f.lastSleepSeenMs = t;
    if (f.state == VEH_POWER_ACTIVE) {
      // ACTIVE 下连续 2 帧明确 SLEEP → 准备休眠（先撤发送权限，再收尾清队列）。
      if (vpAdvanceConfirm(f, VEH_POWER_CLS_SLEEP, t) >= VEH_PWR_SLEEP_CONFIRM_FRAMES) {
        vpEnter(f, VEH_POWER_PREPARING_SLEEP, t, VEH_POWER_TR_SLEEP_CONFIRMED);
      }
      return;
    }
    if (f.state == VEH_POWER_WAKING) {
      // 唤醒确认期间又见休眠：取消唤醒并短时防抖，防止 06/08 抖动导致频繁切换。
      f.wakeCancels++;
      f.wakeFrames = 0u;
      f.wakeRetryAfterMs = t + VEH_PWR_WAKE_RETRY_HOLD_MS;
      vpEnter(f, vpWakeFallbackState(f), t, VEH_POWER_TR_WAKE_CANCELLED);
      return;
    }
    // PREPARING_SLEEP / SLEEPING / UNKNOWN / FAULT：维持受限状态
    vpResetConfirm(f);
    return;
  }
}

// 周期检查（监督任务每 100 ms 调用；纯逻辑可随时用虚拟时间调用）。
static inline void vehiclePowerTickPure(VehiclePowerFsm &f, uint32_t now,
                                        bool canHealthy, bool busSilent) {
  const uint32_t t = vpNormTime(now);
  if (f.state == VEH_POWER_INITIALIZING) return;
  if (!canHealthy) {
    // T19：CAN 异常 → 安全受限；即使随后 CAN 恢复，也必须等真实 AWAKE 确认才开放发送。
    if (f.state != VEH_POWER_FAULT) {
      f.lastFaultReason = VEH_POWER_FAULT_CAN_UNHEALTHY;
      vpEnter(f, VEH_POWER_FAULT, t, VEH_POWER_TR_CAN_UNHEALTHY);
    }
    return;
  }
  switch (f.state) {
    case VEH_POWER_WAKING:
      if ((uint32_t)(t - f.wakeStartMs) >= VEH_PWR_WAKE_CONFIRM_WINDOW_MS) {
        // 唤醒窗口超时：回到原状态并防抖
        f.wakeCancels++;
        f.wakeFrames = 0u;
        f.wakeRetryAfterMs = t + VEH_PWR_WAKE_RETRY_HOLD_MS;
        vpEnter(f, vpWakeFallbackState(f), t, VEH_POWER_TR_WAKE_TIMEOUT);
      }
      break;
    case VEH_POWER_ACTIVE:
      if (f.everValidStatus && (uint32_t)(t - f.lastValidMs) > VEH_PWR_STATUS_STALE_MS) {
        // T13：电源报文丢失/失效 → 安全受限
        f.lastFaultReason = VEH_POWER_FAULT_STATUS_STALE;
        vpEnter(f, VEH_POWER_FAULT, t, VEH_POWER_TR_STATUS_STALE);
      } else if (busSilent) {
        // 总线整体静默：进入休眠准备，先停额外发送再落 SLEEPING（T08）。
        vpEnter(f, VEH_POWER_PREPARING_SLEEP, t, VEH_POWER_TR_BUS_SILENT);
      }
      break;
    case VEH_POWER_PREPARING_SLEEP:
      if ((uint32_t)(t - f.stateEnterMs) >= VEH_PWR_PREPARE_TO_SLEEP_MS) {
        vpEnter(f, VEH_POWER_SLEEPING, t, VEH_POWER_TR_PREPARE_DONE);
      }
      break;
    default:
      break;
  }
}

// 统一发送权限：只有 ACTIVE 允许额外发送。
static inline bool vehiclePowerIsSendPermittedPure(const VehiclePowerFsm &f) {
  return f.state == VEH_POWER_ACTIVE;
}

// 缓存（如 0x331 补丁载荷）只有在 ACTIVE 且缓存有效时才可用（T10）。
static inline bool vehiclePowerCacheUsablePure(const VehiclePowerFsm &f,
                                               bool cacheValid) {
  return cacheValid && f.state == VEH_POWER_ACTIVE;
}

static inline const char *vehiclePowerStateName(uint8_t state) {
  switch (state) {
    case VEH_POWER_UNKNOWN: return "UNKNOWN";
    case VEH_POWER_INITIALIZING: return "INITIALIZING";
    case VEH_POWER_ACTIVE: return "ACTIVE";
    case VEH_POWER_PREPARING_SLEEP: return "PREPARING_SLEEP";
    case VEH_POWER_SLEEPING: return "SLEEPING";
    case VEH_POWER_WAKING: return "WAKING";
    case VEH_POWER_FAULT: return "FAULT";
    default: return "INVALID";
  }
}

static inline const char *vehiclePowerClassCodeName(uint8_t cls) {
  switch (cls) {
    case VEH_POWER_CLS_SLEEP: return "sleep";
    case VEH_POWER_CLS_AWAKE: return "awake";
    case VEH_POWER_CLS_NEUTRAL: return "neutral";
    case VEH_POWER_CLS_INVALID: return "invalid";
    default: return "none";
  }
}

static inline const char *vehiclePowerFaultReasonName(uint8_t reason) {
  switch (reason) {
    case VEH_POWER_FAULT_ABNORMAL_RESET: return "ABNORMAL_RESET";
    case VEH_POWER_FAULT_INVALID_STATUS: return "INVALID_STATUS";
    case VEH_POWER_FAULT_STATUS_STALE: return "STATUS_STALE";
    case VEH_POWER_FAULT_CAN_UNHEALTHY: return "CAN_UNHEALTHY";
    default: return "NONE";
  }
}

static inline const char *vehiclePowerTransitionReasonName(uint8_t reason) {
  switch (reason) {
    case VEH_POWER_TR_INIT: return "INIT";
    case VEH_POWER_TR_INIT_DONE: return "INIT_DONE";
    case VEH_POWER_TR_AWAKE_OBSERVED: return "AWAKE_OBSERVED";
    case VEH_POWER_TR_AWAKE_CONFIRMED: return "AWAKE_CONFIRMED";
    case VEH_POWER_TR_SLEEP_CONFIRMED: return "SLEEP_CONFIRMED";
    case VEH_POWER_TR_PREPARE_DONE: return "PREPARE_DONE";
    case VEH_POWER_TR_BUS_SILENT: return "BUS_SILENT";
    case VEH_POWER_TR_WAKE_CANCELLED: return "WAKE_CANCELLED";
    case VEH_POWER_TR_WAKE_TIMEOUT: return "WAKE_TIMEOUT";
    case VEH_POWER_TR_STATUS_STALE: return "STATUS_STALE";
    case VEH_POWER_TR_CAN_UNHEALTHY: return "CAN_UNHEALTHY";
    case VEH_POWER_TR_INVALID_STATUS: return "INVALID_STATUS";
    case VEH_POWER_TR_ABNORMAL_RESET: return "ABNORMAL_RESET";
    default: return "NONE";
  }
}
