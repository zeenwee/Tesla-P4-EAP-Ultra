// Host-side unit tests for away_park_pure.h / away_park_simulation_pure.h.
// Compile with MSVC or any C++17 host compiler.
#include <cstdio>
#include <cstring>
#include <cstdint>

#include "../../P4-CAN-Universal-v3.29.3/away_park_pure.h"
#include "../../P4-CAN-Universal-v3.29.3/away_park_simulation_pure.h"

static int g_checks = 0;
static int g_failures = 0;

#define CHECK(cond) do { \
  ++g_checks; \
  if (!(cond)) { \
    ++g_failures; \
    std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
  } \
} while (0)

static uint8_t checksum293(const uint8_t *d) {
  uint16_t s = (uint16_t)((AWAY_PARK_CHASSIS_ID_PURE >> 8) + (AWAY_PARK_CHASSIS_ID_PURE & 0xFFu));
  for (int i = 0; i < 7; ++i) s += d[i];
  return (uint8_t)s;
}

static void test293() {
  uint8_t d[8] = {0x11, 0x22, 0x33, 0x04, 0x55, 0x66, 0x03, 0x00};
  uint8_t orig[8];
  memcpy(orig, d, 8);
  CHECK(awayParkDirectionFrom293Pure(d, 8) == 0u);
  // BEGIN without direction -> code 12
  CHECK(awayParkApply293Pure(d, 8, AWAY_PARK_REQ_BEGIN_PURE, 0u));
  CHECK(((d[3] >> 4) & 0x0F) == 12u);
  CHECK((d[3] & 0x0F) == (orig[3] & 0x0F));
  CHECK(((d[6] >> 4) & 0x0F) == 1u);  // orig byte6 high nibble = 0 -> 1
  CHECK(d[7] == checksum293(d));
  CHECK(awayParkDirectionFrom293Pure(d, 8) == 12u);

  // BEGIN with existing direction 3 preserved
  memcpy(d, orig, 8);
  CHECK(awayParkApply293Pure(d, 8, AWAY_PARK_REQ_BEGIN_PURE, 3u));
  CHECK(((d[3] >> 4) & 0x0F) == 3u);
  CHECK(d[7] == checksum293(d));

  // ABORT writes 7 and increments counter nibble wrap 0xF -> 0x0
  uint8_t e[8] = {0, 0, 0, 0x20, 0, 0, 0xF0, 0};
  CHECK(awayParkApply293Pure(e, 8, AWAY_PARK_REQ_ABORT_PURE));
  CHECK(((e[3] >> 4) & 0x0F) == 7u);
  CHECK(((e[6] >> 4) & 0x0F) == 0u);
  CHECK(e[7] == checksum293(e));

  // invalid request rejected, short dlc rejected
  uint8_t bad[8] = {};
  CHECK(!awayParkApply293Pure(bad, 8, AWAY_PARK_REQ_NONE_PURE));
  CHECK(!awayParkApply293Pure(bad, 7, AWAY_PARK_REQ_BEGIN_PURE));
  CHECK(awayParkRequestFrom293Pure(bad, 7) == 0xFFu);
}

static void test24E() {
  uint8_t slot = 255;
  uint8_t d[8] = {0x02, 0, 0, 0, 0, 0, 40, 60};
  CHECK(awayParkSlotTypeFrom24EPure(d, 8, &slot));
  CHECK(slot == 2u);
  CHECK(awayParkDirectionFromSlotTypePure(slot) == 3u);
  CHECK(!awayParkSlotTypeFrom24EPure(d, 7, &slot));
  uint8_t noSlot[8] = {0, 0, 0, 0, 0, 0, 0xFE, 60};
  CHECK(!awayParkSlotTypeFrom24EPure(noSlot, 8, &slot));
  noSlot[6] = 40; noSlot[7] = 0xFF;
  CHECK(!awayParkSlotTypeFrom24EPure(noSlot, 8, &slot));
  noSlot[6] = 0; noSlot[7] = 60;
  CHECK(!awayParkSlotTypeFrom24EPure(noSlot, 8, &slot));
  CHECK(awayParkDirectionFromSlotTypePure(5) == 0u);
  CHECK(awayParkDirectionFromSlotTypePure(0) == 1u);
}

