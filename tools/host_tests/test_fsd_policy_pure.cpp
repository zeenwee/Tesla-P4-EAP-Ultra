// FSD 注入策略宿主回归：直接跑固件里同一份 fsd_ap_policy_pure.h。
// 把「开着 FSD 视觉也能起 AP」这条逻辑在宿主上真跑一遍（移植自 2can 的
// tests/fsd_policy_fixture.cpp，场景逐条保留并补两条人工复位/非法策略用例）。
//
// 场景覆盖：
//   always        始终注入（原版）不受 AP 状态影响
//   preEngage     AP 接管之前不放行（含 1<->2 抖动）
//   apFirst       接管并稳定 1 s 之后才放行
//   minimal       只在接管瞬间放行一小段（500 ms）
//   abort         abort 后停手，疑似注入诱发时锁到人工复位
//   reset         人工复位（开关 FSD 视觉 / 换策略）后恢复
//   noPicture     没有 DAS 画面时一律不注入
//   laneGraph     UI_showLaneGraph = 0x3FD MUX1 bit45（byte5 bit5）改写
//   setPolicy     换策略复位运行态、保留 DAS 画面；非法策略值回退 AP 优先
#include <cstdint>
#include <cstdio>
#include "../../P4-CAN-Universal-v3.29.3/fsd_ap_policy_pure.h"

static int checks = 0, failures = 0;
#define CHECK(x) do { ++checks; if (!(x)) { ++failures; std::printf("FAIL %d: %s\n", __LINE__, #x); } } while (0)

// 把 DAS 空闲态（AP 已提供但未接管）喂一段时间。
static void feedIdle(FsdApPolicyState &s, uint32_t untilMs) {
  for (uint32_t t = 0; t <= untilMs; t += 100) {
    fsdApPolicyObservePure(s, true, FSD_APSTATE_AVAILABLE_PURE, t);
  }
}

static void scenarioAlways() {
  FsdApPolicyState s;
  s.policy = FSD_AP_POLICY_ALWAYS_PURE;
  CHECK(fsdApPolicyAllowsPure(s, 0));
  fsdApPolicyObservePure(s, false, 0u, 1000);
  CHECK(fsdApPolicyAllowsPure(s, 1000));
  feedIdle(s, 2000);
  CHECK(fsdApPolicyAllowsPure(s, 2000));
}

static void scenarioPreEngage() {
  FsdApPolicyState s;
  s.policy = FSD_AP_POLICY_AP_FIRST_PURE;
  feedIdle(s, 3000);
  CHECK(!fsdApPolicyAllowsPure(s, 3000));
  // 上游实测：AP 关闭时 DAS 会在 1<->2 之间抖动，不能被当成接管。
  fsdApPolicyObservePure(s, true, FSD_APSTATE_UNAVAILABLE_PURE, 3100);
  fsdApPolicyObservePure(s, true, FSD_APSTATE_AVAILABLE_PURE, 3200);
  CHECK(!fsdApPolicyAllowsPure(s, 3200));
  CHECK(!fsdApPolicyAllowsPure(s, 9000));
}

static void scenarioApFirst() {
  FsdApPolicyState s;
  s.policy = FSD_AP_POLICY_AP_FIRST_PURE;
  feedIdle(s, 2000);
  fsdApPolicyObservePure(s, true, FSD_APSTATE_ENGAGED_PURE, 2100);
  CHECK(!fsdApPolicyAllowsPure(s, 2100));
  CHECK(!fsdApPolicyAllowsPure(s, 2900));
  CHECK(fsdApPolicyAllowsPure(s, 3100));
  CHECK(fsdApPolicyAllowsPure(s, 5000));
}

static void scenarioMinimal() {
  FsdApPolicyState s;
  s.policy = FSD_AP_POLICY_AP_FIRST_MINIMAL_PURE;
  feedIdle(s, 2000);
  fsdApPolicyObservePure(s, true, FSD_APSTATE_ENGAGED_PURE, 2100);
  CHECK(fsdApPolicyAllowsPure(s, 2100));
  CHECK(fsdApPolicyAllowsPure(s, 2400));
  CHECK(!fsdApPolicyAllowsPure(s, 2700));
  CHECK(!fsdApPolicyAllowsPure(s, 9000));
}

static void scenarioAbort() {
  FsdApPolicyState s;
  s.policy = FSD_AP_POLICY_AP_FIRST_PURE;
  feedIdle(s, 2000);
  fsdApPolicyObservePure(s, true, FSD_APSTATE_ENGAGED_PURE, 2100);
  CHECK(fsdApPolicyAllowsPure(s, 3100));
  fsdApPolicyNoteInjectPure(s, 3100);
  fsdApPolicyObservePure(s, true, FSD_APSTATE_ABORTING_PURE, 3300);
  CHECK(!fsdApPolicyAllowsPure(s, 3300));
  CHECK(fsdApPolicySuppressedPure(s));
  CHECK(s.abortCount == 1u);
  // 干净退出接管：本次接管的锁解除，但「疑似注入诱发 abort」保持锁定。
  fsdApPolicyObservePure(s, true, FSD_APSTATE_AVAILABLE_PURE, 3500);
  CHECK(!s.abortLatched);
  CHECK(s.injectionSuspected);
  fsdApPolicyObservePure(s, true, FSD_APSTATE_ENGAGED_PURE, 3600);
  CHECK(!fsdApPolicyAllowsPure(s, 4600));
}

