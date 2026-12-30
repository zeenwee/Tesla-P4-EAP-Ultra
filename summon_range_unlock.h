#pragma once
#include "summon_range_unlock_pure.h"

// ---------------------------------------------------------------------------
// 无限距离召唤 (Summon Range Unlock) — 运行时，移植自 P4-CAN Universal。
// 适配本板 2 路：bus 1 = CAN A（MCP2515），bus 2 = CAN B（TWAI）。
// 0x309 UI_locationStatus      — 车 GPS 坐标（缓存）
// 0x3DB UI_phoneLocationStatus — 手机上报坐标（改写为车坐标后回发）
// 0x3DC UI_summonGoal          — 召唤目标点（不动）
// 发送按 0x3DB 实际出现的那一路回发；10 Hz 心跳重发直到原厂 0x3DB 过期。
// ---------------------------------------------------------------------------

static portMUX_TYPE summonRangeUnlockMux = portMUX_INITIALIZER_UNLOCKED;
static volatile bool summonRangeUnlockEnabled = false;

static uint8_t  summonRangeCarPosRaw[8] = {};
static bool     summonRangeCarPosValid = false;
static uint32_t summonRangeCarPosMs = 0u;
static uint32_t summonRangeCarPosEpoch = 0u;
static uint8_t  summonRangeLastGoodCarPosRaw[8] = {};
static bool     summonRangeLastGoodCarPosValid = false;
static uint32_t summonRangeWakeEpoch = 0u;
static uint32_t summonRangeWakeEpochMs = 0u;

static uint8_t  summonRangePhoneStockRaw[8] = {};
static bool     summonRangePhoneStockValid = false;
static uint32_t summonRangePhoneStockMs = 0u;
static uint32_t summonRangePhoneStockEpoch = 0u;
static uint32_t summonRangeStockPrevMs = 0u;
static uint32_t summonRangeStockPeriodMs = 0u;

static uint8_t  summonRangeTxLastRaw[8] = {};
static bool     summonRangeTxLastValid = false;
static uint32_t summonRangeTxLastMs = 0u;
static uint32_t summonRangeBackoffUntilMs = 0u;
static uint32_t summonRangeGoalRx = 0u;

static volatile uint8_t summonRangeStockBus = 0xFFu;
static volatile uint8_t summonRangeGpsBus = 0xFFu;
static volatile uint8_t summonRangeGoalBus = 0xFFu;
static volatile uint32_t summonRangeStockRx = 0u;

static volatile SummonRangeUnlockCarCoord summonRangeUnlockCarCoord = {};
static volatile uint32_t summonRangeUnlockCarCoordMs = 0u;
static volatile uint32_t summonRangeUnlockCarCoordRx = 0u;
static volatile uint32_t summonRangeUnlockPhoneRx = 0u;
static volatile uint32_t summonRangeUnlockModified = 0u;
static volatile uint32_t summonRangeUnlockSkipped = 0u;
static volatile uint32_t summonRangeUnlockTxOk = 0u;
static volatile uint32_t summonRangeUnlockTxFail = 0u;
static volatile uint32_t summonRangeUnlockPhoneMs = 0u;
static volatile uint32_t summonRangeUnlockLastHbMs = 0u;
static volatile uint8_t  summonRangeUnlockTxFrame[8] = {};
static volatile uint32_t summonRangeUnlockTxBuiltMs = 0u;
static volatile uint32_t summonRangeUnlockTxSentMs = 0u;
static volatile uint32_t summonRangeUnlockTxRetryMs = 0u;
static volatile uint32_t summonRangeUnlockTxInhibit = 0u;
static volatile uint32_t summonRangeUnlockTxStale = 0u;
static volatile uint32_t summonRangeUnlockTxResetCnt = 0u;
static volatile uint32_t summonRangeUnlockTxFrameSeq = 0u;
static volatile uint32_t sruChainSent = 0u;
static volatile uint8_t  sruChainFailRun = 0u;

static constexpr uint32_t SRU_TX_PERIOD_MS  = SUMMON_RANGE_PERIOD_MS;
static constexpr uint32_t SRU_TX_MAX_AGE_MS = SUMMON_RANGE_STALE_MS;

static bool summonRangeUnlockSupported() {
  return vehicleProfileTopologyValid(activeVehicleProfile, activeVehicleTopology);
}

static bool summonRangeUnlockBusHealthyForTx(uint8_t bus) {
  if (bus == 1u) return mcpReady;
  if (bus == 2u) {
    if (!twaiReady) return false;
    twai_status_info_t st = {};
    if (twai_get_status_info(&st) != ESP_OK) return false;
    return st.state == TWAI_STATE_RUNNING && st.tx_error_counter < 32u;
  }
  return false;
}

