#pragma once
#include "tesla_can_fields_pure.h"
#include <stdint.h>
#include <stddef.h>

// Clean-room port of the reference firmware's "离车泊车" CAN path.
// The reverse-engineering package names the command frame "autoPark293"; the
// public DBC places UI_autoParkRequest on 0x293 bits 28..31 (byte[3] high nibble).
static constexpr uint16_t AWAY_PARK_CHASSIS_ID_PURE = 0x293;
static constexpr uint16_t AWAY_PARK_DAS_ID_PURE = 0x399;
// 部分平台（老款/特定年款）的“本车目标车位”帧，在 CHASSIS/CAN B。
// 2026-12-18 实车抓包（Model Y 新固件）：0x24E 全程全零，车位就绪体现在
// 0x399 bit24 DAS_autoparkReady；此时改用 ready 作为“已选好车位”的等价判据，
// 见 awayParkSlotEverValid 的回退逻辑。0x24E 给出合法车位时仍走原逻辑。
static constexpr uint16_t AWAY_PARK_SLOT_VEH_ID_PURE = 0x24E;
static constexpr uint32_t AWAY_PARK_SLOT_FRESH_MS_PURE = 1500u;

static constexpr uint8_t AWAY_PARK_REQ_NONE_PURE = 0;
static constexpr uint8_t AWAY_PARK_REQ_BEGIN_PURE = 12;
static constexpr uint8_t AWAY_PARK_REQ_ABORT_PURE = 7;

// 实车倒车抓包（2026-12-16）推算：0x293 / 0x399(0x39B) / 0x24E 都是约 500ms 一帧（2Hz），
// 原来 500/800/1000ms 阈值正好贴着一个帧周期，任何抖动都会瞬时判 stale。
static constexpr uint32_t AWAY_PARK_STOCK_FRESH_MS_PURE = 1200u;
static constexpr uint32_t AWAY_PARK_STOCK_LOST_FAULT_MS_PURE = 2000u;
static constexpr uint32_t AWAY_PARK_TX_STALL_MS_PURE = 1500u;
// 原车 0x293 约 2Hz；注入补发不再按 20ms 高频灌帧（原为原车 25 倍频），改为 100ms 起、失败退避到 400ms。
static constexpr uint32_t AWAY_PARK_RESEND_INTERVAL_MS_PURE = 100u;
static constexpr uint32_t AWAY_PARK_RETRY_MAX_MS_PURE = 400u;
static constexpr uint32_t AWAY_PARK_DAS_FRESH_MS_PURE = 1500u;
static constexpr uint32_t AWAY_PARK_ARM_WINDOW_MS_PURE = 30000u;
static constexpr uint32_t AWAY_PARK_RUN_TIMEOUT_MS_PURE = 120000u;
static constexpr uint32_t AWAY_PARK_ABORT_HOLD_MS_PURE = 1000u;
static constexpr uint32_t AWAY_PARK_ABORT_RETRY_MS_PURE = 50u;
// 旧版总开关 2 分钟自动关闭已废弃：总开关改为常开授权，注入由选车位触发。
static constexpr uint32_t AWAY_PARK_ENABLE_TIMEOUT_MS_PURE = 120000u;
static constexpr uint32_t AWAY_PARK_FAULT_FALLBACK_MS_PURE = 8000u;    // FAULT 8 秒后自动回落 IDLE
static constexpr uint32_t AWAY_PARK_SIM_3C2_FALLBACK_MS_PURE = 100u;   // 0x3C2 每 100ms 兜底补一帧
static constexpr uint32_t AWAY_PARK_COUNTDOWN_MS_PURE = 20000u;        // 车门全关去抖后默认倒计时 20 秒
// 2026-12-26：倒计时秒数开放为界面/接口可调，限制 3~60 秒（默认 20 秒）。
static constexpr uint8_t AWAY_PARK_COUNTDOWN_MIN_SEC_PURE = 3u;        // 倒计时可配置下限（秒）
static constexpr uint8_t AWAY_PARK_COUNTDOWN_MAX_SEC_PURE = 60u;       // 倒计时可配置上限（秒）
static constexpr uint8_t AWAY_PARK_COUNTDOWN_DEFAULT_SEC_PURE = 20u;   // 默认倒计时秒数
static inline bool awayParkCountdownSecValidPure(uint8_t sec) {
  return sec >= AWAY_PARK_COUNTDOWN_MIN_SEC_PURE && sec <= AWAY_PARK_COUNTDOWN_MAX_SEC_PURE;
}
static constexpr uint32_t AWAY_PARK_SESSION_TIMEOUT_MS_PURE = 120000u; // 注入会话总超时 120 秒
static constexpr uint32_t AWAY_PARK_DOOR_FRESH_MS_PURE = 2000u;        // 原车门帧有效期
static constexpr uint32_t AWAY_PARK_DOOR_CLOSED_DEBOUNCE_MS_PURE = 500u; // 车门全关去抖
static constexpr uint32_t AWAY_PARK_CONDITION_LOST_GRACE_MS_PURE = 3500u; // 触发条件短暂丢失宽限（实车 ready/车位抖动常达 1~2s，放宽到 3.5s）

