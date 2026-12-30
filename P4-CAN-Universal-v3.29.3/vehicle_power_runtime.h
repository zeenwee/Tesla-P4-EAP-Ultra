#pragma once
#include <stdint.h>
#include "vehicle_power_fsm_pure.h"
#include "vehicle_power_gate.h"

// ─────────────────────────────────────────────────────────────
// 车辆电源状态机运行时（ESP32 / Arduino 侧）
//
// 职责：
//   1) 三路 CAN 收到 0x2E1（标准帧）时解码 mux1 页并喂给纯逻辑状态机；
//   2) 状态切换后同步发送许可；离开 ACTIVE 时清空三路 TWAI TX 队列残留；
//   3) 由 CAN 监督任务定期 tick（电源报文超时 / 总线静默 / 唤醒超时 / CAN 异常）；
//   4) 状态切换写黑盒事件 + 串口日志；提供 /api/power/status JSON。
//
// 说明：
//   * RX 任务中只做常量时间的观察/计数，不写日志、不分配内存、不阻塞；
//     硬件队列清理使用非阻塞 try-lock，失败时由监督任务重试。
//   * 0x2E1 的 statusIndex/vehicleStatusDBG 位域来自工程自带参考 DBC
//     （capture/ref/Model3CAN.dbc），属于未实车验证的协议字段；无效/缺失时
//     状态机会停留在受限状态并禁止额外发送。
// ─────────────────────────────────────────────────────────────

// 状态机由 CAN RX 任务（core1，优先级高）与 CAN 监督任务（core0）并发访问；
// 所有 FSM 字段读改写都在这个极短的自旋锁临界区内完成（只做标量运算，不阻塞、
// 不分配内存、不调用黑盒/日志）。发送许可在临界区内同步翻转，发送侧用原子读。
static portMUX_TYPE vehiclePowerMux = portMUX_INITIALIZER_UNLOCKED;
static inline void vehiclePowerLock() { portENTER_CRITICAL(&vehiclePowerMux); }
static inline void vehiclePowerUnlock() { portEXIT_CRITICAL(&vehiclePowerMux); }
static inline uint32_t vehiclePowerActiveEntrySnapshot() {
  vehiclePowerLock();
  const uint32_t seq = vehiclePowerFsm.activeEntrySeq;
  vehiclePowerUnlock();
  return seq;
}

static volatile uint32_t vehiclePower2e1Frames = 0;
static volatile uint32_t vehiclePower2e1StatusPages = 0;
static volatile uint32_t vehiclePower2e1Accepted = 0;
static volatile uint32_t vehiclePower2e1Malformed = 0;
static volatile uint32_t vehiclePower2e1InvalidValue = 0;
static volatile uint32_t vehiclePower2e1OtherMux = 0;
static volatile uint32_t vehiclePower2e1BusMask = 0;
static volatile uint32_t vehiclePower2e1LastFrameMs = 0;
static volatile uint32_t vehiclePower2e1LastStatusPageMs = 0;
static volatile uint32_t vehiclePowerQueueFlushCount = 0;
static volatile uint32_t vehiclePowerFlushAttempts = 0;
static volatile uint32_t vehiclePowerLastFlushMs = 0;
static volatile uint32_t vehiclePowerFlushedCloseCount = 0;
static volatile uint8_t vehiclePowerPendingFlush = 0;
static uint8_t vehiclePowerLastLoggedState = 0xFF;
static uint32_t vehiclePowerLastLoggedTransition = 0;

// 只有上电复位/深睡唤醒视为正常复位；看门狗、panic、欠压、软复位等一律按异常处理，
// 启动即 FAULT，等待真实 AWAKE 帧确认（T14）。
static inline bool vehiclePowerResetIsAbnormal(esp_reset_reason_t r) {
  return r != ESP_RST_POWERON && r != ESP_RST_DEEPSLEEP;
}