static void testDasBits() {
  uint8_t d[4] = {0, 0, 0, (uint8_t)(1 << 0 | 1 << 1 | 1 << 2)};
  CHECK(awayParkReadyBitPure(d, 4));
  CHECK(awayParkParkedBitPure(d, 4));
  CHECK(awayParkWaitBrakeBitPure(d, 4));
  bool r = false, p = false, w = false;
  awayParkDecodeDasBitsPure(d, 4, 24, 25, 26, &r, &p, &w);
  CHECK(r && p && w);
  // default compatibility
  CHECK(awayParkDasBitPure(d, 4, 24));
  CHECK(!awayParkDasBitPure(d, 3, 24));   // dlc too short
  CHECK(!awayParkDasBitPure(d, 4, 64));   // invalid bit
  // custom bits: ready bit8, parked bit9, wait bit10
  uint8_t c[8] = {};
  c[1] = (uint8_t)(1 << 0 | 1 << 2);
  awayParkDecodeDasBitsPure(c, 8, 8, 9, 10, &r, &p, &w);
  CHECK(r);
  CHECK(!p);
  CHECK(w);
  // validation
  CHECK(awayParkDasBitsValidPure(24, 25, 26));
  CHECK(awayParkDasBitsValidPure(0, 1, 63));
  CHECK(!awayParkDasBitsValidPure(24, 24, 26));
  CHECK(!awayParkDasBitsValidPure(64, 25, 26));
  CHECK(awayParkDasBitsValidPure(24, 25, 63));
  AwayParkDasBitsPure def = awayParkDasBitsDefaultPure();
  CHECK(def.readyBit == 24 && def.parkedBit == 25 && def.waitBrakeBit == 26);
}