// awayParkLastReason 扩展原因码（0..8 沿用旧值）
static constexpr uint8_t AWAY_PARK_REASON_SESSION_TIMEOUT = 9u;   // 注入会话超 120s 取消
static constexpr uint8_t AWAY_PARK_REASON_WAIT_EXIT = 10u;        // 等待驾驶员开门下车再关门
static constexpr uint8_t AWAY_PARK_REASON_COUNTDOWN = 11u;        // 车门全关后的倒计时（默认 20s，可配 3~60s）
static constexpr uint8_t AWAY_PARK_REASON_CONDITIONS_LOST = 12u;  // 车位/就绪/原车帧失效取消

// 0x399 DAS_status 默认位定义（兼容旧款车身平台）：
// bit24 ready / bit25 parked / bit26 waitBrake。可通过 NVS 配置以适配其它年款。
static constexpr uint8_t AWAY_PARK_DAS_BIT_READY_DEFAULT_PURE = 24u;
static constexpr uint8_t AWAY_PARK_DAS_BIT_PARKED_DEFAULT_PURE = 25u;
static constexpr uint8_t AWAY_PARK_DAS_BIT_WAIT_BRAKE_DEFAULT_PURE = 26u;

enum AwayParkPhasePure : uint8_t {
  AWAY_PARK_PHASE_IDLE = 0,
  AWAY_PARK_PHASE_ARMED = 1,
  AWAY_PARK_PHASE_BEGIN = 2,
  AWAY_PARK_PHASE_PARKING = 3,
  AWAY_PARK_PHASE_ABORTING = 4,
  AWAY_PARK_PHASE_DONE = 5,
  AWAY_PARK_PHASE_FAULT = 6,
  // B1 自动流程：选好车位 -> 注入并等待驾驶员下车关门 -> 倒计时（默认 20s，可配 3~60s）-> BEGIN
  AWAY_PARK_PHASE_WAIT_EXIT = 7,
  AWAY_PARK_PHASE_COUNTDOWN = 8,
};

// 0 不可用 / 1 待命 / 2 开始泊车 / 3 泊车中 / 4 已完成 /
// 5 已暂停 / 6 已中止 / 7 已恢复 / 8 泊出完成 / 9 开始自泊 / 15 未知
static inline uint8_t awayParkStatePure(bool dasFresh, bool ready, bool parked,
                                        uint8_t phase, bool aborting) {
  if (!dasFresh) return 15u;
  if (parked || phase == AWAY_PARK_PHASE_DONE) return 4u;
  if (aborting || phase == AWAY_PARK_PHASE_ABORTING) return 6u;
  if (phase == AWAY_PARK_PHASE_BEGIN) return 2u;
  if (phase == AWAY_PARK_PHASE_PARKING) return 3u;
  if (!ready) return 0u;
  return 1u;
}