// 在 canTxBarrierMutex 创建之后、CAN 任务启动之前由 setup 调用。
static void vehiclePowerRuntimeInit(uint32_t now, esp_reset_reason_t resetReason) {
  const bool abnormal = vehiclePowerResetIsAbnormal(resetReason);
  vehiclePowerLock();
  vehiclePowerInitPure(vehiclePowerFsm, now, abnormal);
  vehiclePowerSyncPermit(now);
  const uint8_t st = vehiclePowerFsm.state;
  const uint8_t reason = vehiclePowerFsm.lastReason;
  const uint8_t fault = vehiclePowerFsm.lastFaultReason;
  const uint32_t transitions = vehiclePowerFsm.transitionCount;
  vehiclePowerUnlock();
  vehiclePowerLastLoggedState = 0xFF;
  vehiclePowerLastLoggedTransition = 0;
  vehiclePowerPendingFlush = 0;
  vehiclePowerFlushedCloseCount = vehiclePowerPermitCloseCount;
  // 黑盒记录启动电源状态（仅 setup 低优先级上下文写）。
  blackboxRecord(BB_KIND_SYSTEM, BB_CODE_POWER,
                 abnormal ? BB_LEVEL_WARN : BB_LEVEL_INFO,
                 (uint32_t)st,
                 ((uint32_t)reason << 8) | (uint32_t)fault);
  vehiclePowerLastLoggedState = st;
  vehiclePowerLastLoggedTransition = transitions;
  P4CAN_SERIAL_PRINTF("[PWR] boot reset=%s state=%s tx=%s\n",
                      resetReasonName(resetReason),
                      vehiclePowerStateName(st),
                      vehiclePowerTxAllowedNow() ? "ALLOW" : "BLOCK");
}

// 清空三路 TWAI 发送队列残留。持 TX 屏障 mutex（非阻塞尝试），避免与在途注入竞态。
// 返回 true 表示本轮已处理完（包括无需处理的情况），失败留给监督任务重试。
static bool vehiclePowerTryFlushTxQueues(uint32_t now) {
  const uint32_t closeCount = vehiclePowerPermitCloseCount;
  if (vehiclePowerFlushedCloseCount == closeCount && !vehiclePowerPendingFlush)
    return true;
  if (!canTxBarrierMutex || xSemaphoreTake(canTxBarrierMutex, 0) != pdTRUE)
    return false;
  bool ok = true;
  for (uint8_t bus = 0; bus < P4_CAN_COUNT; ++bus) {
    if (!p4CanHandles[bus] || !p4CanOnline[bus]) continue;
    if (twai_clear_transmit_queue_v2(p4CanHandles[bus]) != ESP_OK) ok = false;
  }
  xSemaphoreGive(canTxBarrierMutex);
  if (!ok) return false;
  vehiclePowerFlushedCloseCount = closeCount;
  vehiclePowerPendingFlush = 0;
  vehiclePowerQueueFlushCount++;
  vehiclePowerLastFlushMs = now ? now : 1u;
  return true;
}

// 三路总线是否已整体静默（≥5 s 无任何帧）。
static inline bool vehiclePowerBusSilentNow(uint32_t now) {
  const uint32_t a = lastCanAFrameMs;
  const uint32_t b = lastCanBFrameMs;
  const uint32_t e = p4CanLastRxMs[p4CanBusExtra()];
  if (a != 0u && (uint32_t)(now - a) < VEH_PWR_BUS_SILENT_MS) return false;
  if (b != 0u && (uint32_t)(now - b) < VEH_PWR_BUS_SILENT_MS) return false;
  if (e != 0u && (uint32_t)(now - e) < VEH_PWR_BUS_SILENT_MS) return false;
  return true;
}

static void vehiclePowerLogTransition(uint32_t now) {
  VehiclePowerFsm snap;
  vehiclePowerLock();
  snap = vehiclePowerFsm;
  vehiclePowerUnlock();
  if (vehiclePowerLastLoggedTransition == snap.transitionCount &&
      vehiclePowerLastLoggedState == snap.state)
    return;
  vehiclePowerLastLoggedState = snap.state;
  vehiclePowerLastLoggedTransition = snap.transitionCount;
  const uint8_t level = (snap.state == VEH_POWER_FAULT) ? BB_LEVEL_WARN
                      : (snap.state == VEH_POWER_ACTIVE) ? BB_LEVEL_INFO
                      : BB_LEVEL_NOTICE;
  blackboxRecord(BB_KIND_SYSTEM, BB_CODE_POWER, level,
                 (uint32_t)snap.state,
                 ((uint32_t)snap.lastReason << 8) |
                     (uint32_t)snap.lastFaultReason);
  P4CAN_SERIAL_PRINTF("[PWR] %s -> %s reason=%s fault=%s at %lu ms tx=%s\n",
                      vehiclePowerStateName(snap.prevState),
                      vehiclePowerStateName(snap.state),
                      vehiclePowerTransitionReasonName(snap.lastReason),
                      vehiclePowerFaultReasonName(snap.lastFaultReason),
                      (unsigned long)now,
                      vehiclePowerTxAllowedNow() ? "ALLOW" : "BLOCK");
}