// 调用方必须已持有 summonRangeUnlockMux。
static bool summonRangeUnlockTrySendLocked(uint32_t nowMs, uint32_t epoch,
                                           bool periodic, bool busHealthy, uint8_t bus) {
  if (!summonRangeUnlockEnabled || !summonRangeUnlockSupported()) return false;
  if (canTxAdministrativeHold || epoch == 0u || canUsbPassive()) return false;
  if (!busHealthy) {
    summonRangeBackoffUntilMs = (nowMs ? nowMs : 1u) + SUMMON_RANGE_ERROR_BACKOFF_MS;
    if (summonRangeUnlockSkipped != UINT32_MAX) ++summonRangeUnlockSkipped;
    return false;
  }
  if (summonRangeBackoffUntilMs != 0u &&
      (int32_t)(nowMs - summonRangeBackoffUntilMs) < 0) {
    if (summonRangeUnlockSkipped != UINT32_MAX) ++summonRangeUnlockSkipped;
    return false;
  }
  if (summonRangeWakeEpoch != epoch) {
    summonRangeWakeEpoch = epoch;
    summonRangeWakeEpochMs = nowMs ? nowMs : 1u;
  }
  const bool carPosFresh = summonRangeCarPosValid && summonRangeCarPosEpoch == epoch &&
      (uint32_t)(nowMs - summonRangeCarPosMs) <= SUMMON_RANGE_CAR_FRESH_MS;
  const bool wakeCacheUsable = !carPosFresh && summonRangeLastGoodCarPosValid &&
      (uint32_t)(nowMs - summonRangeWakeEpochMs) <= SUMMON_RANGE_WAKE_CACHE_MS;
  if (!carPosFresh && !wakeCacheUsable) {
    if (summonRangeUnlockTxStale != UINT32_MAX) ++summonRangeUnlockTxStale;
    return false;
  }
  const uint8_t *effectiveCarPos =
      carPosFresh ? summonRangeCarPosRaw : summonRangeLastGoodCarPosRaw;
  if (!summonRangePhoneStockValid || summonRangePhoneStockEpoch != epoch ||
      (uint32_t)(nowMs - summonRangePhoneStockMs) > SUMMON_RANGE_STALE_MS) {
    if (summonRangeUnlockTxStale != UINT32_MAX) ++summonRangeUnlockTxStale;
    return false;
  }
  if (periodic) {
    if (summonRangeTxLastMs != 0u &&
        (uint32_t)(nowMs - summonRangeTxLastMs) < SUMMON_RANGE_PERIOD_MS) {
      if (summonRangeUnlockTxInhibit != UINT32_MAX) ++summonRangeUnlockTxInhibit;
      return false;
    }
    if (!summonRangePeriodicSafePure(nowMs, summonRangeBackoffUntilMs)) {
      if (summonRangeUnlockTxInhibit != UINT32_MAX) ++summonRangeUnlockTxInhibit;
      return false;
    }
  }
  uint8_t payload[8] = {};
  if (!summonRangeApplyPure(effectiveCarPos, summonRangePhoneStockRaw, payload)) {
    if (summonRangeUnlockTxStale != UINT32_MAX) ++summonRangeUnlockTxStale;
    return false;
  }
  bool ok = false;
  if (bus == 1u) {
    if (mcpReady) {
      struct can_frame cf = {};
      cf.can_id = SUMMON_RANGE_PHONE_POS_ID;
      cf.can_dlc = 8u;
      memcpy(cf.data, payload, 8u);
      MCP2515::ERROR err = MCP2515::ERROR_FAIL;
      ok = canTxMcpSend(&cf, epoch, err, nullptr) && err == MCP2515::ERROR_OK;
    }
  } else if (bus == 2u) {
    if (twaiReady) {
      twai_message_t out = {};
      out.identifier = SUMMON_RANGE_PHONE_POS_ID;
      out.extd = 0;
      out.rtr = 0;
      out.data_length_code = 8u;
      memcpy(out.data, payload, 8u);
      ok = canTxTwaiTransmit(&out, epoch) == ESP_OK;
    }
  }
  if (ok) {
    memcpy(summonRangeTxLastRaw, payload, 8u);
    summonRangeTxLastValid = true;
    summonRangeTxLastMs = nowMs ? nowMs : 1u;
    if (summonRangeUnlockTxOk != UINT32_MAX) ++summonRangeUnlockTxOk;
    if (periodic) {
      if (sruChainSent != UINT32_MAX) ++sruChainSent;
    }
    sruChainFailRun = 0u;
    summonRangeUnlockTxSentMs = summonRangeTxLastMs;
    summonRangeUnlockLastHbMs = summonRangeTxLastMs;
    memcpy((void*)summonRangeUnlockTxFrame, payload, 8u);
    if (summonRangeUnlockTxFrameSeq != UINT32_MAX) ++summonRangeUnlockTxFrameSeq;
    return true;
  }
  summonRangeBackoffUntilMs = (nowMs ? nowMs : 1u) + SUMMON_RANGE_ERROR_BACKOFF_MS;
  if (summonRangeUnlockTxFail != UINT32_MAX) ++summonRangeUnlockTxFail;
  if (sruChainFailRun < 0xFFu) ++sruChainFailRun;
  summonRangeUnlockTxRetryMs = nowMs ? nowMs : 1u;
  return false;
}

