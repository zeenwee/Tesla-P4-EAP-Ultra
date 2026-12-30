#pragma once
#include <stdint.h>

// FSD 视觉与 AP 共存的注入策略（纯逻辑，可宿主测试）。
//
// 背景（来源：上游同源工程 flipper-tesla-fsd 的 README「AP-First 模式」与
// fsd_logic/fsd_handler.c）：
//   Tesla 2026.14.x 固件新增 preflight 检查 —— 只要总线上「CAN 注入正在进行」
//   就挡下 AP/TACC 接管。上游的对策是 AP-First：AP 接管之前不写 0x3FD，
//   等 DAS 报出接管态之后再注入。
//
// 本工程再叠加一条保护：AP 在接管后进入 abort(8/9) 时立刻停止注入，
// 避免反复喂 abort 把方向盘打断。

// DAS_autopilotState：0x399（Chassis CAN B）d[0] 低 4 位。
//   0=DISABLED 1=UNAVAILABLE 2=AVAILABLE（已提供，未接管）
//   3=ACTIVE_NOMINAL（第一个真正接管态）4=ACTIVE_RESTRICTED 5=ACTIVE_NAV
//   6=ACTIVE_FSD 8=ABORTING 9=ABORTED 14=FAULT
// 取值定义与上游 flipper-tesla-fsd fsd_logic/fsd_handler.h 的 DAS_APSTATE_* 一致。
static constexpr uint8_t FSD_APSTATE_DISABLED_PURE = 0u;
static constexpr uint8_t FSD_APSTATE_UNAVAILABLE_PURE = 1u;
static constexpr uint8_t FSD_APSTATE_AVAILABLE_PURE = 2u;
static constexpr uint8_t FSD_APSTATE_ENGAGED_PURE = 3u;
static constexpr uint8_t FSD_APSTATE_ABORTING_PURE = 8u;
static constexpr uint8_t FSD_APSTATE_ABORTED_PURE = 9u;

// 注入策略
static constexpr uint8_t FSD_AP_POLICY_ALWAYS_PURE = 0u;           // 3can 原版：一直改写
static constexpr uint8_t FSD_AP_POLICY_AP_FIRST_PURE = 1u;         // 接管后再改写
static constexpr uint8_t FSD_AP_POLICY_AP_FIRST_MINIMAL_PURE = 2u; // 接管瞬间改写一小段
static constexpr uint8_t FSD_AP_POLICY_MAX_PURE = 2u;

// AP 接管后至少稳定这么久才允许注入（上游 AP_FIRST_STABLE_MS = 1000 ms）。
static constexpr uint32_t FSD_AP_FIRST_STABLE_MS_PURE = 1000u;
// 最小注入模式：接管后只改写这么长一段时间，随后停手直到车端退出接管。
static constexpr uint32_t FSD_AP_MINIMAL_INJECT_MS_PURE = 500u;
// 注入后多久内出现 abort 就认定「这次 abort 是注入惹的」，此后不再注入。
static constexpr uint32_t FSD_ABORT_SUSPECT_MS_PURE = 3000u;

struct FsdApPolicyState {
  uint8_t policy = FSD_AP_POLICY_AP_FIRST_PURE;
  bool dasValid = false;
  uint8_t dasState = FSD_APSTATE_DISABLED_PURE;
  uint32_t unstableMs = 0;     // 最近一次「AP 未接管」的时刻（也是接管时刻的近似）
  uint32_t lastInjectMs = 0;   // 最近一次真正改写的时刻
  bool injectSeen = false;     // lastInjectMs 是否有效
  bool abortLatched = false;   // 本次接管见过 abort
  bool injectionSuspected = false; // 疑似注入诱发 abort（跨接管保持，需人工复位）
  uint32_t abortCount = 0;     // 累计观测到的 abort 次数
};

static inline bool fsdApPolicyValidPure(uint8_t policy) {
  return policy <= FSD_AP_POLICY_MAX_PURE;
}

static inline bool fsdApEngagedPure(uint8_t state) {
  return state >= FSD_APSTATE_ENGAGED_PURE && state <= 6u;
}

static inline bool fsdApAbortingPure(uint8_t state) {
  return state == FSD_APSTATE_ABORTING_PURE || state == FSD_APSTATE_ABORTED_PURE;
}

// 人工复位：清掉 abort 锁与「疑似注入」判定（开关 FSD 视觉 / 换策略时调用）。
static inline void fsdApPolicyClearLatchesPure(FsdApPolicyState &s) {
  s.abortLatched = false;
  s.injectionSuspected = false;
  s.injectSeen = false;
  s.lastInjectMs = 0;
}