// 核心观察入口（RX 任务上下文，常量时间 + 极短临界区）。
static inline void vehiclePowerObserve2e1(uint8_t bus, bool extended, bool rtr,
                                          uint32_t id, uint8_t dlc,
                                          const uint8_t *data, uint32_t now) {
  if (!vehiclePowerIsStatusFramePure(id, extended, rtr)) return;
  const uint32_t t = now ? now : 1u;
  const VehiclePowerSample s = vehiclePowerDecode2e1Pure(data, dlc);
  bool closedFromActive = false;
  vehiclePowerLock();
  vehiclePower2e1Frames++;
  if (bus < P4_CAN_COUNT) vehiclePower2e1BusMask |= (1u << bus);
  vehiclePower2e1LastFrameMs = t;
  if (s.malformed) {
    vehiclePower2e1Malformed++;
    vehiclePowerOnSamplePure(vehiclePowerFsm, t, s);  // 状态机忽略，不切换（T12）
    vehiclePowerUnlock();
    return;
  }
  if (!s.statusPage) {
    vehiclePower2e1OtherMux++;
    vehiclePowerUnlock();
    return;
  }
  vehiclePower2e1StatusPages++;
  vehiclePower2e1LastStatusPageMs = t;
  if (s.cls == VEH_POWER_CLS_INVALID) vehiclePower2e1InvalidValue++;
  vehiclePower2e1Accepted++;
  const uint8_t before = vehiclePowerFsm.state;
  vehiclePowerOnSamplePure(vehiclePowerFsm, t, s);
  vehiclePowerSyncPermit(t);
  closedFromActive = (before == VEH_POWER_ACTIVE &&
                      !vehiclePowerIsSendPermittedPure(vehiclePowerFsm));
  vehiclePowerUnlock();
  if (closedFromActive) {
    // 离开 ACTIVE：发送许可已在 p4_can.h 入队点关闭，这里清空 TX 队列残留（T16）。
    // 临界区外做非阻塞 try-lock；失败时监督任务会重试。
    vehiclePowerPendingFlush = 1u;
    vehiclePowerFlushAttempts++;
    (void)vehiclePowerTryFlushTxQueues(t);
  }
}

// CanFrame 包装：can_id 高位携带 ext(0x80000000)/rtr(0x40000000) 标志。
static inline void vehiclePowerObserve2e1CanFrame(const struct CanFrame &f,
                                                  uint32_t now) {
  const uint32_t flags = f.can_id & 0xC0000000UL;
  vehiclePowerObserve2e1(f.bus, (flags & 0x80000000UL) != 0u,
                         (flags & 0x40000000UL) != 0u,
                         f.can_id & 0x1FFFFFFFUL, f.can_dlc, f.data, now);
}

// TWAI 原生帧包装（CAN B 接收路径）。
static inline void vehiclePowerObserve2e1Twai(uint8_t bus,
                                              const twai_message_t &f,
                                              uint32_t now) {
  vehiclePowerObserve2e1(bus, f.extd, f.rtr, f.identifier,
                         f.data_length_code, f.data, now);
}

// 由 CAN 监督任务周期调用（约 100 ms）。
static void vehiclePowerRuntimeTick(uint32_t now, bool canHealthy) {
  const uint32_t t = now ? now : 1u;
  bool closedFromActive = false;
  vehiclePowerLock();
  if (!vehiclePowerFsm.initDone) vehiclePowerOnInitDonePure(vehiclePowerFsm, t);
  const uint8_t before = vehiclePowerFsm.state;
  vehiclePowerTickPure(vehiclePowerFsm, t, canHealthy, vehiclePowerBusSilentNow(t));
  vehiclePowerSyncPermit(t);
  closedFromActive = (before == VEH_POWER_ACTIVE &&
                      !vehiclePowerIsSendPermittedPure(vehiclePowerFsm));
  vehiclePowerUnlock();
  if (closedFromActive) {
    vehiclePowerPendingFlush = 1u;
    vehiclePowerFlushAttempts++;
  }
  if (vehiclePowerPendingFlush &&
      vehiclePowerFlushedCloseCount != vehiclePowerPermitCloseCount) {
    vehiclePowerFlushAttempts++;
    (void)vehiclePowerTryFlushTxQueues(t);
  }
  vehiclePowerLogTransition(t);
}