static bool summonRangeUnlockControlApply(bool enabled) {
  if (!canTxBarrierMutex) return false;
  const bool saved = featureBoolPersist("sruUnlock", enabled);
  if (!saved) return false;
  if (xSemaphoreTake(canTxBarrierMutex, portMAX_DELAY) != pdTRUE) return false;
  portENTER_CRITICAL(&summonRangeUnlockMux);
  summonRangeUnlockEnabled = enabled;
  if (!enabled) {
    summonRangeCarPosValid = false;
    summonRangeCarPosMs = 0u;
    summonRangeCarPosEpoch = 0u;
    summonRangeLastGoodCarPosValid = false;
    summonRangeWakeEpoch = 0u;
    summonRangeWakeEpochMs = 0u;
    summonRangePhoneStockValid = false;
    summonRangePhoneStockMs = 0u;
    summonRangePhoneStockEpoch = 0u;
    summonRangeStockPrevMs = 0u;
    summonRangeStockPeriodMs = 0u;
    summonRangeTxLastValid = false;
    summonRangeTxLastMs = 0u;
    summonRangeBackoffUntilMs = 0u;
    memset((void*)&summonRangeUnlockCarCoord, 0, sizeof(summonRangeUnlockCarCoord));
    memset((void*)summonRangeUnlockTxFrame, 0, sizeof(summonRangeUnlockTxFrame));
    summonRangeUnlockCarCoordMs = 0u;
    summonRangeUnlockTxBuiltMs = 0u;
    summonRangeUnlockTxSentMs = 0u;
    summonRangeUnlockTxRetryMs = 0u;
    sruChainFailRun = 0u;
    summonRangeUnlockTxResetCnt++;
  }
  portEXIT_CRITICAL(&summonRangeUnlockMux);
  xSemaphoreGive(canTxBarrierMutex);
  return saved;
}

// Called only while canTxBarrierMutex is already held.
static void summonRangeUnlockResetUnderTxBarrier() {
  portENTER_CRITICAL(&summonRangeUnlockMux);
  summonRangeCarPosValid = false;
  summonRangeCarPosMs = 0u;
  summonRangeCarPosEpoch = 0u;
  summonRangeLastGoodCarPosValid = false;
  summonRangeWakeEpoch = 0u;
  summonRangeWakeEpochMs = 0u;
  memset((void*)&summonRangeUnlockCarCoord, 0, sizeof(summonRangeUnlockCarCoord));
  summonRangeUnlockCarCoordMs = 0u;
  portEXIT_CRITICAL(&summonRangeUnlockMux);
}

static void summonRangeUnlockObserve309(const uint8_t *data8, uint8_t dlc,
                                        uint32_t epoch, uint8_t bus) {
  if (!data8 || dlc < 8) return;
  const uint32_t now = (uint32_t)millis();
  portENTER_CRITICAL(&summonRangeUnlockMux);
  summonRangeGpsBus = bus;
  if (summonRangeCoordsNonZeroPure(data8)) {
    memcpy(summonRangeLastGoodCarPosRaw, data8, 8u);
    summonRangeLastGoodCarPosValid = true;
    memcpy(summonRangeCarPosRaw, data8, 8u);
    summonRangeCarPosValid = true;
    summonRangeCarPosMs = now ? now : 1u;
    summonRangeCarPosEpoch = epoch;
    summonRangeUnlockCarCoordMs = summonRangeCarPosMs;
    {
      SummonRangeUnlockCarCoord tmp;
      sruCoordExtract(data8, tmp);
      memcpy((void*)&summonRangeUnlockCarCoord, &tmp, sizeof(tmp));
    }
  }
  if (summonRangeUnlockCarCoordRx != UINT32_MAX) ++summonRangeUnlockCarCoordRx;
  portEXIT_CRITICAL(&summonRangeUnlockMux);
}