static inline bool awayParkPhaseActivePure(uint8_t phase) {
  return phase == AWAY_PARK_PHASE_BEGIN ||
         phase == AWAY_PARK_PHASE_PARKING ||
         phase == AWAY_PARK_PHASE_ABORTING;
}

static inline bool awayParkPhaseTerminalPure(uint8_t phase) {
  return phase == AWAY_PARK_PHASE_DONE || phase == AWAY_PARK_PHASE_FAULT;
}

// 哪些相位属于“注入窗口”：只有进入自动/手动泊车会话后才改写安全状态帧；
// 总开关常开但 IDLE 时不注入，DONE/FAULT 后也不注入。
static inline bool awayParkInjectionPhasePure(uint8_t phase) {
  return phase == AWAY_PARK_PHASE_WAIT_EXIT ||
         phase == AWAY_PARK_PHASE_COUNTDOWN ||
         phase == AWAY_PARK_PHASE_ARMED ||
         phase == AWAY_PARK_PHASE_BEGIN ||
         phase == AWAY_PARK_PHASE_PARKING ||
         phase == AWAY_PARK_PHASE_ABORTING;
}

// 是否允许继续改写座椅/安全带/车门帧。
// 总开关只做授权；必须在注入相位内且未完成还原（restoreDone=false）。
static inline bool awayParkSimulationGatePure(bool enabled, bool simulationEnabled,
                                              uint8_t phase, bool restoreDone) {
  if (!enabled || !simulationEnabled || restoreDone) return false;
  return awayParkInjectionPhasePure(phase);
}

// B1 自动注入触发条件：已授权 + 0x399 新鲜且 ready + 未 parked +
// 原车 0x293 新鲜 + 0x24E 有合法车位（slotType 0..3）。
static inline bool awayParkAutoTriggerReadyPure(bool authorized, bool dasFresh,
                                                bool ready, bool parked,
                                                bool stockFresh, bool slotFresh,
                                                uint8_t slotType) {
  if (!authorized || !dasFresh || !ready || parked) return false;
  if (!stockFresh || !slotFresh) return false;
  return slotType <= 3u;
}

// B1 自动注入触发条件（带手动确认车位）：
// 已授权 + 0x399 新鲜且 ready + 未 parked + 原车 0x293 新鲜
// + 车位：0x24E 合法车位（slotType 0..3）或 用户手动确认（本车没有 0x24E 车位帧时，
//   在页面里选好车位后点「已选好车位」按钮 → slotManualConfirm=true）。
static inline bool awayParkAutoTriggerReadyExPure(bool authorized, bool dasFresh,
                                                  bool ready, bool parked,
                                                  bool stockFresh, bool slotFresh,
                                                  uint8_t slotType,
                                                  bool slotEverValid,
                                                  bool slotManualConfirm) {
  (void)slotEverValid;
  if (!authorized || !dasFresh || !ready || parked) return false;
  if (!stockFresh) return false;
  if (slotFresh && slotType <= 3u) return true;
  return slotManualConfirm;
}

// 页面/诊断用的“车位是否已选好”：0x24E 合法车位 或 手动确认。
// 实车 2026-12-18：本车 0x24E 全程全零（70 条样本），
// 由用户在界面选好车位后点「已选好车位」确认（也可以不点，那就一直未选好）。
static inline bool awayParkSlotSelectedPure(bool slotFresh, uint8_t slotType,
                                            bool slotEverValid,
                                            bool slotManualConfirm) {
  (void)slotEverValid;
  return (slotFresh && slotType <= 3u) || slotManualConfirm;
}

