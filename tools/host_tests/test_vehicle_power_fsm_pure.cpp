// Host-side pure logic tests for the vehicle power state machine.
// Covers T01-T22 and the video-scenario regressions (393 s sleep window,
// 372 stock config frames, LV_SHUTDOWN + 3.6 s closing frames, 32 min silence,
// 6.2 s / 7.29 s event gaps, millis wrap) using virtual time only.
#include <cstdint>
#include <cstdio>
#include <cstring>
#include "../../P4-CAN-Universal-v3.29.3/vehicle_power_fsm_pure.h"

static int checks = 0, failures = 0;
#define CHECK(x) do { ++checks; if (!(x)) { ++failures; \
  std::printf("FAIL %d: %s\n", __LINE__, #x); } } while (0)

// Construct mux1 page: data[0]=0x01 (statusIndex=1), data[1]=raw.
static VehiclePowerSample mkSample(uint8_t raw) {
  uint8_t d[8] = {0x01, (uint8_t)(raw & 0x1Fu), 0, 0, 0, 0, 0, 0};
  return vehiclePowerDecode2e1Pure(d, 8);
}

static void feed(VehiclePowerFsm &f, uint32_t t, uint8_t raw) {
  const VehiclePowerSample s = mkSample(raw);
  vehiclePowerOnSamplePure(f, t, s);
}

static void bootNormal(VehiclePowerFsm &f, uint32_t start) {
  vehiclePowerInitPure(f, start, false);
  vehiclePowerOnInitDonePure(f, start + 1u);
}

// Fresh boot -> first AWAKE -> WAKING -> second AWAKE -> ACTIVE.
static void bootToActive(VehiclePowerFsm &f, uint32_t start, uint32_t &t) {
  bootNormal(f, start);
  feed(f, start + 100u, 8);
  feed(f, start + 300u, 8);
  CHECK(f.state == VEH_POWER_ACTIVE);
  CHECK(vehiclePowerIsSendPermittedPure(f));
  t = start + 300u;
}

// ACTIVE -> two SLEEP frames (confirm) -> PREPARING_SLEEP -> +1500 ms -> SLEEPING.
static void activeToSleeping(VehiclePowerFsm &f, uint32_t t0, uint32_t &t) {
  feed(f, t0 + 100u, 6);
  feed(f, t0 + 200u, 6);
  CHECK(f.state == VEH_POWER_PREPARING_SLEEP);
  CHECK(!vehiclePowerIsSendPermittedPure(f));
  vehiclePowerTickPure(f, t0 + 200u + VEH_PWR_PREPARE_TO_SLEEP_MS, true, false);
  CHECK(f.state == VEH_POWER_SLEEPING);
  t = t0 + 200u + VEH_PWR_PREPARE_TO_SLEEP_MS;
}

// Simulated extra TX attempt: only allowed in ACTIVE with a usable cache.
static void attemptSend(const VehiclePowerFsm &f, bool cacheValid,
                        uint32_t &allowed, uint32_t &blocked) {
  if (vehiclePowerIsSendPermittedPure(f) &&
      vehiclePowerCacheUsablePure(f, cacheValid)) {
    ++allowed;
    return;
  }
  ++blocked;
}

int main() {
  // ── T01 设备冷启动，车辆状态未知 → 默认禁止发送 ──────────────────
  {
    VehiclePowerFsm def = {};
    CHECK(def.state == VEH_POWER_UNKNOWN);
    CHECK(!vehiclePowerIsSendPermittedPure(def));
    CHECK(!vehiclePowerCacheUsablePure(def, true));

    VehiclePowerFsm f;
    vehiclePowerInitPure(f, 1000u, false);
    CHECK(f.state == VEH_POWER_INITIALIZING);
    CHECK(!vehiclePowerIsSendPermittedPure(f));
    CHECK(!vehiclePowerCacheUsablePure(f, true));
    vehiclePowerOnInitDonePure(f, 1100u);
    CHECK(f.state == VEH_POWER_UNKNOWN);
    CHECK(!vehiclePowerIsSendPermittedPure(f));
    uint32_t allowed = 0, blocked = 0;
    attemptSend(f, true, allowed, blocked);
    CHECK(allowed == 0 && blocked == 1);
  }

  // ── T02 初始化期间收到普通报文 → 不直接进入活动状态 ─────────────
  {
    VehiclePowerFsm f;
    vehiclePowerInitPure(f, 0u, false);
    for (int i = 0; i < 10; ++i) feed(f, 100u + (uint32_t)i * 100u, 8);
    vehiclePowerTickPure(f, 1500u, true, false);
    CHECK(f.state == VEH_POWER_INITIALIZING);
    CHECK(!vehiclePowerIsSendPermittedPure(f));
    CHECK(f.ignoredFrames >= 10);
    // 非 0x2E1 的普通 CAN 报文（如 0x331）不是电源状态帧
    CHECK(!vehiclePowerIsStatusFramePure(0x331u, false, false));
    vehiclePowerOnInitDonePure(f, 1600u);
    CHECK(f.state == VEH_POWER_UNKNOWN);
    feed(f, 1700u, 8);
    CHECK(f.state == VEH_POWER_WAKING);
    CHECK(!vehiclePowerIsSendPermittedPure(f));
    feed(f, 1900u, 8);
    CHECK(f.state == VEH_POWER_ACTIVE);
  }

  // ── T03 正常工作状态 → 保持已有行为 ─────────────────────────────
  {
    VehiclePowerFsm f;
    uint32_t t = 0;
    bootToActive(f, 0u, t);
    CHECK(vehiclePowerCacheUsablePure(f, true));
    CHECK(!vehiclePowerCacheUsablePure(f, false));
    uint32_t allowed = 0, blocked = 0;
    for (int s = 1; s <= 120; ++s) {
      t += 1000u;
      if ((s % 3) == 0) feed(f, t - 10u, 8);
      vehiclePowerTickPure(f, t, true, false);
      attemptSend(f, true, allowed, blocked);
    }
    CHECK(f.state == VEH_POWER_ACTIVE);
    CHECK(allowed == 120u && blocked == 0u);
  }

  // ── T04 进入准备休眠状态 → 主动停止额外发送 ────────────────────
  {
    VehiclePowerFsm f;
    uint32_t t = 0;
    bootToActive(f, 0u, t);
    feed(f, 1000u, 6);
    CHECK(f.state == VEH_POWER_ACTIVE);  // 单帧不切换
    feed(f, 1100u, 6);
    CHECK(f.state == VEH_POWER_PREPARING_SLEEP);
    CHECK(!vehiclePowerIsSendPermittedPure(f));
    CHECK(!vehiclePowerCacheUsablePure(f, true));
    uint32_t allowed = 0, blocked = 0;
    attemptSend(f, true, allowed, blocked);
    CHECK(allowed == 0 && blocked == 1);
    vehiclePowerTickPure(f, 1100u + 1499u, true, false);
    CHECK(f.state == VEH_POWER_PREPARING_SLEEP);
    vehiclePowerTickPure(f, 1100u + 1500u, true, false);
    CHECK(f.state == VEH_POWER_SLEEPING);
    CHECK(!vehiclePowerIsSendPermittedPure(f));
  }

  // ── T05 低压关闭后 3.6 s 收到 4 帧配置报文 → 额外发送为 0 ───────
  {
    VehiclePowerFsm f;
    uint32_t t0 = 0;
    bootToActive(f, 0u, t0);
    const uint32_t lvShutdownT = 1000u;
    feed(f, lvShutdownT, 7);          // LV_SHUTDOWN 第一帧
    feed(f, lvShutdownT + 100u, 7);   // 第二帧 → PREPARING_SLEEP
    CHECK(f.state == VEH_POWER_PREPARING_SLEEP);
    uint32_t allowed = 0, blocked = 0;
    attemptSend(f, true, allowed, blocked);  // 残留任务 1
    attemptSend(f, true, allowed, blocked);  // 残留任务 2
    vehiclePowerTickPure(f, lvShutdownT + 100u + 1500u, true, false);
    CHECK(f.state == VEH_POWER_SLEEPING);
    // 低压关闭后 3.6 s 收到 4 帧原车 0x331 配置报文 + 持续 10 Hz 额外发送尝试
    const uint32_t framesT = lvShutdownT + 3600u;
    for (uint32_t t = lvShutdownT; t <= framesT + 5000u; t += 100u) {
      if (t == framesT) {
        for (int i = 0; i < 4; ++i)
          CHECK(!vehiclePowerIsStatusFramePure(0x331u, false, false));
      }
      if ((t % 1000u) == 0u) vehiclePowerTickPure(f, t, true, false);
      attemptSend(f, true, allowed, blocked);
    }
    CHECK(allowed == 0);
    CHECK(f.state == VEH_POWER_SLEEPING);
  }

  // ── T06 休眠期间出现零星报文 → 保持休眠监听 ─────────────────────
  {
    VehiclePowerFsm f;
    uint32_t t = 0;
    bootToActive(f, 0u, t);
    activeToSleeping(f, t, t);
    for (uint32_t s = t + 400u; s < t + 5000u; s += 777u) {
      CHECK(!vehiclePowerIsStatusFramePure(0x331u, false, false));
      CHECK(!vehiclePowerIsStatusFramePure(0x3FDu, false, false));
      vehiclePowerTickPure(f, s, true, false);
    }
    CHECK(f.state == VEH_POWER_SLEEPING);
    // mux0 页（statusIndex=0）与 NEUTRAL(INIT=0) 不改变状态
    uint8_t mux0[8] = {0x00, 0x08, 0, 0, 0, 0, 0, 0};
    const VehiclePowerSample s0 = vehiclePowerDecode2e1Pure(mux0, 8);
    CHECK(!s0.statusPage && !s0.malformed);
    vehiclePowerOnSamplePure(f, t + 6000u, s0);
    CHECK(f.state == VEH_POWER_SLEEPING);
    feed(f, t + 6500u, 0);
    CHECK(f.state == VEH_POWER_SLEEPING);
    // 单帧 AWAKE 只进入唤醒确认（不发送），8 s 无第二帧自动超时回休眠
    const uint32_t w = t + 7000u;
    feed(f, w, 8);
    CHECK(f.state == VEH_POWER_WAKING);
    CHECK(!vehiclePowerIsSendPermittedPure(f));
    vehiclePowerTickPure(f, w + 7999u, true, false);
    CHECK(f.state == VEH_POWER_WAKING);
    vehiclePowerTickPure(f, w + 8000u, true, false);
    CHECK(f.state == VEH_POWER_SLEEPING);
    CHECK(f.wakeCancels >= 1u);
    CHECK(!vehiclePowerIsSendPermittedPure(f));
  }

  // ── T07 休眠期间持续收到配置报文 → 不恢复额外发送 ───────────────
  {
    VehiclePowerFsm f;
    uint32_t t = 0;
    bootToActive(f, 0u, t);
    activeToSleeping(f, t, t);
    uint32_t allowed = 0, blocked = 0;
    for (uint32_t s = t + 100u; s <= t + 60000u; s += 100u) {
      CHECK(!vehiclePowerIsStatusFramePure(0x331u, false, false));
      if ((s % 1000u) == 0u) {
        feed(f, s, 6);
        vehiclePowerTickPure(f, s, true, false);
      }
      attemptSend(f, true, allowed, blocked);
    }
    CHECK(allowed == 0 && blocked > 0);
    CHECK(f.state == VEH_POWER_SLEEPING);
  }

  // ── T08 连续 32 分钟总线静默 → 不产生主动通信 ───────────────────
  {
    VehiclePowerFsm f;
    uint32_t t = 0;
    bootToActive(f, 0u, t);
    activeToSleeping(f, t, t);
    uint32_t allowed = 0, blocked = 0;
    const uint32_t transitions = f.transitionCount;
    const uint32_t ignored = f.ignoredFrames;
    const uint32_t start = t + 100u;
    const uint32_t duration = 32u * 60u * 1000u;
    for (uint32_t s = start; s < start + duration; s += 1000u) {
      vehiclePowerTickPure(f, s, true, false);
      for (int k = 0; k < 10; ++k) attemptSend(f, true, allowed, blocked);
    }
    CHECK(allowed == 0);
    CHECK(f.state == VEH_POWER_SLEEPING);
    CHECK(f.transitionCount == transitions);
    CHECK(f.ignoredFrames == ignored);
  }

  // ── T09 出现明确且有效的电源恢复状态 → 正确进入唤醒确认 ─────────
  {
    VehiclePowerFsm f;
    uint32_t t = 0;
    bootToActive(f, 0u, t);
    activeToSleeping(f, t, t);
    const uint32_t w = t + 3000u;
    feed(f, w, 8);
    CHECK(f.state == VEH_POWER_WAKING);
    CHECK(!vehiclePowerIsSendPermittedPure(f));
    feed(f, w + 10u, 8);   // 20 ms 去重：同一次广播的双路副本不算第二帧
    CHECK(f.state == VEH_POWER_WAKING);
    CHECK(f.wakeFrames == 1u);
    feed(f, w + 200u, 8);  // 第二帧有效 → ACTIVE
    CHECK(f.state == VEH_POWER_ACTIVE);
    CHECK(vehiclePowerIsSendPermittedPure(f));
    CHECK(f.wakeConfirms >= 1u);

    // 第一帧后 8 s 内无第二帧：超时取消并回休眠
    VehiclePowerFsm g;
    uint32_t tg = 0;
    bootToActive(g, 0u, tg);
    activeToSleeping(g, tg, tg);
    const uint32_t baseConfirms = g.wakeConfirms;  // 初始化那次唤醒已计入
    feed(g, tg + 3000u, 8);
    vehiclePowerTickPure(g, tg + 3000u + 8000u, true, false);
    CHECK(g.state == VEH_POWER_SLEEPING);
    CHECK(g.wakeCancels == 1u);
    CHECK(g.wakeConfirms == baseConfirms);
    CHECK(!vehiclePowerIsSendPermittedPure(g));
  }

  // ── T10 唤醒前后缓存无效 → 不使用无效缓存 ───────────────────────
  {
    VehiclePowerFsm f;
    uint32_t t = 0;
    bootToActive(f, 0u, t);
    CHECK(!vehiclePowerCacheUsablePure(f, false));
    uint32_t allowed = 0, blocked = 0;
    attemptSend(f, false, allowed, blocked);
    CHECK(allowed == 0 && blocked == 1);
    // PREPARING_SLEEP：有效缓存也不可用
    feed(f, t + 100u, 6);
    feed(f, t + 200u, 6);
    CHECK(f.state == VEH_POWER_PREPARING_SLEEP);
    CHECK(!vehiclePowerCacheUsablePure(f, true));
    // 准备休眠期间连续两帧 AWAKE → 取消休眠回到 ACTIVE
    feed(f, t + 300u, 8);
    feed(f, t + 500u, 8);
    CHECK(f.state == VEH_POWER_ACTIVE);
    CHECK(vehiclePowerCacheUsablePure(f, true));
    // 休眠 + 唤醒确认阶段：有效缓存也不可用
    activeToSleeping(f, f.lastTransitionMs, t);
    feed(f, t + 100u, 8);
    CHECK(f.state == VEH_POWER_WAKING);
    CHECK(!vehiclePowerCacheUsablePure(f, true));
  }

  // ── T11 电源状态值异常 → 保持受限状态 ──────────────────────────
  {
    VehiclePowerFsm f;
    uint32_t t = 0;
    bootToActive(f, 0u, t);
    feed(f, 1000u, 18);  // 超出 DBC 值表范围
    CHECK(f.state == VEH_POWER_FAULT);
    CHECK(f.lastFaultReason == VEH_POWER_FAULT_INVALID_STATUS);
    CHECK(!vehiclePowerIsSendPermittedPure(f));
    CHECK(f.invalidSamples == 1u);
    uint32_t allowed = 0, blocked = 0;
    attemptSend(f, true, allowed, blocked);
    CHECK(allowed == 0);
    // 恢复必须经过两帧有效 AWAKE
    feed(f, 1200u, 8);
    CHECK(f.state == VEH_POWER_WAKING);
    CHECK(!vehiclePowerIsSendPermittedPure(f));
    feed(f, 1400u, 8);
    CHECK(f.state == VEH_POWER_ACTIVE);
    // 休眠中异常值：保持受限
    VehiclePowerFsm g;
    uint32_t tg = 0;
    bootToActive(g, 0u, tg);
    activeToSleeping(g, tg, tg);
    feed(g, tg + 500u, 25);
    CHECK(g.state == VEH_POWER_FAULT);
    CHECK(!vehiclePowerIsSendPermittedPure(g));
    feed(g, tg + 700u, 31);
    CHECK(g.state == VEH_POWER_FAULT);
    CHECK(!vehiclePowerIsSendPermittedPure(g));
  }

  // ── T12 CAN DLC 异常 → 不越界、不错误切换 ───────────────────────
  {
    VehiclePowerFsm f;
    uint32_t t = 0;
    bootToActive(f, 0u, t);
    const uint32_t transitions = f.transitionCount;
    uint8_t d7[8] = {0x01, 0x08, 0, 0, 0, 0, 0, 0};
    VehiclePowerSample s = vehiclePowerDecode2e1Pure(d7, 7);
    CHECK(s.malformed && !s.statusPage);
    vehiclePowerOnSamplePure(f, 1000u, s);
    CHECK(f.state == VEH_POWER_ACTIVE);
    CHECK(f.transitionCount == transitions);

    s = vehiclePowerDecode2e1Pure(nullptr, 8);
    CHECK(s.malformed);
    vehiclePowerOnSamplePure(f, 1100u, s);
    CHECK(f.state == VEH_POWER_ACTIVE);

    uint8_t oneByte[1] = {0x01};
    s = vehiclePowerDecode2e1Pure(oneByte, 1);  // 只给 1 字节，绝不读 data[1]
    CHECK(s.malformed);
    vehiclePowerOnSamplePure(f, 1200u, s);
    CHECK(f.state == VEH_POWER_ACTIVE);

    VehiclePowerFsm g;
    uint32_t tg = 0;
    bootToActive(g, 0u, tg);
    activeToSleeping(g, tg, tg);
    const uint32_t tr = g.transitionCount;
    vehiclePowerOnSamplePure(g, tg + 500u, vehiclePowerDecode2e1Pure(nullptr, 0));
    vehiclePowerOnSamplePure(g, tg + 600u, vehiclePowerDecode2e1Pure(oneByte, 4));
    CHECK(g.state == VEH_POWER_SLEEPING);
    CHECK(g.transitionCount == tr);
  }

  // ── T13 电源报文丢失或失效 → 进入安全受限状态 ───────────────────
  {
    VehiclePowerFsm f;
    uint32_t t = 0;
    bootToActive(f, 0u, t);  // lastValidMs = t
    const uint32_t lv = f.lastValidMs;
    vehiclePowerTickPure(f, lv + VEH_PWR_STATUS_STALE_MS, true, false);
    CHECK(f.state == VEH_POWER_ACTIVE);  // 恰好 10 s 仍未超时
    vehiclePowerTickPure(f, lv + VEH_PWR_STATUS_STALE_MS + 1u, true, false);
    CHECK(f.state == VEH_POWER_FAULT);
    CHECK(f.lastFaultReason == VEH_POWER_FAULT_STATUS_STALE);
    CHECK(!vehiclePowerIsSendPermittedPure(f));
    // 只有明确 AWAKE 双帧确认后恢复
    feed(f, lv + 11000u, 8);
    CHECK(f.state == VEH_POWER_WAKING);
    feed(f, lv + 11200u, 8);
    CHECK(f.state == VEH_POWER_ACTIVE);
    // 总线整体静默 → 准备休眠
    VehiclePowerFsm g;
    uint32_t tg = 0;
    bootToActive(g, 0u, tg);
    const uint32_t lvG = g.lastValidMs;
    vehiclePowerTickPure(g, lvG + VEH_PWR_BUS_SILENT_MS, true, true);
    CHECK(g.state == VEH_POWER_PREPARING_SLEEP);
    CHECK(g.lastReason == VEH_POWER_TR_BUS_SILENT);
    CHECK(!vehiclePowerIsSendPermittedPure(g));
  }

  // ── T14 休眠期间设备重启 → 不默认恢复发送 ───────────────────────
  {
    // 正常复位：INITIALIZING → UNKNOWN，休眠报文不会让它变成 ACTIVATE
    VehiclePowerFsm f;
    vehiclePowerInitPure(f, 0u, false);
    vehiclePowerOnInitDonePure(f, 10u);
    CHECK(f.state == VEH_POWER_UNKNOWN);
    CHECK(!vehiclePowerIsSendPermittedPure(f));
    feed(f, 100u, 6);
    feed(f, 200u, 6);
    vehiclePowerTickPure(f, 300u, true, false);
    CHECK(f.state == VEH_POWER_UNKNOWN);
    uint32_t allowed = 0, blocked = 0;
    for (uint32_t s = 400u; s < 30000u; s += 1000u) {
      vehiclePowerTickPure(f, s, true, false);
      attemptSend(f, true, allowed, blocked);
    }
    CHECK(allowed == 0);

    // 异常复位（看门狗/欠压/软复位等）：启动即 FAULT，不默认恢复发送
    VehiclePowerFsm g;
    vehiclePowerInitPure(g, 0u, true);
    CHECK(g.state == VEH_POWER_FAULT);
    CHECK(g.lastFaultReason == VEH_POWER_FAULT_ABNORMAL_RESET);
    CHECK(!vehiclePowerIsSendPermittedPure(g));
    feed(g, 100u, 6);
    CHECK(g.state == VEH_POWER_FAULT);
    feed(g, 200u, 8);
    CHECK(g.state == VEH_POWER_WAKING);
    CHECK(!vehiclePowerIsSendPermittedPure(g));
    feed(g, 400u, 8);
    CHECK(g.state == VEH_POWER_ACTIVE);
  }

  // ── T15 状态反复抖动 → 不出现无控制的频繁切换 ───────────────────
  {
    // ACTIVE 下 SLEEP/AWAKE 交替：始终不进入休眠准备
    VehiclePowerFsm f;
    uint32_t t = 0;
    bootToActive(f, 0u, t);
    const uint32_t tr = f.transitionCount;
    uint32_t allowed = 0, blocked = 0;
    for (uint32_t s = t + 100u; s < t + 10100u; s += 100u) {
      feed(f, s, ((s / 100u) % 2u == 0u) ? 8 : 6);
      vehiclePowerTickPure(f, s, true, false);
      CHECK(f.state == VEH_POWER_ACTIVE);
      CHECK(vehiclePowerIsSendPermittedPure(f));
      attemptSend(f, true, allowed, blocked);
    }
    CHECK(f.transitionCount == tr);
    CHECK(allowed > 0);

    // SLEEPING 下 AWAKE/SLEEP 交替：有界切换 + 防抖，永不开放发送
    VehiclePowerFsm g;
    uint32_t tg = 0;
    bootToActive(g, 0u, tg);
    activeToSleeping(g, tg, tg);
    const uint32_t tr0 = g.transitionCount;
    const uint32_t baseConf = g.wakeConfirms;
    uint32_t a2 = 0, b2 = 0;
    for (uint32_t s = tg + 100u; s < tg + 13100u; s += 100u) {
      feed(g, s, ((s / 100u) % 2u == 0u) ? 8 : 6);
      vehiclePowerTickPure(g, s, true, false);
      CHECK(!vehiclePowerIsSendPermittedPure(g));
      attemptSend(g, true, a2, b2);
    }
    CHECK(a2 == 0);
    CHECK(g.state == VEH_POWER_SLEEPING);
    // 13 s 抖动：每轮取消后 1 s 防抖，最多约 11 轮 × 2 次切换（远低于 100 ms 级失控切换）
    CHECK(g.transitionCount - tr0 <= 24u);
    CHECK(g.wakeCancels > 0);
    CHECK(g.wakeConfirms == baseConf);

    // 取消唤醒后 1 s 防抖保持：期间 AWAKE 不再起跳
    VehiclePowerFsm h;
    uint32_t th = 0;
    bootToActive(h, 0u, th);
    activeToSleeping(h, th, th);
    feed(h, th + 1000u, 8);
    CHECK(h.state == VEH_POWER_WAKING);
    feed(h, th + 1100u, 6);
    CHECK(h.state == VEH_POWER_SLEEPING);
    const uint32_t attempts = h.wakeAttempts;
    feed(h, th + 1200u, 8);
    CHECK(h.state == VEH_POWER_SLEEPING);
    CHECK(h.wakeAttempts == attempts);
    feed(h, th + 2100u, 8);  // hold 到期
    CHECK(h.state == VEH_POWER_WAKING);
  }

  // ── T16 发送队列存在残留任务 → 休眠后不继续发送 ─────────────────
  {
    VehiclePowerFsm f;
    uint32_t t = 0;
    bootToActive(f, 0u, t);
    int queued = 3;
    uint32_t allowed = 0, blocked = 0;
    feed(f, t + 100u, 6);
    feed(f, t + 200u, 6);
    CHECK(f.state == VEH_POWER_PREPARING_SLEEP);
    while (queued > 0) {  // 残留任务在许可关闭后尝试发送
      --queued;
      attemptSend(f, true, allowed, blocked);
    }
    CHECK(allowed == 0 && blocked == 3);
    vehiclePowerTickPure(f, t + 200u + VEH_PWR_PREPARE_TO_SLEEP_MS, true, false);
    CHECK(f.state == VEH_POWER_SLEEPING);
    for (uint32_t s = t + 200u + 1600u; s < t + 200u + 10000u; s += 100u)
      attemptSend(f, true, allowed, blocked);
    CHECK(allowed == 0);
  }

  // ── T17 定时器与休眠状态同时触发 → 不发生竞态发送 ───────────────
  {
    VehiclePowerFsm f;
    uint32_t t = 0;
    bootToActive(f, 0u, t);
    uint32_t allowed = 0, blocked = 0;
    feed(f, t + 100u, 8);  // lastValid 保持新鲜
    vehiclePowerTickPure(f, t + 100u + VEH_PWR_BUS_SILENT_MS, true, true);
    CHECK(f.state == VEH_POWER_PREPARING_SLEEP);
    CHECK(!vehiclePowerIsSendPermittedPure(f));
    attemptSend(f, true, allowed, blocked);  // 同一毫秒触发的定时器
    CHECK(allowed == 0 && blocked == 1);

    VehiclePowerFsm g;
    uint32_t tg = 0;
    bootToActive(g, 0u, tg);
    vehiclePowerTickPure(g, tg + VEH_PWR_STATUS_STALE_MS + 1u, true, false);
    CHECK(g.state == VEH_POWER_FAULT);
    attemptSend(g, true, allowed, blocked);
    CHECK(allowed == 0);
  }

  // ── T18 时间计数器溢出 → 超时判断正确 ───────────────────────────
  {
    VehiclePowerFsm f;
    vehiclePowerInitPure(f, 0xFFFFF000u, false);
    vehiclePowerOnInitDonePure(f, 0xFFFFF010u);
    feed(f, 0xFFFFF800u, 8);
    CHECK(f.state == VEH_POWER_WAKING);
    vehiclePowerTickPure(f, 0xFFFFFF00u, true, false);
    CHECK(f.state == VEH_POWER_WAKING);
    feed(f, 0x00000200u, 8);  // 回绕后 0xA00 ms
    CHECK(f.state == VEH_POWER_ACTIVE);
    vehiclePowerTickPure(f, 0x00000200u + VEH_PWR_STATUS_STALE_MS + 1u, true, false);
    CHECK(f.state == VEH_POWER_FAULT);
    CHECK(f.lastFaultReason == VEH_POWER_FAULT_STATUS_STALE);

    VehiclePowerFsm g;
    vehiclePowerInitPure(g, 0xFFFFF000u, false);
    vehiclePowerOnInitDonePure(g, 0xFFFFF010u);
    feed(g, 0xFFFFF800u, 8);
    CHECK(g.state == VEH_POWER_WAKING);
    vehiclePowerTickPure(g, (uint32_t)(0xFFFFF800u + 7999u), true, false);
    CHECK(g.state == VEH_POWER_WAKING);
    vehiclePowerTickPure(g, (uint32_t)(0xFFFFF800u + 8000u), true, false);
    CHECK(g.state == VEH_POWER_UNKNOWN);
    CHECK(g.wakeCancels == 1u);

    // PREPARING_SLEEP → SLEEPING 超时跨回绕
    VehiclePowerFsm h;
    vehiclePowerInitPure(h, 0xFFFFF000u, false);
    vehiclePowerOnInitDonePure(h, 0xFFFFF010u);
    feed(h, 0xFFFFF800u, 8);
    feed(h, 0xFFFFF900u, 8);
    CHECK(h.state == VEH_POWER_ACTIVE);
    feed(h, 0xFFFFFF00u, 6);
    feed(h, 0xFFFFFF80u, 6);
    CHECK(h.state == VEH_POWER_PREPARING_SLEEP);
    vehiclePowerTickPure(h, (uint32_t)(0xFFFFFF80u + 1500u), true, false);
    CHECK(h.state == VEH_POWER_SLEEPING);
    CHECK(vpNormTime(0u) == 1u);
  }

  // ── T19 CAN 异常及恢复 → 不错误开放发送权限 ─────────────────────
  {
    VehiclePowerFsm f;
    uint32_t t = 0;
    bootToActive(f, 0u, t);
    vehiclePowerTickPure(f, t + 100u, false, false);
    CHECK(f.state == VEH_POWER_FAULT);
    CHECK(f.lastFaultReason == VEH_POWER_FAULT_CAN_UNHEALTHY);
    CHECK(!vehiclePowerIsSendPermittedPure(f));
    uint32_t allowed = 0, blocked = 0;
    for (uint32_t s = t + 200u; s < t + 5000u; s += 100u) {
      vehiclePowerTickPure(f, s, true, false);  // CAN 恢复但不得自动开放
      CHECK(f.state == VEH_POWER_FAULT);
      CHECK(!vehiclePowerIsSendPermittedPure(f));
      attemptSend(f, true, allowed, blocked);
    }
    CHECK(allowed == 0);
    feed(f, t + 5100u, 8);
    CHECK(f.state == VEH_POWER_WAKING);
    CHECK(!vehiclePowerIsSendPermittedPure(f));
    feed(f, t + 5300u, 8);
    CHECK(f.state == VEH_POWER_ACTIVE);
    CHECK(vehiclePowerIsSendPermittedPure(f));

    // WAKING 期间 CAN 异常：立即回 FAULT
    VehiclePowerFsm g;
    uint32_t tg = 0;
    bootToActive(g, 0u, tg);
    activeToSleeping(g, tg, tg);
    feed(g, tg + 3000u, 8);
    CHECK(g.state == VEH_POWER_WAKING);
    vehiclePowerTickPure(g, tg + 3100u, false, false);
    CHECK(g.state == VEH_POWER_FAULT);
    CHECK(g.lastFaultReason == VEH_POWER_FAULT_CAN_UNHEALTHY);
    CHECK(!vehiclePowerIsSendPermittedPure(g));
  }

  // ── T20 常供电（手套箱/车内 USB 常电）模式回归 ──────────────────
  // 设备长期不断电：不依赖重启即可反复休眠/唤醒；不碰现有 power_mode/硬件配置。
  {
    VehiclePowerFsm f;
    uint32_t t = 0;
    bootToActive(f, 0u, t);
    uint32_t allowed = 0, blocked = 0;
    for (int cycle = 0; cycle < 90; ++cycle) {  // 约 3 小时虚拟时间
      for (int i = 0; i < 30; ++i) {  // 活跃 60 s
        t += 2000u;
        feed(f, t - 100u, 8);
        vehiclePowerTickPure(f, t, true, false);
        attemptSend(f, true, allowed, blocked);
      }
      CHECK(f.state == VEH_POWER_ACTIVE);
      t += 100u;
      feed(f, t, 6);
      t += 100u;
      feed(f, t, 6);
      CHECK(f.state == VEH_POWER_PREPARING_SLEEP);
      t += VEH_PWR_PREPARE_TO_SLEEP_MS;
      vehiclePowerTickPure(f, t, true, false);
      CHECK(f.state == VEH_POWER_SLEEPING);
      const uint32_t allowedBefore = allowed;  // 休眠静默 55 s，不得发送
      for (int i = 0; i < 55; ++i) {
        t += 1000u;
        vehiclePowerTickPure(f, t, true, false);
        attemptSend(f, true, allowed, blocked);
      }
      CHECK(allowed == allowedBefore);
      t += 300u;
      feed(f, t, 8);
      CHECK(f.state == VEH_POWER_WAKING);
      t += 300u;
      feed(f, t, 8);
      CHECK(f.state == VEH_POWER_ACTIVE);
    }
    CHECK(allowed > 0);
    CHECK(f.state == VEH_POWER_ACTIVE);
    CHECK(vehiclePowerCacheUsablePure(f, true));
  }

  // ── T21 设备自身报文回环 → 不误判为原车状态变化 ─────────────────
  {
    CHECK(!vehiclePowerIsStatusFramePure(0x331u, false, false));
    CHECK(!vehiclePowerIsStatusFramePure(0x3FDu, false, false));
    CHECK(!vehiclePowerIsStatusFramePure(0x399u, false, false));
    CHECK(!vehiclePowerIsStatusFramePure(0x3C2u, false, false));
    CHECK(!vehiclePowerIsStatusFramePure(0x2E1u, true, false));  // 扩展帧不算
    CHECK(!vehiclePowerIsStatusFramePure(0x2E1u, false, true));  // RTR 不算
    CHECK(vehiclePowerIsStatusFramePure(0x2E1u, false, false));

    VehiclePowerFsm f;
    uint32_t t = 0;
    bootToActive(f, 0u, t);
    const uint32_t lastValid = f.lastValidMs;
    const uint32_t transitions = f.transitionCount;
    for (uint32_t s = t + 100u; s < t + 20000u; s += 100u) {
      // 设备自身发的是 0x331/0x3FD/0x399 等，均被电源状态帧过滤器排除
      CHECK(!vehiclePowerIsStatusFramePure(0x331u, false, false));
      CHECK(!vehiclePowerIsStatusFramePure(0x3FDu, false, false));
      CHECK(!vehiclePowerIsStatusFramePure(0x399u, false, false));
    }
    CHECK(f.lastValidMs == lastValid);
    CHECK(f.transitionCount == transitions);
    CHECK(f.state == VEH_POWER_ACTIVE);
  }

  // ── T22 连续多次休眠及唤醒 → 无状态泄漏或残留任务 ───────────────
  {
    VehiclePowerFsm f;
    uint32_t t = 0;
    bootToActive(f, 0u, t);
    uint32_t allowed = 0, blocked = 0;
    for (int cycle = 0; cycle < 50; ++cycle) {
      for (int i = 0; i < 5; ++i) {
        t += 1000u;
        feed(f, t, 8);
        vehiclePowerTickPure(f, t, true, false);
        attemptSend(f, true, allowed, blocked);
      }
      CHECK(f.state == VEH_POWER_ACTIVE);
      t += 100u;
      feed(f, t, 6);
      t += 100u;
      feed(f, t, 6);
      CHECK(f.state == VEH_POWER_PREPARING_SLEEP);
      CHECK(!vehiclePowerIsSendPermittedPure(f));
      t += VEH_PWR_PREPARE_TO_SLEEP_MS;
      vehiclePowerTickPure(f, t, true, false);
      CHECK(f.state == VEH_POWER_SLEEPING);
      CHECK(f.confirmCount == 0u && f.confirmClass == VEH_POWER_CLS_NONE);
      CHECK(f.wakeFrames == 0u);
      for (int i = 0; i < 5; ++i) {  // 休眠 5 s
        t += 1000u;
        feed(f, t, 6);
        vehiclePowerTickPure(f, t, true, false);
        attemptSend(f, true, allowed, blocked);
      }
      CHECK(f.state == VEH_POWER_SLEEPING);
      t += 200u;
      feed(f, t, 8);
      CHECK(f.state == VEH_POWER_WAKING);
      CHECK(!vehiclePowerIsSendPermittedPure(f));
      t += 200u;
      feed(f, t, 8);
      CHECK(f.state == VEH_POWER_ACTIVE);
      CHECK(vehiclePowerIsSendPermittedPure(f));
      CHECK(f.confirmCount == 0u && f.wakeFrames == 0u);
    }
    CHECK(f.state == VEH_POWER_ACTIVE);
    CHECK(f.wakeConfirms == 51u);  // 1 次初始 + 50 次唤醒
    CHECK(f.wakeAttempts == 51u);
    CHECK(f.sleepTransitions == 50u);
    CHECK(f.faultCount == 0u);
    CHECK(vehiclePowerCacheUsablePure(f, true));
  }

  // ── 视频场景回归 A：393 s 休眠待机窗口 + 372 帧原车配置报文 ─────
  {
    VehiclePowerFsm f;
    uint32_t t = 0;
    bootToActive(f, 0u, t);
    feed(f, t + 100u, 6);
    feed(f, t + 200u, 6);
    CHECK(f.state == VEH_POWER_PREPARING_SLEEP);
    t += 200u;
    vehiclePowerTickPure(f, t + VEH_PWR_PREPARE_TO_SLEEP_MS, true, false);
    t += VEH_PWR_PREPARE_TO_SLEEP_MS;
    CHECK(f.state == VEH_POWER_SLEEPING);
    const uint32_t windowStart = t;
    const uint32_t windowEnd = windowStart + 393u * 1000u;
    uint32_t allowed = 0, blocked = 0, stockFrames = 0;
    uint32_t nextConfig = windowStart + 500u;
    const uint32_t gap = 392000u / 372u;  // ≈1053 ms
    for (uint32_t s = windowStart; s <= windowEnd; s += 100u) {
      while (stockFrames < 372u && s >= nextConfig) {
        // 372 帧原车 0x331 配置报文：不是电源状态帧，不得改变电源状态
        CHECK(!vehiclePowerIsStatusFramePure(0x331u, false, false));
        ++stockFrames;
        nextConfig += gap;
      }
      if (((s - windowStart) % 1000u) == 0u) feed(f, s, 6);
      vehiclePowerTickPure(f, s, true, false);
      attemptSend(f, true, allowed, blocked);  // 10 Hz 额外发送尝试（3931 次）
      CHECK(!vehiclePowerIsSendPermittedPure(f));
    }
    CHECK(stockFrames == 372u);
    CHECK(allowed == 0u);
    CHECK(blocked >= 3930u);
    CHECK(f.state == VEH_POWER_SLEEPING);
    CHECK(f.wakeConfirms == 1u);  // 仅初始化时那一次
  }

  // ── 视频场景回归 B：低压关闭后 3.6 s 收 4 帧 0x331，额外发送=0 ──
  {
    VehiclePowerFsm f;
    uint32_t t = 0;
    bootToActive(f, 0u, t);
    const uint32_t lv = t + 1000u;
    feed(f, lv, 7);
    feed(f, lv + 100u, 7);
    CHECK(f.state == VEH_POWER_PREPARING_SLEEP);
    uint32_t allowed = 0, blocked = 0;
    vehiclePowerTickPure(f, lv + 100u + VEH_PWR_PREPARE_TO_SLEEP_MS, true, false);
    CHECK(f.state == VEH_POWER_SLEEPING);
    const uint32_t f0 = lv + 3600u;
    for (uint32_t s = lv; s <= lv + 8000u; s += 50u) {
      if (s >= f0 && s < f0 + 4u * 50u)
        CHECK(!vehiclePowerIsStatusFramePure(0x331u, false, false));
      attemptSend(f, true, allowed, blocked);
    }
    CHECK(allowed == 0u);
    CHECK(f.state == VEH_POWER_SLEEPING);
  }

  // ── 视频场景回归 C：6.2 s / 7.29 s 事件时间差，无固定提前量 ─────
  {
    VehiclePowerFsm a;
    uint32_t ta = 0;
    bootToActive(a, 0u, ta);
    feed(a, ta + 1000u, 6);
    vehiclePowerTickPure(a, ta + 1000u + 6200u, true, false);
    CHECK(a.state == VEH_POWER_ACTIVE);
    CHECK(a.confirmCount == 1u);
    feed(a, ta + 1000u + 6200u, 6);
    CHECK(a.state == VEH_POWER_PREPARING_SLEEP);
    CHECK(a.lastTransitionMs == ta + 1000u + 6200u);

    VehiclePowerFsm b;
    uint32_t tb = 0;
    bootToActive(b, 0u, tb);
    feed(b, tb + 1000u, 6);
    vehiclePowerTickPure(b, tb + 1000u + 7290u, true, false);
    CHECK(b.state == VEH_POWER_ACTIVE);
    feed(b, tb + 1000u + 7290u, 6);
    CHECK(b.state == VEH_POWER_PREPARING_SLEEP);
    CHECK(b.lastTransitionMs == tb + 1000u + 7290u);

    // 超过 8 s 确认窗口：不拼帧、不切换
    VehiclePowerFsm c;
    uint32_t tc = 0;
    bootToActive(c, 0u, tc);
    feed(c, tc + 1000u, 6);
    feed(c, tc + 1000u + 8100u, 6);
    CHECK(c.state == VEH_POWER_ACTIVE);
    CHECK(c.confirmCount == 1u);

    // 唤醒确认同理：不同到达时刻，ACTIVE 时刻=第二帧实际到达时刻
    VehiclePowerFsm d;
    uint32_t td = 0;
    bootToActive(d, 0u, td);
    feed(d, td + 100u, 6);
    feed(d, td + 200u, 6);
    vehiclePowerTickPure(d, td + 200u + VEH_PWR_PREPARE_TO_SLEEP_MS, true, false);
    const uint32_t sleepAt = td + 200u + VEH_PWR_PREPARE_TO_SLEEP_MS;
    feed(d, sleepAt + 6200u, 8);
    CHECK(d.state == VEH_POWER_WAKING);
    CHECK(d.stateEnterMs == sleepAt + 6200u);
    feed(d, sleepAt + 6200u + 300u, 8);
    CHECK(d.state == VEH_POWER_ACTIVE);
    CHECK(d.lastTransitionMs == sleepAt + 6200u + 300u);

    VehiclePowerFsm e;
    uint32_t te = 0;
    bootToActive(e, 0u, te);
    feed(e, te + 100u, 6);
    feed(e, te + 200u, 6);
    vehiclePowerTickPure(e, te + 200u + VEH_PWR_PREPARE_TO_SLEEP_MS, true, false);
    const uint32_t sleepAt2 = te + 200u + VEH_PWR_PREPARE_TO_SLEEP_MS;
    feed(e, sleepAt2 + 7290u, 8);
    CHECK(e.state == VEH_POWER_WAKING);
    CHECK(e.stateEnterMs == sleepAt2 + 7290u);
    feed(e, sleepAt2 + 7290u + 200u, 8);
    CHECK(e.state == VEH_POWER_ACTIVE);
    CHECK(e.lastTransitionMs == sleepAt2 + 7290u + 200u);
  }

  std::printf("vehicle power fsm pure checks=%d failures=%d\n", checks, failures);
  return failures ? 1 : 0;
}