static void testStateAndGates() {
  CHECK(awayParkStatePure(true, true, false, AWAY_PARK_PHASE_IDLE, false) == 1u);
  CHECK(awayParkStatePure(false, true, false, AWAY_PARK_PHASE_IDLE, false) == 15u);
  CHECK(awayParkStatePure(true, true, true, AWAY_PARK_PHASE_IDLE, false) == 4u);
  CHECK(awayParkStatePure(true, false, false, AWAY_PARK_PHASE_PARKING, false) == 3u);
  CHECK(awayParkStatePure(true, true, false, AWAY_PARK_PHASE_ABORTING, false) == 6u);
  CHECK(awayParkPhaseActivePure(AWAY_PARK_PHASE_PARKING));
  CHECK(!awayParkPhaseActivePure(AWAY_PARK_PHASE_DONE));
  CHECK(awayParkPhaseTerminalPure(AWAY_PARK_PHASE_DONE));
  CHECK(awayParkPhaseTerminalPure(AWAY_PARK_PHASE_FAULT));

  // B1: 总开关常开仅授权；IDLE / DONE / FAULT 不注入，进入会话相位后才注入。
  CHECK(!awayParkSimulationGatePure(true, true, AWAY_PARK_PHASE_IDLE, false));
  CHECK(awayParkSimulationGatePure(true, true, AWAY_PARK_PHASE_WAIT_EXIT, false));
  CHECK(awayParkSimulationGatePure(true, true, AWAY_PARK_PHASE_COUNTDOWN, false));
  CHECK(awayParkSimulationGatePure(true, true, AWAY_PARK_PHASE_ARMED, false));
  CHECK(awayParkSimulationGatePure(true, true, AWAY_PARK_PHASE_PARKING, false));
  CHECK(awayParkSimulationGatePure(true, true, AWAY_PARK_PHASE_ABORTING, false));
  CHECK(!awayParkSimulationGatePure(false, true, AWAY_PARK_PHASE_PARKING, false));
  CHECK(!awayParkSimulationGatePure(true, false, AWAY_PARK_PHASE_PARKING, false));
  CHECK(!awayParkSimulationGatePure(true, true, AWAY_PARK_PHASE_DONE, false));
  CHECK(!awayParkSimulationGatePure(true, true, AWAY_PARK_PHASE_FAULT, false));
  CHECK(!awayParkSimulationGatePure(true, true, AWAY_PARK_PHASE_PARKING, true));
  CHECK(!awayParkSimulationGatePure(true, true, AWAY_PARK_PHASE_IDLE, true));
  CHECK(awayParkInjectionPhasePure(AWAY_PARK_PHASE_WAIT_EXIT));
  CHECK(awayParkInjectionPhasePure(AWAY_PARK_PHASE_COUNTDOWN));
  CHECK(!awayParkInjectionPhasePure(AWAY_PARK_PHASE_IDLE));
  CHECK(!awayParkInjectionPhasePure(AWAY_PARK_PHASE_DONE));

  // 自动注入触发条件
  CHECK(awayParkAutoTriggerReadyPure(true, true, true, false, true, true, 0));
  CHECK(awayParkAutoTriggerReadyPure(true, true, true, false, true, true, 3));
  CHECK(!awayParkAutoTriggerReadyPure(false, true, true, false, true, true, 1));
  CHECK(!awayParkAutoTriggerReadyPure(true, false, true, false, true, true, 1));
  CHECK(!awayParkAutoTriggerReadyPure(true, true, false, false, true, true, 1));
  CHECK(!awayParkAutoTriggerReadyPure(true, true, true, true, true, true, 1));
  CHECK(!awayParkAutoTriggerReadyPure(true, true, true, false, false, true, 1));
  CHECK(!awayParkAutoTriggerReadyPure(true, true, true, false, true, false, 1));
  CHECK(!awayParkAutoTriggerReadyPure(true, true, true, false, true, true, 4));

  // 2026-12-19：本车无 0x24E 车位帧 → 手动确认车位（界面「已选好车位」按钮 / 方向盘确认键）。
  // awayParkAutoTriggerReadyExPure(..., slotEverValid, slotManualConfirm)
  CHECK(!awayParkAutoTriggerReadyExPure(true, true, true, false, true, false, 0xFF, false, false));
  CHECK(awayParkAutoTriggerReadyExPure(true, true, true, false, true, false, 0xFF, false, true));   // 手动确认 → 可触发
  CHECK(!awayParkAutoTriggerReadyExPure(true, true, false, false, true, false, 0xFF, false, true));
  CHECK(!awayParkAutoTriggerReadyExPure(true, true, true, true, true, false, 0xFF, false, true));
  CHECK(!awayParkAutoTriggerReadyExPure(true, true, true, false, false, false, 0xFF, false, true));
  CHECK(awayParkAutoTriggerReadyExPure(true, true, true, false, true, true, 2, true, false));        // 0x24E 合法车位
  CHECK(!awayParkAutoTriggerReadyExPure(true, true, true, false, true, false, 2, true, false));
  // 显示判据：0x24E 合法 或 手动确认
  CHECK(awayParkSlotSelectedPure(false, 0xFF, false, true));
  CHECK(!awayParkSlotSelectedPure(false, 0xFF, false, false));
  CHECK(awayParkSlotSelectedPure(true, 2, true, false));
  CHECK(awayParkSlotSelectedPure(false, 2, true, true));   // 手动确认 → 已选好

  // 方向盘确认键解析（0x3C2 mux1 页：左键 bits5-6 / 右键 bits12-13 / 滚轮 byte2、byte3 低6位有符号）
  // 开关值表：0=SNA 1=OFF 2=ON 3=FAULT —— 只有 ==2 才算按下。
  {
    uint8_t swc[8] = {0x29, 0x55, 0x00, 0x00, 0, 0, 0, 0x80};  // mux1, 左右键 OFF(1)
    CHECK(!awayParkSwcConfirmPure(swc, 8, AWAY_PARK_SWC_LEFT_PRESS_PURE));
    CHECK(!awayParkSwcConfirmPure(swc, 8, AWAY_PARK_SWC_RIGHT_PRESS_PURE));
    CHECK(!awayParkSwcConfirmPure(swc, 8, AWAY_PARK_SWC_SCROLL_UP_PURE));
    CHECK(!awayParkSwcConfirmPure(swc, 8, AWAY_PARK_SWC_SCROLL_DOWN_PURE));
    swc[0] = (uint8_t)((0x29 & ~0x60u) | (2u << 5));  // 左键 ON(2) → 0x49
    CHECK(awayParkSwcConfirmPure(swc, 8, AWAY_PARK_SWC_LEFT_PRESS_PURE));
    CHECK(!awayParkSwcConfirmPure(swc, 8, AWAY_PARK_SWC_RIGHT_PRESS_PURE));
    swc[0] = 0x29; swc[1] = (uint8_t)((0x55 & ~0x30u) | (2u << 4));  // 右键 ON(2) → 0x65
    CHECK(awayParkSwcConfirmPure(swc, 8, AWAY_PARK_SWC_RIGHT_PRESS_PURE));
    CHECK(!awayParkSwcConfirmPure(swc, 8, AWAY_PARK_SWC_LEFT_PRESS_PURE));
    swc[1] = 0x55; swc[2] = 0x04;  // 左滚轮 +4 → 上滑
    CHECK(awayParkSwcConfirmPure(swc, 8, AWAY_PARK_SWC_SCROLL_UP_PURE));
    CHECK(!awayParkSwcConfirmPure(swc, 8, AWAY_PARK_SWC_SCROLL_DOWN_PURE));
    swc[2] = 0; swc[3] = 0x3E;  // 右滚轮 -2 → 下滑
    CHECK(awayParkSwcConfirmPure(swc, 8, AWAY_PARK_SWC_SCROLL_DOWN_PURE));
    CHECK(!awayParkSwcConfirmPure(swc, 8, AWAY_PARK_SWC_SCROLL_UP_PURE));
    swc[0] = 0x28;  // 非 mux1 页 → 不认
    CHECK(!awayParkSwcConfirmPure(swc, 8, AWAY_PARK_SWC_SCROLL_DOWN_PURE));
  }

  // 原车车门帧解析
  {
    uint8_t d102Open[8] = {0x00, 0, 0, 0, 0, 0, 0, 0};
    uint8_t d102Closed[8] = {0x02, 0, 0, 0, 0, 0, 0, 0};
    uint8_t d102ClosedRear[8] = {0x12, 0, 0, 0, 0, 0, 0, 0};
    CHECK(!awayParkDoor102ClosedPure(d102Open, 8));
    CHECK(awayParkDoor102ClosedPure(d102Closed, 8));
    CHECK(awayParkDoor102ClosedPure(d102ClosedRear, 8));  // 高半字节后门不参与
    CHECK(!awayParkDoor102ClosedPure(d102Closed, 7));
    uint8_t d2e1Closed[8] = {0x08, 0, 0, 0, 0, 0, 0x00, 0};  // mux0(byte0&7==0)
    uint8_t d2e1Closure[8] = {0x08, 0, 0, 0, 0, 0, 0x02, 0};
    uint8_t d2e1Door[8] = {0x08, 0, 0, 0, 0, 0, 0x04, 0};
    uint8_t d2e1Other[8] = {0x08, 0, 0, 0, 0, 0, 0xF9, 0};
    uint8_t d2e1Mux1Closed[8] = {0x09, 0, 0, 0, 0, 0, 0x00, 0};  // 非 mux0
    uint8_t d2e1Mux1Bits[8] = {0x09, 0, 0, 0, 0, 0, 0x06, 0};
    CHECK(awayParkDoor2e1Mux0Pure(d2e1Closed, 8));
    CHECK(!awayParkDoor2e1Mux0Pure(d2e1Mux1Closed, 8));
    CHECK(awayParkDoor2e1ClosedPure(d2e1Closed, 8));
    CHECK(awayParkDoor2e1ClosedPure(d2e1Other, 8));
    CHECK(!awayParkDoor2e1ClosedPure(d2e1Closure, 8));
    CHECK(!awayParkDoor2e1ClosedPure(d2e1Door, 8));
    CHECK(!awayParkDoor2e1ClosedPure(d2e1Closed, 7));
    // 非 mux0 页即使 byte6 bit1/2 为 1 也不能判成“开门”，且模拟改写必须拒绝
    CHECK(!awayParkDoor2e1ClosedPure(d2e1Mux1Bits, 8));
    uint8_t mux1Copy[8];
    memcpy(mux1Copy, d2e1Mux1Bits, 8);
    CHECK(!awayParkSimulationApply2e1Pure(mux1Copy, 8, 7));
    CHECK(memcmp(mux1Copy, d2e1Mux1Bits, 8) == 0);
  }
  // 120s 注入会话超时
  CHECK(!awayParkSessionTimeoutDuePure(1000, 0));
  CHECK(!awayParkSessionTimeoutDuePure(1000 + AWAY_PARK_SESSION_TIMEOUT_MS_PURE - 1, 1000));
  CHECK(awayParkSessionTimeoutDuePure(1000 + AWAY_PARK_SESSION_TIMEOUT_MS_PURE, 1000));
  CHECK(awayParkSessionTimeoutDuePure(130001, 1000));
  CHECK(AWAY_PARK_COUNTDOWN_MS_PURE == 20000u);
  // 2026-12-26：倒计时秒数可配 3~60 秒，默认 20 秒
  CHECK(AWAY_PARK_COUNTDOWN_MIN_SEC_PURE == 3u);
  CHECK(AWAY_PARK_COUNTDOWN_MAX_SEC_PURE == 60u);
  CHECK(AWAY_PARK_COUNTDOWN_DEFAULT_SEC_PURE == 20u);
  CHECK(!awayParkCountdownSecValidPure(0u));
  CHECK(!awayParkCountdownSecValidPure(2u));
  CHECK(awayParkCountdownSecValidPure(3u));
  CHECK(awayParkCountdownSecValidPure(20u));
  CHECK(awayParkCountdownSecValidPure(60u));
  CHECK(!awayParkCountdownSecValidPure(61u));
  CHECK(!awayParkCountdownSecValidPure(255u));
  CHECK(AWAY_PARK_SESSION_TIMEOUT_MS_PURE == 120000u);

  CHECK(awayParkRetryIntervalMsPure(0) == AWAY_PARK_RESEND_INTERVAL_MS_PURE);
  CHECK(awayParkRetryIntervalMsPure(0) == 100u);
  CHECK(awayParkRetryIntervalMsPure(1) == 200u);
  CHECK(awayParkRetryIntervalMsPure(50) == AWAY_PARK_RETRY_MAX_MS_PURE);
  CHECK(awayParkRetryIntervalMsPure(50) == 400u);
  // 2026-12-16 实车抓包后放宽的阈值
  CHECK(AWAY_PARK_STOCK_FRESH_MS_PURE == 1200u);
  CHECK(AWAY_PARK_DAS_FRESH_MS_PURE == 1500u);
  CHECK(AWAY_PARK_SLOT_FRESH_MS_PURE == 1500u);
  CHECK(AWAY_PARK_CONDITION_LOST_GRACE_MS_PURE == 3500u);
  CHECK(awayParkTxStallDuePure(2000, 0, 0, false) == false);
  CHECK(awayParkTxStallDuePure(1501, 0, 0, true));
  CHECK(!awayParkTxStallDuePure(1500, 0, 0, true));
  CHECK(awayParkTxStallDuePure(3002, 0, 1500, true));
  CHECK(awayParkFaultFallbackDuePure(AWAY_PARK_FAULT_FALLBACK_MS_PURE, 0));
  CHECK(!awayParkFaultFallbackDuePure(AWAY_PARK_FAULT_FALLBACK_MS_PURE - 1, 0));
  CHECK(awayParkAbortTimeoutPure(1000, 0));
  CHECK(awayParkAbortTimeoutPure(1000, 999));
  CHECK(!awayParkAbortTimeoutPure(998, 999));
}