// WAIT_EXIT/COUNTDOWN 期间的持续条件（2026-12-19 修正）：
// 只看授权/未 parked/原车 0x293 新鲜/车位仍确认。**不再要求 ready**：
// 实车开门下车瞬间 0x399 的 ready 位会掉，以前在宽限期里直接关闸停注入，
// 车机立刻看到真实“司机离座”并挂 P。只要会话未主动失败，就一直保持注入。
// 有 0x24E 合法车位的车型额外要求车位仍新鲜且类型与会话一致。
static inline bool awayParkSustainPure(bool enabled, bool parked, bool stockFresh,
                                       bool slotOk, bool slotEverValid,
                                       bool slotFresh, uint8_t slotType,
                                       uint8_t sessionSlot) {
  if (!enabled || parked || !stockFresh || !slotOk) return false;
  if (slotEverValid) {
    if (!slotFresh || slotType > 3u) return false;
    if (sessionSlot != 0xFFu && slotType != sessionSlot) return false;
  }
  return true;
}

// 方向盘确认键来源（0x3C2 VCLEFT_switchStatus mux1 页 = 方向盘按键/滚轮页）：
//   1 左键  swcLeftPressed  bits 5..6  (byte0 bits5-6)
//   2 右键  swcRightPressed bits 12..13 (byte1 bits4-5)
//   3 上滑  swcLeft/RightScrollTicks 正值（byte2/byte3 低 6 位有符号）
//   4 下滑  swcLeft/RightScrollTicks 负值
static constexpr uint8_t AWAY_PARK_SWC_LEFT_PRESS_PURE = 1u;
static constexpr uint8_t AWAY_PARK_SWC_RIGHT_PRESS_PURE = 2u;
static constexpr uint8_t AWAY_PARK_SWC_SCROLL_UP_PURE = 3u;
static constexpr uint8_t AWAY_PARK_SWC_SCROLL_DOWN_PURE = 4u;

static inline int8_t awayParkSwcSignedSixBitPure(uint8_t v) {
  v &= 0x3Fu;
  return (v & 0x20u) ? (int8_t)(v | 0xC0u) : (int8_t)v;
}

static inline bool awayParkSwcConfirmPure(const uint8_t *data, uint8_t dlc,
                                          uint8_t source) {
  if (!data || dlc < 8u) return false;
  if ((data[0] & 0x03u) != 0x01u) return false;  // 只认 mux1（方向盘开关页）
  switch (source) {
    case AWAY_PARK_SWC_LEFT_PRESS_PURE:
      return ((data[0] >> 5) & 0x03u) == 2u;   // SWITCH_ON（1=OFF,2=ON,3=FAULT,0=SNA）
    case AWAY_PARK_SWC_RIGHT_PRESS_PURE:
      return ((data[1] >> 4) & 0x03u) == 2u;
    case AWAY_PARK_SWC_SCROLL_UP_PURE: {
      const int8_t l = awayParkSwcSignedSixBitPure(data[2]);
      const int8_t r = awayParkSwcSignedSixBitPure(data[3]);
      return l > 0 || r > 0;
    }
    case AWAY_PARK_SWC_SCROLL_DOWN_PURE: {
      const int8_t l = awayParkSwcSignedSixBitPure(data[2]);
      const int8_t r = awayParkSwcSignedSixBitPure(data[3]);
      return l < 0 || r < 0;
    }
    default:
      return false;
  }
}

// 原车 0x102：byte0 低 4 位 frontLatchStatus，2=CLOSED。
static inline bool awayParkDoor102ClosedPure(const uint8_t *data, uint8_t dlc) {
  if (!data || dlc != 8u) return false;
  return (data[0] & 0x0Fu) == 0x02u;
}

// 原车 0x2E1 是 8 页 mux 帧：byte0 & 0x07 = VCFRONT_statusIndex。
// 只有 mux0 的 byte6 bit1=anyClosureOpen、bit2=anyDoorOpen 有效；其它页 byte6 是别的信号，
// 不过滤 mux 会把其它页误判成开门 / 改坏别的信号，导致页面车门状态来回闪烁。
static inline bool awayParkDoor2e1Mux0Pure(const uint8_t *data, uint8_t dlc) {
  return data && dlc == 8u && (data[0] & 0x07u) == 0u;
}