static void summonRangeUnlockObserve3dc(const uint8_t *data8, uint8_t dlc, uint8_t bus) {
  if (!data8 || dlc < 8) return;
  portENTER_CRITICAL(&summonRangeUnlockMux);
  summonRangeGoalBus = bus;
  if (summonRangeGoalRx != UINT32_MAX) ++summonRangeGoalRx;
  portEXIT_CRITICAL(&summonRangeUnlockMux);
}

// 收到原厂 0x3DB：先判回声，再存模板，然后立刻回发一帧。
static void summonRangeUnlockProcess3db(const uint8_t *data8, uint8_t dlc,
                                        uint32_t epoch, uint8_t bus) {
  if (!data8 || dlc < 8) return;
  const uint32_t now = (uint32_t)millis();
  const bool busHealthy = summonRangeUnlockBusHealthyForTx(bus);
  portENTER_CRITICAL(&summonRangeUnlockMux);
  const bool echo = summonRangeTxLastValid &&
      (uint32_t)(now - summonRangeTxLastMs) < 150u &&
      memcmp(data8, summonRangeTxLastRaw, 8u) == 0;
  if (!echo) {
    summonRangeStockBus = bus;
    if (summonRangeStockRx != UINT32_MAX) ++summonRangeStockRx;
    const uint32_t ts = now ? now : 1u;
    if (summonRangeStockPrevMs != 0u && ts > summonRangeStockPrevMs) {
      const uint32_t dt = (uint32_t)(ts - summonRangeStockPrevMs);
      if (dt >= SUMMON_RANGE_MIN_PERIOD_MS && dt <= SUMMON_RANGE_MAX_PERIOD_MS) {
        summonRangeStockPeriodMs = dt;
      }
    }
    summonRangeStockPrevMs = ts;
    memcpy(summonRangePhoneStockRaw, data8, 8u);
    summonRangePhoneStockValid = true;
    summonRangePhoneStockMs = ts;
    summonRangePhoneStockEpoch = epoch;
    summonRangeUnlockPhoneMs = ts;
    summonRangeUnlockTxBuiltMs = ts;
    if (summonRangeUnlockPhoneRx != UINT32_MAX) ++summonRangeUnlockPhoneRx;
    if (summonRangeUnlockModified != UINT32_MAX) ++summonRangeUnlockModified;
    (void)summonRangeUnlockTrySendLocked(now, epoch, false, busHealthy, bus);
  }
  portEXIT_CRITICAL(&summonRangeUnlockMux);
}

// 周期补发入口，CAN 监督任务主循环每轮调一次。
static void summonRangeUnlockServiceTick(uint32_t nowMs) {
  if (!summonRangeUnlockEnabled || !summonRangeUnlockSupported()) return;
  uint8_t bus = summonRangeStockBus;
  if (bus != 1u && bus != 2u) bus = 0u;
  const uint32_t epoch = canTxEpochSnapshot();
  const bool busHealthy = bus ? summonRangeUnlockBusHealthyForTx(bus) : false;
  portENTER_CRITICAL(&summonRangeUnlockMux);
  (void)summonRangeUnlockTrySendLocked(nowMs, epoch, true, busHealthy, bus);
  portEXIT_CRITICAL(&summonRangeUnlockMux);
}

// CAN 全恢复时清掉模板，避免跨 epoch 拿旧坐标继续补帧。
static void summonRangeUnlockTxReset() {
  portENTER_CRITICAL(&summonRangeUnlockMux);
  summonRangePhoneStockValid = false;
  summonRangePhoneStockMs = 0u;
  summonRangePhoneStockEpoch = 0u;
  summonRangeStockPrevMs = 0u;
  summonRangeStockPeriodMs = 0u;
  summonRangeStockBus = 0xFFu;
  summonRangeGpsBus = 0xFFu;
  summonRangeGoalBus = 0xFFu;
  summonRangeTxLastValid = false;
  summonRangeTxLastMs = 0u;
  summonRangeBackoffUntilMs = 0u;
  memset((void*)summonRangePhoneStockRaw, 0, 8u);
  memset((void*)summonRangeUnlockTxFrame, 0, sizeof(summonRangeUnlockTxFrame));
  summonRangeUnlockTxBuiltMs = 0u;
  summonRangeUnlockTxSentMs = 0u;
  summonRangeUnlockTxRetryMs = 0u;
  summonRangeUnlockTxInhibit = 0u;
  summonRangeUnlockTxStale = 0u;
  sruChainFailRun = 0u;
  summonRangeUnlockTxResetCnt++;
  portEXIT_CRITICAL(&summonRangeUnlockMux);
}