static String vehiclePowerJson() {
  String j;
  j.reserve(1024);
  // 临界区内拷贝一份 FSM 快照，避免与 RX/监督任务并发读写撕裂。
  VehiclePowerFsm f;
  vehiclePowerLock();
  f = vehiclePowerFsm;
  vehiclePowerUnlock();
  const uint32_t now = (uint32_t)millis();
  const uint32_t n = now ? now : 1u;
  const bool permit = vehiclePowerTxAllowedNow();
  const uint32_t extra331Tx = eapNrReplayOk + eapNrBootOk + eapNrWakePrimeOk;
  j += "{\"state\":\""; j += vehiclePowerStateName(f.state);
  j += "\",\"stateCode\":"; j += String((unsigned)f.state);
  j += ",\"prevState\":\""; j += vehiclePowerStateName(f.prevState);
  j += "\",\"prevStateCode\":"; j += String((unsigned)f.prevState);
  j += ",\"sendPermit\":"; j += permit ? "true" : "false";
  j += ",\"initDone\":"; j += f.initDone ? "true" : "false";
  j += ",\"stateAgeMs\":"; j += String((unsigned long)(n - f.stateEnterMs));
  j += ",\"transitionCount\":"; j += String((unsigned long)f.transitionCount);
  j += ",\"activeEntrySeq\":"; j += String((unsigned long)f.activeEntrySeq);
  j += ",\"lastReason\":\""; j += vehiclePowerTransitionReasonName(f.lastReason);
  j += "\",\"faultReason\":\""; j += vehiclePowerFaultReasonName(f.lastFaultReason);
  j += "\",\"lastClass\":\""; j += vehiclePowerClassCodeName(f.lastClass);
  j += "\",\"lastRaw\":"; j += String((unsigned)f.lastRaw);
  j += ",\"status\":{\"frames\":"; j += String((unsigned long)vehiclePower2e1Frames);
  j += ",\"statusPages\":"; j += String((unsigned long)vehiclePower2e1StatusPages);
  j += ",\"accepted\":"; j += String((unsigned long)vehiclePower2e1Accepted);
  j += ",\"malformed\":"; j += String((unsigned long)vehiclePower2e1Malformed);
  j += ",\"invalidValue\":"; j += String((unsigned long)vehiclePower2e1InvalidValue);
  j += ",\"otherMux\":"; j += String((unsigned long)vehiclePower2e1OtherMux);
  j += ",\"busMask\":"; j += String((unsigned long)vehiclePower2e1BusMask);
  j += ",\"lastFrameAgeMs\":";
  j += vehiclePower2e1LastFrameMs ? String((unsigned long)(n - vehiclePower2e1LastFrameMs)) : String("0");
  j += ",\"lastStatusPageAgeMs\":";
  j += vehiclePower2e1LastStatusPageMs ? String((unsigned long)(n - vehiclePower2e1LastStatusPageMs)) : String("0");
  j += ",\"firstValidAgeMs\":";
  j += f.firstValidMs ? String((unsigned long)(n - f.firstValidMs)) : String("0");
  j += ",\"lastValidAgeMs\":";
  j += f.lastValidMs ? String((unsigned long)(n - f.lastValidMs)) : String("0");
  j += "},\"counters\":{\"blockedTxTotal\":"; j += String((unsigned long)vehiclePowerBlockedTxTotal);
  j += ",\"blockedTxA\":"; j += String((unsigned long)vehiclePowerBlockedTxA);
  j += ",\"blockedTxB\":"; j += String((unsigned long)vehiclePowerBlockedTxB);
  j += ",\"extra331Tx\":"; j += String((unsigned long)extra331Tx);
  j += ",\"stock331Rx\":"; j += String((unsigned long)eapNrStockRx);
  j += ",\"replayOk\":"; j += String((unsigned long)eapNrReplayOk);
  j += ",\"replayFail\":"; j += String((unsigned long)eapNrReplayFail);
  j += ",\"replayBusy\":"; j += String((unsigned long)eapNrReplayBusy);
  j += ",\"replaySkip\":"; j += String((unsigned long)eapNrReplaySkip);
  j += ",\"bootOk\":"; j += String((unsigned long)eapNrBootOk);
  j += ",\"bootFail\":"; j += String((unsigned long)eapNrBootFail);
  j += ",\"wakePrimeCount\":"; j += String((unsigned long)eapNrWakePrimeCount);
  j += ",\"wakePrimeOk\":"; j += String((unsigned long)eapNrWakePrimeOk);
  j += ",\"wakePrimeFail\":"; j += String((unsigned long)eapNrWakePrimeFail);
  j += ",\"wakeAttempts\":"; j += String((unsigned long)f.wakeAttempts);
  j += ",\"wakeConfirms\":"; j += String((unsigned long)f.wakeConfirms);
  j += ",\"wakeCancels\":"; j += String((unsigned long)f.wakeCancels);
  j += ",\"faultCount\":"; j += String((unsigned long)f.faultCount);
  j += ",\"invalidSamples\":"; j += String((unsigned long)f.invalidSamples);
  j += ",\"ignoredFrames\":"; j += String((unsigned long)f.ignoredFrames);
  j += ",\"queueFlushCount\":"; j += String((unsigned long)vehiclePowerQueueFlushCount);
  j += ",\"flushAttempts\":"; j += String((unsigned long)vehiclePowerFlushAttempts);
  j += ",\"permitCloseCount\":"; j += String((unsigned long)vehiclePowerPermitCloseCount);
  j += ",\"permitClosedAgeMs\":";
  j += vehiclePowerPermitClosedMs ? String((unsigned long)(n - vehiclePowerPermitClosedMs)) : String("0");
  j += ",\"sleepEnterAgeMs\":";
  j += f.sleepEnterMs ? String((unsigned long)(n - f.sleepEnterMs)) : String("0");
  j += ",\"wakeConfirmAgeMs\":";
  j += f.wakeConfirmMs ? String((unsigned long)(n - f.wakeConfirmMs)) : String("0");
  j += ",\"sleepTransitions\":"; j += String((unsigned long)f.sleepTransitions);
  j += "},\"policy\":{\"wakeConfirmFrames\":"; j += String((unsigned)VEH_PWR_WAKE_CONFIRM_FRAMES);
  j += ",\"wakeConfirmWindowMs\":"; j += String((unsigned long)VEH_PWR_WAKE_CONFIRM_WINDOW_MS);
  j += ",\"sleepConfirmFrames\":"; j += String((unsigned)VEH_PWR_SLEEP_CONFIRM_FRAMES);
  j += ",\"confirmDedupeMs\":"; j += String((unsigned long)VEH_PWR_CONFIRM_DEDUPE_MS);
  j += ",\"prepareToSleepMs\":"; j += String((unsigned long)VEH_PWR_PREPARE_TO_SLEEP_MS);
  j += ",\"statusStaleMs\":"; j += String((unsigned long)VEH_PWR_STATUS_STALE_MS);
  j += ",\"busSilentMs\":"; j += String((unsigned long)VEH_PWR_BUS_SILENT_MS);
  j += ",\"wakeRetryHoldMs\":"; j += String((unsigned long)VEH_PWR_WAKE_RETRY_HOLD_MS);
  j += "},\"boot\":{\"resetReason\":\""; j += resetReasonName(bootResetReason);
  j += "\",\"resetCode\":"; j += String((int)bootResetReason);
  j += ",\"bootCount\":"; j += String((unsigned long)nvsBootCount);
  j += ",\"brownoutCount\":"; j += String((unsigned long)nvsBrownoutCount);
  j += "},\"can\":{\"healthy\":";
  j += (nativeAReady && twaiReady) ? "true" : "false";
  j += ",\"nativeAReady\":"; j += nativeAReady ? "true" : "false";
  j += ",\"twaiReady\":"; j += twaiReady ? "true" : "false";
  j += ",\"aBusOff\":"; j += String((unsigned long)canANativeABusOffCount);
  j += ",\"bBusOff\":"; j += String((unsigned long)canTwaiBusOffCount);
  j += ",\"recoverySleeping\":"; j += recoverySleeping ? "true" : "false";
  j += ",\"sleepSeq\":"; j += String((unsigned long)vehicleSleepSeq);
  j += ",\"wakeSeq\":"; j += String((unsigned long)vehicleWakeSeq);
  j += ",\"recoverySleepCount\":"; j += String((unsigned long)canRecoverySleepCount);
  j += ",\"recoveryWakeCount\":"; j += String((unsigned long)canRecoveryWakeCount);
  j += "}}";
  return j;
}