static void test30a() {
  uint8_t d[8] = {0x00, 0x11, 0x22, 0x33, 0x44, 0x55, 0x00, 0x00};
  d[7] = awayParkSimulationChecksum30aPure(d);
  uint8_t mod[8];
  memcpy(mod, d, 8);
  CHECK(awayParkSimulationApply30aPure(mod, 8, 7, true));
  CHECK((mod[0] & 0x07u) == 1u);          // seat occupied
  CHECK((mod[0] & 0x18u) == 0x08u);       // seatbelt latched
  CHECK(((mod[6] >> 4) & 0x0F) == 1u);    // counter incremented
  CHECK(mod[7] == awayParkSimulationChecksum30aPure(mod));
  // bad checksum rejected
  uint8_t bad[8];
  memcpy(bad, d, 8);
  bad[7] ^= 0x01;
  CHECK(!awayParkSimulationApply30aPure(bad, 8, 7, false));
  // dlc4 variant
  uint8_t d4[4] = {0x00, 0x11, 0x22, 0x00};
  d4[3] = awayParkSimulationChecksum30a4Pure(d4);
  CHECK(awayParkSimulationApply30aPure(d4, 4, 7, true));
  CHECK((d4[0] & 0x07u) == 1u && (d4[0] & 0x18u) == 0x08u);
  CHECK(d4[3] == awayParkSimulationChecksum30a4Pure(d4));
  CHECK(!awayParkSimulationApply30aPure(d4, 5, 7, false));
  // 2026-12-27 awayParkSimulationEncode30aPure：指定计数器（安全带保持周期补发用）
  CHECK(AWAY_PARK_SEAT_HOLD_30A_MS_PURE == 25u);
  uint8_t enc[8] = {0x00, 0x11, 0x22, 0x33, 0x44, 0x55, 0x30, 0x00};
  enc[7] = awayParkSimulationChecksum30aPure(enc);
  CHECK(awayParkSimulationEncode30aPure(enc, 8, 7, 0x0Au));
  CHECK((enc[0] & 0x07u) == 1u && (enc[0] & 0x18u) == 0x08u);
  CHECK(((enc[6] >> 4) & 0x0Fu) == 0x0Au && (enc[6] & 0x0Fu) == 0u);
  CHECK(enc[7] == awayParkSimulationChecksum30aPure(enc));
  CHECK(!awayParkSimulationEncode30aPure(enc, 5, 7, 1u));
  uint8_t enc4[4] = {0x00, 0x11, 0x22, 0x00};
  enc4[3] = awayParkSimulationChecksum30a4Pure(enc4);
  CHECK(awayParkSimulationEncode30aPure(enc4, 4, 7, 0x03u));
  CHECK(((enc4[2] >> 4) & 0x0Fu) == 3u);
  CHECK(enc4[3] == awayParkSimulationChecksum30a4Pure(enc4));
}