// 原车 0x2E1 mux0：byte6 bit1=anyClosureOpen，bit2=anyDoorOpen；都为 0 表示所有门/盖关闭。
static inline bool awayParkDoor2e1ClosedPure(const uint8_t *data, uint8_t dlc) {
  if (!awayParkDoor2e1Mux0Pure(data, dlc)) return false;
  return (data[6] & 0x06u) == 0u;
}

static inline bool awayParkSessionTimeoutDuePure(uint32_t now, uint32_t sessionStartMs) {
  if (sessionStartMs == 0u) return false;
  return (uint32_t)(now - sessionStartMs) >= AWAY_PARK_SESSION_TIMEOUT_MS_PURE;
}

// 发送连续失败后退避：20ms 起步，每次失败加 20ms，封顶 200ms。
static inline uint32_t awayParkRetryIntervalMsPure(uint32_t consecutiveFail) {
  uint32_t interval = AWAY_PARK_RESEND_INTERVAL_MS_PURE +
                      consecutiveFail * AWAY_PARK_RESEND_INTERVAL_MS_PURE;
  if (interval > AWAY_PARK_RETRY_MAX_MS_PURE) interval = AWAY_PARK_RETRY_MAX_MS_PURE;
  return interval;
}

// BEGIN/PARKING 下超过 1.5 秒没有任何成功发送视为发送中断（需要原车帧仍新鲜）。
static inline bool awayParkTxStallDuePure(uint32_t now, uint32_t phaseMs,
                                          uint32_t lastTxOkMs, bool stockFresh) {
  if (!stockFresh) return false;
  const uint32_t refMs = lastTxOkMs != 0u ? lastTxOkMs : phaseMs;
  return (uint32_t)(now - refMs) > AWAY_PARK_TX_STALL_MS_PURE;
}

static inline bool awayParkFaultFallbackDuePure(uint32_t now, uint32_t faultMs) {
  return (uint32_t)(now - faultMs) >= AWAY_PARK_FAULT_FALLBACK_MS_PURE;
}

static inline bool awayParkAbortTimeoutPure(uint32_t now, uint32_t abortUntilMs) {
  return abortUntilMs == 0u || (int32_t)(now - abortUntilMs) >= 0;
}

// UI_chassisControl 0x293: UI_autoParkRequest is bits 28..31 (byte[3] high nibble).
// begin writes the reference firmware's start code 12; abort writes 7.
// The car already knows the selected slot, so we no longer force 1..4 into this field.
static inline uint8_t awayParkDirectionFrom293Pure(const uint8_t *data, uint8_t dlc) {
  if (!data || dlc < 8) return 0;
  return (uint8_t)((data[3] >> 4) & 0x0Fu);
}

// PARK_pscVehSlot (0x24E): byte0 low 2 bits = selected slot type.
// 0 左平行 / 1 左垂直 / 2 右平行 / 3 右垂直；其余值表示没选好。
// SizeX/SizeY 在 byte6/byte7；没车位时常为 254/255，这里做最小合法性检查。
static inline bool awayParkSlotTypeFrom24EPure(const uint8_t *data, uint8_t dlc,
                                               uint8_t *typeOut) {
  if (!data || dlc < 8 || !typeOut) return false;
  const uint8_t type = (uint8_t)(data[0] & 0x03u);
  const uint8_t sizeX = data[6];
  const uint8_t sizeY = data[7];
  if (sizeX == 0u || sizeY == 0u || sizeX >= 0xFEu || sizeY >= 0xFEu) return false;
  *typeOut = type;
  return true;
}

static inline uint8_t awayParkDirectionFromSlotTypePure(uint8_t slotType) {
  return slotType <= 3u ? (uint8_t)(slotType + 1u) : 0u;
}