static void scenarioReset() {
  FsdApPolicyState s;
  s.policy = FSD_AP_POLICY_AP_FIRST_PURE;
  feedIdle(s, 2000);
  fsdApPolicyObservePure(s, true, FSD_APSTATE_ENGAGED_PURE, 2100);
  CHECK(fsdApPolicyAllowsPure(s, 3100));
  fsdApPolicyNoteInjectPure(s, 3100);
  fsdApPolicyObservePure(s, true, FSD_APSTATE_ABORTED_PURE, 3300);
  CHECK(!fsdApPolicyAllowsPure(s, 3300));
  // 人工复位 = 换策略（面板上开关 FSD 视觉也走同一条复位路径）。
  fsdApPolicySetPure(s, FSD_AP_POLICY_AP_FIRST_PURE);
  CHECK(!s.injectionSuspected);
  CHECK(!s.abortLatched);
  feedIdle(s, 4000);
  fsdApPolicyObservePure(s, true, FSD_APSTATE_ENGAGED_PURE, 4100);
  CHECK(fsdApPolicyAllowsPure(s, 5100));
}

static void scenarioNoPicture() {
  FsdApPolicyState s;
  s.policy = FSD_AP_POLICY_AP_FIRST_PURE;
  CHECK(!fsdApPolicyAllowsPure(s, 0));
  fsdApPolicyObservePure(s, false, 0u, 1000);
  CHECK(!fsdApPolicyAllowsPure(s, 5000));
  CHECK(!fsdApPolicyValidPure(3));
  CHECK(fsdApPolicyValidPure(FSD_AP_POLICY_AP_FIRST_MINIMAL_PURE));
}

static void scenarioLaneGraph() {
  // UI_showLaneGraph = 0x3FD MUX1 bit45 → byte5 的 bit5（0x20）。
  uint8_t frame[8] = {0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08};
  CHECK(fsdLaneGraphApplyPure(frame));
  CHECK(frame[5] == 0x26);
  CHECK(frame[0] == 0x01 && frame[1] == 0x02 && frame[2] == 0x03 &&
        frame[3] == 0x04 && frame[4] == 0x05 && frame[6] == 0x07 && frame[7] == 0x08);
  CHECK(!fsdLaneGraphApplyPure(frame));
  uint8_t other[8] = {0, 0, 0, 0, 0, 0, 0, 0};
  CHECK(fsdLaneGraphApplyPure(other));
  CHECK(other[5] == 0x20);
  CHECK(!fsdLaneGraphApplyPure(nullptr));
}

static void scenarioSetPolicy() {
  FsdApPolicyState s;
  s.policy = FSD_AP_POLICY_AP_FIRST_PURE;
  feedIdle(s, 2000);
  fsdApPolicyObservePure(s, true, FSD_APSTATE_ENGAGED_PURE, 2100);
  CHECK(fsdApPolicyAllowsPure(s, 3100));
  fsdApPolicyNoteInjectPure(s, 3100);
  fsdApPolicyObservePure(s, true, FSD_APSTATE_ABORTING_PURE, 3300);
  CHECK(s.injectionSuspected && s.abortLatched);
  // 换策略：清运行态锁，但保留已有的 DAS 画面（不必等下一帧 0x399）。
  fsdApPolicySetPure(s, FSD_AP_POLICY_ALWAYS_PURE);
  CHECK(s.policy == FSD_AP_POLICY_ALWAYS_PURE);
  CHECK(!s.injectionSuspected && !s.abortLatched);
  CHECK(s.dasValid && s.dasState == FSD_APSTATE_ABORTING_PURE);
  CHECK(fsdApPolicyAllowsPure(s, 3300));
  // 非法策略值回退 AP 优先（FSD_AP_POLICY_AP_FIRST_PURE）。
  fsdApPolicySetPure(s, 9u);
  CHECK(s.policy == FSD_AP_POLICY_AP_FIRST_PURE);
  // 人工复位只清锁，不清策略与 DAS 画面。
  fsdApPolicyClearLatchesPure(s);
  CHECK(!fsdApPolicySuppressedPure(s));
  CHECK(s.policy == FSD_AP_POLICY_AP_FIRST_PURE);
}

int main() {
  scenarioAlways();
  scenarioPreEngage();
  scenarioApFirst();
  scenarioMinimal();
  scenarioAbort();
  scenarioReset();
  scenarioNoPicture();
  scenarioLaneGraph();
  scenarioSetPolicy();
  std::printf("fsd policy pure checks=%d failures=%d\n", checks, failures);
  return failures ? 1 : 0;
}