static void test3a1() {
  uint8_t d[8] = {0, 0, 0, 0, 0x03, 0, 0x12, 0};
  d[7] = awayParkSimulationChecksum3a1Pure(d);
  uint8_t mod[8];
  memcpy(mod, d, 8);
  CHECK(awayParkSimulationApply3a1Pure(mod, 8, 7, true));
  CHECK((mod[0] & 0x80u) != 0u);
  CHECK((mod[1] & 0x20u) == 0u);
  CHECK((mod[3] & 0x40u) != 0u);
  CHECK((mod[3] & 0x10u) == 0u);
  CHECK((mod[3] & 0x80u) != 0u);
  CHECK((mod[4] & 0x03u) == 0u);
  CHECK(((mod[6] >> 4) & 0x0F) == 2u);  // mux nibble 2 + counter 1 -> high nibble was 1 -> 2
  CHECK(mod[7] == awayParkSimulationChecksum3a1Pure(mod));
  // requires mux low nibble == 2
  uint8_t other[8] = {0, 0, 0, 0, 0, 0, 0x11, 0};
  other[7] = awayParkSimulationChecksum3a1Pure(other);
  CHECK(!awayParkSimulationApply3a1Pure(other, 8, 7, false));
}

static void test3c2() {
  // mux=0, byte6 low nibble: buckle=1(OFF), occupancy=1(OFF) -> 0x05
  uint8_t d[8] = {0x00, 0, 0, 0, 0, 0, 0x05, 0};
  CHECK(awayParkSimulationApply3c2Pure(d, 8, 7));
  CHECK((d[6] & 0x0Fu) == 0x0Au);  // buckle=2(ON) | occupancy=2(ON)<<2
  // already ON -> unchanged
  uint8_t same[8] = {0x00, 0, 0, 0, 0, 0, 0x0A, 0};
  CHECK(awayParkSimulationApply3c2Pure(same, 8, 7));
  CHECK(same[6] == 0x0A);
  // invalid mux / mask / dlc
  uint8_t badMux[8] = {0x01, 0, 0, 0, 0, 0, 0x05, 0};
  CHECK(!awayParkSimulationApply3c2Pure(badMux, 8, 7));
  uint8_t ok[8] = {0x00, 0, 0, 0, 0, 0, 0x05, 0};
  CHECK(!awayParkSimulationApply3c2Pure(ok, 8, 0));
  CHECK(!awayParkSimulationApply3c2Pure(ok, 7, 7));
}

