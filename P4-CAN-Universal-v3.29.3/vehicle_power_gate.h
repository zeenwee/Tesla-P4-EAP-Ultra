#pragma once
#include <stdint.h>
#include "vehicle_power_fsm_pure.h"

// ─────────────────────────────────────────────────────────────
// 车辆电源发送许可（设备侧唯一开关）
//
// 语义：收到报文 ≠ 车辆唤醒；保持供电 ≠ 持续通信。只有车辆电源状态机处于
// ACTIVE 时，底层 CAN 发送入口才允许把帧交给 TWAI。p4CanSendFrame/p4CanSendB
// 在最终入队点复查 vehiclePowerTxAllowedNow()，任何旧任务、定时器或缓存补发
// 都无法绕过该开关。
//
// 初始化默认 0（禁止发送），冷启动即便总线/定时器活动也不会主动发帧。
// ─────────────────────────────────────────────────────────────

static VehiclePowerFsm vehiclePowerFsm = {};
static volatile uint8_t vehiclePowerTxPermit = 0;
static volatile uint32_t vehiclePowerBlockedTxTotal = 0;
static volatile uint32_t vehiclePowerBlockedTxA = 0;
static volatile uint32_t vehiclePowerBlockedTxB = 0;
static volatile uint32_t vehiclePowerPermitClosedMs = 0;
static volatile uint32_t vehiclePowerPermitCloseCount = 0;
static volatile uint32_t vehiclePowerActiveEntryTotal = 0;

static inline bool vehiclePowerTxAllowedNow() {
  return __atomic_load_n(&vehiclePowerTxPermit, __ATOMIC_ACQUIRE) != 0;
}

// 发送许可关闭期间监督任务需要更积极的唤醒节拍（RX 入帧立即通知）。
static inline bool vehiclePowerWantsFastTick() {
  return !vehiclePowerTxAllowedNow();
}

// 供只读诊断（JSON/日志）读取当前状态；8 位对齐读写本身不会撕裂。
static inline uint8_t vehiclePowerStateNow() {
  return __atomic_load_n(&vehiclePowerFsm.state, __ATOMIC_ACQUIRE);
}

// 状态机发生切换后同步许可。先翻转许可，再更新计数：计数只做诊断，不参与判断。
static inline void vehiclePowerSyncPermit(uint32_t now) {
  const uint8_t want = vehiclePowerIsSendPermittedPure(vehiclePowerFsm) ? 1u : 0u;
  const uint8_t prev = __atomic_load_n(&vehiclePowerTxPermit, __ATOMIC_ACQUIRE);
  if (want == prev) return;
  __atomic_store_n(&vehiclePowerTxPermit, want, __ATOMIC_RELEASE);
  if (want == 0u) {
    vehiclePowerPermitClosedMs = now ? now : 1u;
    vehiclePowerPermitCloseCount++;
  } else {
    vehiclePowerActiveEntryTotal++;
  }
}

static inline void vehiclePowerNoteTxBlocked(bool busB) {
  __atomic_add_fetch(&vehiclePowerBlockedTxTotal, 1u, __ATOMIC_RELAXED);
  if (busB) __atomic_add_fetch(&vehiclePowerBlockedTxB, 1u, __ATOMIC_RELAXED);
  else __atomic_add_fetch(&vehiclePowerBlockedTxA, 1u, __ATOMIC_RELAXED);
}