static inline bool awayParkApply293Pure(uint8_t *data, uint8_t dlc,
                                        uint8_t request,
                                        uint8_t direction = 0u) {
  if (!data || dlc < 8) return false;
  uint8_t field;
  if (request == AWAY_PARK_REQ_BEGIN_PURE) {
    // 原车已经给出 1..4 方向时，保留原车方向；没有方向才用参考固件的开始码 12。
    field = (direction >= 1u && direction <= 4u) ? direction : 12u;
  } else if (request == AWAY_PARK_REQ_ABORT_PURE) {
    field = 7u;
  } else {
    return false;
  }
  data[3] = (uint8_t)((data[3] & 0x0Fu) | (uint8_t)((field & 0x0Fu) << 4));
  const uint8_t counter = (uint8_t)(((data[6] >> 4) + 1u) & 0x0Fu);
  data[6] = (uint8_t)((data[6] & 0x0Fu) | (uint8_t)(counter << 4));
  data[7] = teslaAdditiveChecksumPure(AWAY_PARK_CHASSIS_ID_PURE, data);
  return true;
}

static inline uint8_t awayParkRequestFrom293Pure(const uint8_t *data, uint8_t dlc) {
  if (!data || dlc < 8) return 0xFFu;
  return awayParkDirectionFrom293Pure(data, dlc);
}

// ── 0x399 DAS_status 可配置位解码 ────────────────────────────────────
// 默认 24/25/26 与旧函数完全等价；位置按 LSB-first 编号（bit = byte*8 + bitInByte）。
struct AwayParkDasBitsPure {
  uint8_t readyBit;
  uint8_t parkedBit;
  uint8_t waitBrakeBit;
};

static inline AwayParkDasBitsPure awayParkDasBitsDefaultPure() {
  AwayParkDasBitsPure bits;
  bits.readyBit = AWAY_PARK_DAS_BIT_READY_DEFAULT_PURE;
  bits.parkedBit = AWAY_PARK_DAS_BIT_PARKED_DEFAULT_PURE;
  bits.waitBrakeBit = AWAY_PARK_DAS_BIT_WAIT_BRAKE_DEFAULT_PURE;
  return bits;
}

static inline bool awayParkDasBitsValidPure(uint8_t readyBit, uint8_t parkedBit,
                                            uint8_t waitBrakeBit) {
  if (readyBit >= 64u || parkedBit >= 64u || waitBrakeBit >= 64u) return false;
  if (readyBit == parkedBit || readyBit == waitBrakeBit ||
      parkedBit == waitBrakeBit) return false;
  return true;
}

static inline bool awayParkDasBitPure(const uint8_t *data, uint8_t dlc, uint8_t bit) {
  if (!data || bit >= 64u) return false;
  if ((uint8_t)(bit / 8u) >= dlc) return false;
  return (data[bit / 8u] & (uint8_t)(1u << (bit & 7u))) != 0u;
}

static inline void awayParkDecodeDasBitsPure(
    const uint8_t *data, uint8_t dlc,
    uint8_t readyBit, uint8_t parkedBit, uint8_t waitBrakeBit,
    bool *readyOut, bool *parkedOut, bool *waitBrakeOut) {
  const bool ready = awayParkDasBitPure(data, dlc, readyBit);
  const bool parked = awayParkDasBitPure(data, dlc, parkedBit);
  const bool waitBrake = awayParkDasBitPure(data, dlc, waitBrakeBit);
  if (readyOut) *readyOut = ready;
  if (parkedOut) *parkedOut = parked;
  if (waitBrakeOut) *waitBrakeOut = waitBrake;
}

static inline bool awayParkReadyBitPure(const uint8_t *data, uint8_t dlc) {
  if (!data || dlc < 4) return false;
  return (data[3] & 0x01u) != 0u;  // bit 24 DAS_autoparkReady
}

static inline bool awayParkParkedBitPure(const uint8_t *data, uint8_t dlc) {
  if (!data || dlc < 4) return false;
  return (data[3] & 0x02u) != 0u;  // bit 25 DAS_autoParked
}

static inline bool awayParkWaitBrakeBitPure(const uint8_t *data, uint8_t dlc) {
  if (!data || dlc < 4) return false;
  return (data[3] & 0x04u) != 0u;  // bit 26 DAS_autoparkWaitingForBrake
}
// 2026-12-19: added awayParkSustainPure (WAIT_EXIT/COUNTDOWN no longer requires ready).