static void test102And2e1() {
  uint8_t d[8] = {0x30, 0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77};
  CHECK(awayParkSimulationApply102Pure(d, 8, 7));
  CHECK(d[0] == 0x32);  // rear latch nibble (0x30) preserved, doorClosureStatusFront = 2 (CLOSED)
  CHECK((d[1] & 0xC0u) == 0x80u);  // frontLatchStatus bits14..17 压回 CLOSED(2)
  CHECK((d[2] & 0x03u) == 0x00u);
  CHECK((d[1] & 0x3Fu) == 0x11u && (d[2] & 0xFCu) == 0x20u && d[7] == 0x77);
  uint8_t closed[8] = {0x22, 0xB3, 0x48, 0x04, 0x90, 0x68, 0xA1, 0x09};
  CHECK(awayParkDoor102LatchClosedPure(closed, 8));
  CHECK(awayParkSimulationApply102Pure(closed, 8, 7));
  CHECK(closed[0] == 0x22 && closed[1] == 0xB3 && closed[2] == 0x48);
  // 实车开门帧：closure=1、latch=1（d1 0x33 / d2 0x49）→ 改写后两处都变回 CLOSED
  uint8_t open[8] = {0x21, 0x33, 0x49, 0x84, 0x90, 0x68, 0xA1, 0x09};
  CHECK(!awayParkDoor102LatchClosedPure(open, 8));
  CHECK(awayParkSimulationApply102Pure(open, 8, 7));
  CHECK(awayParkDoor102LatchClosedPure(open, 8));
  CHECK(!awayParkSimulationApply102Pure(open, 7, 7));
  CHECK(!awayParkSimulationApply102Pure(open, 8, 0));

  uint8_t e[8] = {0xA8, 0, 0, 0, 0, 0, 0xFF, 0x55};  // mux0(0xA8 & 7 == 0)
  CHECK(awayParkSimulationApply2e1Pure(e, 8, 7));
  CHECK(e[6] == 0xF9);  // clear bit1 (0x02) and bit2 (0x04)
  CHECK(e[0] == 0xA8 && e[7] == 0x55);
  uint8_t clear[8] = {0x08, 0, 0, 0, 0, 0, 0x01, 0};
  CHECK(awayParkSimulationApply2e1Pure(clear, 8, 7));
  CHECK(clear[6] == 0x01);
  CHECK(!awayParkSimulationApply2e1Pure(clear, 8, 0));
  CHECK(!awayParkSimulationApply2e1Pure(clear, 9, 7));
}