// 换策略：改策略并复位运行态，但保留已有的 DAS 画面（不必等下一帧 0x399）。
static inline void fsdApPolicySetPure(FsdApPolicyState &s, uint8_t policy) {
  s.policy = fsdApPolicyValidPure(policy) ? policy : FSD_AP_POLICY_AP_FIRST_PURE;
  fsdApPolicyClearLatchesPure(s);
}

// RX 侧：每收到一帧可信的 DAS 状态就调用一次。
static inline void fsdApPolicyObservePure(FsdApPolicyState &s, bool dasValid,
                                          uint8_t dasState, uint32_t nowMs) {
  if (!dasValid) {
    const bool wasValid = s.dasValid;
    s.dasValid = false;
    s.abortLatched = false;
    if (!wasValid) {
      s.unstableMs = nowMs;
      s.injectionSuspected = false;
    }
    return;
  }
  if (!s.dasValid) {
    // 刚拿到第一份可信状态：接管时刻未知，按「现在」起算。
    s.unstableMs = nowMs;
    s.abortLatched = false;
  }
  s.dasValid = true;
  s.dasState = dasState;
  if (dasState < FSD_APSTATE_ENGAGED_PURE) {
    // AP 未接管：稳定计时起点，并给 burst 预算重新武装。
    s.unstableMs = nowMs;
    s.abortLatched = false;
  } else if (fsdApAbortingPure(dasState)) {
    s.abortLatched = true;
    s.abortCount++;
    if (s.injectSeen &&
        (uint32_t)(nowMs - s.lastInjectMs) <= FSD_ABORT_SUSPECT_MS_PURE) {
      // abort 紧跟在注入之后 —— 高度怀疑是注入把车端踢出了接管。
      // 锁到人工复位为止，避免「接管→注入→退出→再接管」的死循环。
      s.injectionSuspected = true;
    }
  }
}

// TX 侧：此刻允不允许改写 0x3FD。
static inline bool fsdApPolicyAllowsPure(const FsdApPolicyState &s, uint32_t nowMs) {
  if (s.policy == FSD_AP_POLICY_ALWAYS_PURE) return true;
  if (!s.dasValid) return false;          // 没有 AP 状态就不猜，宁可不注入
  if (s.injectionSuspected) return false; // 疑似注入诱发过 abort，锁住
  if (s.abortLatched) return false;       // 本次接管已经 abort 过
  if (s.dasState < FSD_APSTATE_ENGAGED_PURE) return false; // AP 还没接管
  const uint32_t sinceEngage = (uint32_t)(nowMs - s.unstableMs);
  if (s.policy == FSD_AP_POLICY_AP_FIRST_MINIMAL_PURE) {
    // 最小注入：只接管瞬间这一小段，之后停手。
    return sinceEngage <= FSD_AP_MINIMAL_INJECT_MS_PURE;
  }
  return sinceEngage >= FSD_AP_FIRST_STABLE_MS_PURE;
}

// 记录一次真正的改写（用于 abort 归因）。
static inline void fsdApPolicyNoteInjectPure(FsdApPolicyState &s, uint32_t nowMs) {
  s.lastInjectMs = nowMs;
  s.injectSeen = true;
}

// ── Lane Graph ─────────────────────────────────────────────────────
// UI_showLaneGraph：0x3FD MUX1 bit45 —— 「非 FSD 层级显示车道可视化」。
// 它和 UI_enableFullSelfDriving（mux0 bit46）是两个独立信号：
// 只影响 UI 画面，不声明「FSD 已接管」，所以不会把车端推进 FSD 状态机，
// 也就不会像 FSD 使能位那样挡下 AP 接管。
// 来源：上游 flipper-tesla-fsd 的 "Lane Graph"（beta，未上车验证）。
static constexpr uint8_t FSD_LANE_GRAPH_BIT_PURE = 45u;

// 返回 true 表示确实改写了（false = 已经是 1，不需要再发一帧）。
static inline bool fsdLaneGraphApplyPure(uint8_t *data) {
  if (!data) return false;
  const uint8_t index = (uint8_t)(FSD_LANE_GRAPH_BIT_PURE >> 3);
  const uint8_t mask = (uint8_t)(1u << (FSD_LANE_GRAPH_BIT_PURE & 7u));
  if (data[index] & mask) return false;
  data[index] |= mask;
  return true;
}

// 面板用：当前是否处于「被 abort 锁住」的状态（无论锁在本次接管还是跨接管）。
static inline bool fsdApPolicySuppressedPure(const FsdApPolicyState &s) {
  return s.injectionSuspected || s.abortLatched;
}