static void testHoldAndSustain() {
  // 实车 0x3A1：司机在座页 d6 低 4 位=2；开门离座页=0
  const uint8_t present[8] = {0xE8, 0x4E, 0x00, 0xCA, 0x00, 0x78, 0x62, 0xEE};
  const uint8_t absent[8] = {0x29, 0xFA, 0x40, 0x43, 0x3D, 0x00, 0xF0, 0xE7};
  CHECK(awayParkSimulation3a1PresentPagePure(present));
  CHECK(!awayParkSimulation3a1PresentPagePure(absent));
  // WAIT_EXIT/COUNTDOWN 持续条件不再要求 ready
  CHECK(awayParkSustainPure(true, false, true, true, false, false, 0xFF, 0xFF));
  CHECK(!awayParkSustainPure(false, false, true, true, false, false, 0xFF, 0xFF));
  CHECK(!awayParkSustainPure(true, true, true, true, false, false, 0xFF, 0xFF));
  CHECK(!awayParkSustainPure(true, false, false, true, false, false, 0xFF, 0xFF));
  CHECK(!awayParkSustainPure(true, false, true, false, false, false, 0xFF, 0xFF));
  // 有 0x24E 车位车型：车位过期/类型变化不满足持续条件
  CHECK(awayParkSustainPure(true, false, true, true, true, true, 1, 1));
  CHECK(!awayParkSustainPure(true, false, true, true, true, false, 1, 1));
  CHECK(!awayParkSustainPure(true, false, true, true, true, true, 2, 1));
}

int main() {
  test293();
  test24E();
  testDasBits();
  testStateAndGates();
  test30a();
  test3a1();
  test3c2();
  test102And2e1();
  testHoldAndSustain();
  std::printf("checks=%d failures=%d\n", g_checks, g_failures);
  return g_failures == 0 ? 0 : 1;
}
