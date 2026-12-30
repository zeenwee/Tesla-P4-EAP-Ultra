// ─────────────────────────────────────────────────────────────
// TLSSC 0x331 补发（no-reboot）—— t2can 版（对齐 3CAN eap_norestart.h）
//
// 解决的问题
// ----------
// TLSSC Restore（vehicle_logic.h 的 doInjectTlsscRestore）只做「车发一帧、
// 我们改一帧」的旁路改写：收到车自己发的 0x331 DAS_autopilotConfig，把
// byte0 低 6 位改成 0x1B（SELF_DRIVING）再补发一份改过的。
//
// 但车机（MCU）只在自己启动时读一次 DAS 配置并锁存：若那一刻总线上还没有
// 被改过的 0x331，车机就锁存「封禁」，必须人工重启车机让它重读 —— 这就是
// 每轮上电/休眠唤醒都要捅一次的根因。
//
// 本模块（与 3CAN eap_norestart.h 同构）：
//   1) 上电后（CAN B 就绪、RX 任务启动前）先用 boot 发送通道补 10 帧缓存 0x331；
//   2) 车辆休眠后再唤醒（CAN 监督检测到唤醒边沿）同样补 10 帧；
//      补发成功后开 60 s × 10 Hz 快铺窗口（上限 600 帧）—— 车机重读 DAS 配置
//      就在最初几秒，必须抢在它之前；
//   3) 驻车空闲（P 档、非 AP、非召唤）且原车 0x331 断流 >2 s 时开 2 分钟窗口：
//      前 5 帧 200 ms 快速种子，第 6~25 帧 2 s 保活，第 26~40 帧 5 s 兜底，最多 40 帧；
//   4) 车自己在发 0x331（2 秒内有新鲜帧）→ 立即让位并清窗口（被动改帧重发已覆盖）；
//   5) 车辆睡眠 / 总线静默（recoverySleeping 或两路 1.5 s 内都没帧）→ 一帧不补；
//      非 P 档 / AP / 召唤 → 窗口清零，等回到驻车空闲再重新开窗。
//
// 安全边界
// --------
//   · 只走 CAN B（chassis / VH），与 0x331 原生路由一致。
//   · 只在「被封车辆 bannedCar + TLSSC 恢复 tlsscRestoreEnabled」都开时动作。
//   · 缓存按实际 DLC 落盘（NVS: 331replay hex + 331dlc）：实车 0x331 是 6 字节，
//     旧移植版固定按 8 字节（16 hex 字符）校验 → 6 字节缓存重启后永远读不回来，
//     这里与 3CAN eapNrLoad 一样按 DLC 还原。
//   · 模型 YL 不缓存、不补发（该模型 0x331 路由未验证）。
//   · CAN 任务不写 flash：NVS 落盘只由 Web 任务在状态轮询 / webTask 循环里做。
//   · 无缓存帧（首次使用）什么都不发，不做无依据的合成帧。
//   · 所有发送失败只计数，不阻断 CAN 任务。
// ─────────────────────────────────────────────────────────────
#pragma once

#define TLS_NR_NS      "t2can"      // NVS 命名空间
#define TLS_NR_KEY_HEX "331replay"  // 缓存的 0x331 载荷（按实际 DLC 的 hex 字符串）
#define TLS_NR_KEY_DLC "331dlc"     // 缓存的 0x331 帧长（实车 6 字节）

// 节奏对齐 3CAN eap_norestart：2 分钟窗口、最多 40 帧；
// 前 5 帧 200 ms → 第 6~25 帧 2 s → 第 26~40 帧 5 s。
#define TLS_NR_WINDOW_MS          120000u
#define TLS_NR_STOCK_FRESH_MS       2000u // 车自己在发：2 秒内有帧就让位
#define TLS_NR_FAST_FRAMES             5u
#define TLS_NR_FAST_PERIOD_MS        200u
#define TLS_NR_MID_FRAMES             25u
#define TLS_NR_MID_PERIOD_MS        2000u
#define TLS_NR_LATE_PERIOD_MS       5000u
#define TLS_NR_MAX_FRAMES             40u
// 开机 / 唤醒最优先补发
#define TLS_NR_BOOT_FRAMES            10u
#define TLS_NR_BOOT_GAP_MS            20u
// 上电 / 唤醒后 60 s 10 Hz 快铺窗口（对齐 3CAN 极限加固）
#define TLS_NR_FAST_WINDOW_MS      60000u
#define TLS_NR_FAST_PERIOD_MS        100u
#define TLS_NR_FAST_MAX_FRAMES       600u
// 任一 CAN 路 1.5 s 内有帧才算车辆醒着
#define TLS_NR_VEHICLE_AWAKE_MS     1500u

// 独立开关（对齐 3CAN eapNrOn）：默认开启（带一次性迁移标记），用户可单独关掉
// 主动补发而不动 bannedCar / tlsscRestoreEnabled（读改重发仍受那两个开关管）。
static volatile bool tlsNrEnabled = true;
static uint8_t tlsNrFrame[8] = {};
static volatile uint8_t tlsNrFrameLen = 0;
static volatile bool tlsNrFrameValid = false;
static volatile bool tlsNrPersisted = false;
static volatile uint32_t tlsNrStockRx = 0;
static volatile uint32_t tlsNrStockMs = 0;
static volatile uint32_t tlsNrReplayOk = 0;
static volatile uint32_t tlsNrReplayFail = 0;
static volatile uint32_t tlsNrReplayBusy = 0;
static volatile uint32_t tlsNrReplaySkip = 0;
static volatile uint32_t tlsNrGateReject = 0;
static volatile uint32_t tlsNrYielded = 0;
static volatile uint32_t tlsNrLastReplayMs = 0;
static volatile uint32_t tlsNrFirstReplayMs = 0;
static volatile int16_t tlsNrLastErr = 0;
static volatile uint32_t tlsNrArmedMs = 0;
static volatile uint16_t tlsNrBurst = 0;
static volatile uint32_t tlsNrTotalFrames = 0;
static volatile uint32_t tlsNrBootOk = 0;
static volatile uint32_t tlsNrBootFail = 0;
static volatile bool tlsNrBootPrimeDone = false;
static volatile uint32_t tlsNrWakePrimeCount = 0;
static volatile uint32_t tlsNrWakePrimeOk = 0;
static volatile uint32_t tlsNrWakePrimeFail = 0;
static volatile uint32_t tlsNrFastUntilMs = 0; // 10 Hz 快铺窗口截止时刻（0 或过期 = 不在窗口）
static volatile uint16_t tlsNrFastSent = 0;

// 本模块是否处于工作状态：独立开关 + 被封车 + TLSSC 恢复 + 支持该特性 + CHASSIS 拓扑。
static inline bool tlsNrActive() {
  return tlsNrEnabled && bannedCar && tlsscRestoreEnabled &&
         activeProfileTlsscRestoreSupported() && activeCanBIsChassis();
}

// 车辆是否醒着：任一 CAN 路在最近 1.5 秒内收到过帧（对齐 3CAN eapNrVehicleAwake）。
// 板子常电时，车锁车休眠后 gateParked 会回落到「假设 P 档」，单看 parkedIdle
// 分不出「车醒着」和「车已经睡了」，必须再看总线新鲜度。
static inline bool tlsNrVehicleAwake(uint32_t now) {
  const uint32_t lastA = lastCanAFrameMs;
  const uint32_t lastB = lastCanBFrameMs;
  return (lastA != 0u &&
          (uint32_t)(now - lastA) <= TLS_NR_VEHICLE_AWAKE_MS) ||
         (lastB != 0u &&
          (uint32_t)(now - lastB) <= TLS_NR_VEHICLE_AWAKE_MS);
}

static void tlsNrPersistFrame();

// ── NVS ───────────────────────────────────────────────────────
static void tlsNrLoad() {
  Preferences p;
  bool on = true;
  bool marked = false;
  bool hasDlc = false;
  uint8_t dlc = 8;
  String hex;
  if (p.begin(TLS_NR_NS, true)) {
    on = p.getBool("eapNrOn", true);
    marked = p.getUChar("eapNrDefV1", 0u) != 0u;
    hasDlc = p.isKey(TLS_NR_KEY_DLC);
    dlc = p.getUChar(TLS_NR_KEY_DLC, 8u);
    hex = p.getString(TLS_NR_KEY_HEX, "");
    p.end();
  }
  if (!hasDlc) {
    // 旧格式没有 331dlc：按 hex 实际长度还原 DLC（旧版写 6 字节 hex 却只接受
    // 16 字符，实车 6 字节缓存重启后永远读不回来）。
    dlc = (uint8_t)(hex.length() / 2u);
  }
  if (dlc < 1u || dlc > 8u) dlc = 8u;
  // 实车 0x331 是 6 字节，长度必须跟着缓存走，否则补发会把 DLC 撑成 8。
  if (hex.length() == (int)(dlc * 2u)) {
    bool ok = true;
    for (uint8_t i = 0; i < dlc; i++) {
      const char hi = hex[i * 2], lo = hex[i * 2 + 1];
      auto nib = [](char c) -> int8_t {
        if (c >= '0' && c <= '9') return (int8_t)(c - '0');
        if (c >= 'a' && c <= 'f') return (int8_t)(c - 'a' + 10);
        if (c >= 'A' && c <= 'F') return (int8_t)(c - 'A' + 10);
        return -1;
      };
      const int8_t a = nib(hi), b = nib(lo);
      if (a < 0 || b < 0) { ok = false; break; }
      tlsNrFrame[i] = (uint8_t)((a << 4) | b);
    }
    if (ok) { tlsNrFrameLen = dlc; tlsNrFrameValid = true; }
  }
  tlsNrPersisted = tlsNrFrameValid;
  // 默认开启：首次升级（无迁移标记）落到 NVS，之后以用户手动设置为准。
  if (!marked) {
    Preferences pw;
    if (pw.begin(TLS_NR_NS, false)) {
      const size_t w1 = pw.putBool("eapNrOn", true);
      const size_t w2 = pw.putUChar("eapNrDefV1", 1u);
      pw.end();
      if (w1 > 0 && w2 > 0) on = true;
    }
  }
  tlsNrEnabled = on;
}

// 每上电周期最多写一次；只允许 Web 任务调用，CAN 任务绝不写 flash。
static void tlsNrPersistFrame() {
  if (tlsNrPersisted || !tlsNrFrameValid) return;
  const uint8_t n = (tlsNrFrameLen >= 1u && tlsNrFrameLen <= 8u) ? tlsNrFrameLen : 8u;
  char hex[17];
  for (uint8_t i = 0; i < n; i++)
    snprintf(hex + i * 2, 3, "%02X", tlsNrFrame[i]);
  hex[n * 2] = '\0';
  Preferences p;
  if (!p.begin(TLS_NR_NS, false)) return;
  const size_t a = p.putString(TLS_NR_KEY_HEX, hex);
  const size_t b = p.putUChar(TLS_NR_KEY_DLC, n);
  p.end();
  if (a > 0 && b > 0) tlsNrPersisted = true;
}

// ── 组帧 / 快铺窗口 ───────────────────────────────────────────
static void tlsNrBuildFrame(twai_message_t &out) {
  memset(&out, 0, sizeof(out));
  out.identifier = 0x331;
  out.extd = 0;
  out.rtr = 0;
  out.data_length_code = tlsNrFrameLen;
  for (uint8_t i = 0; i < tlsNrFrameLen; i++) out.data[i] = tlsNrFrame[i];
}

static void tlsNrOpenFastWindow(uint32_t now) {
  tlsNrArmedMs = now ? now : 1u;
  tlsNrLastReplayMs = now ? now : 1u;
  tlsNrFastUntilMs = tlsNrLastReplayMs + TLS_NR_FAST_WINDOW_MS;
  tlsNrFastSent = 0;
}

// ── 开机最优先补发（CAN B 刚上线、RX 任务还没起，setup 调）────────
static void tlsNrBootPrime() {
  if (tlsNrBootPrimeDone) return;
  tlsNrBootPrimeDone = true;
  if (!tlsNrEnabled || !tlsNrFrameValid) return;
  if (!bannedCar || !tlsscRestoreEnabled) return;
  if (!activeProfileTlsscRestoreSupported() || !activeCanBIsChassis()) return;
  if (!twaiReady || canTxAdministrativeHold || canUsbPassive()) return;

  twai_message_t out = {};
  tlsNrBuildFrame(out);
  uint8_t sent = 0;
  for (uint8_t i = 0; i < TLS_NR_BOOT_FRAMES; i++) {
    const esp_err_t err = canTxTwaiBootTransmit(&out, canTxEpochSnapshot());
    tlsNrLastErr = (int16_t)err;
    if (err == ESP_OK) { tlsNrBootOk++; sent++; }
    else               { tlsNrBootFail++; }
    if ((uint8_t)(i + 1u) < TLS_NR_BOOT_FRAMES) delay(TLS_NR_BOOT_GAP_MS);
  }
  if (sent) {
    const uint32_t now = (uint32_t)millis();
    tlsNrBurst = sent;
    tlsNrTotalFrames += sent;
    tlsNrOpenFastWindow(now);
  }
}

// ── 车辆休眠后再唤醒：重新补发缓存 0x331（CAN 监督检测到唤醒边沿时调用）──
// 板子常电时 setup 里的 tlsNrBootPrime() 早已执行完；车机休眠后再次上电会重新
// 读 DAS 配置，如果此时总线上没有补丁过的 0x331 就会锁存封禁并自动重启。
static void tlsNrOnVehicleWake() {
  tlsNrWakePrimeCount++;
  tlsNrArmedMs = 0;
  tlsNrBurst = 0;
  tlsNrLastReplayMs = 0;
  tlsNrStockMs = 0;
  if (!tlsNrEnabled || !tlsNrFrameValid) return;
  if (!bannedCar || !tlsscRestoreEnabled) return;
  if (!activeProfileTlsscRestoreSupported() || !activeCanBIsChassis()) return;
  if (!twaiReady || canTxAdministrativeHold || canUsbPassive()) return;

  twai_message_t out = {};
  tlsNrBuildFrame(out);
  uint8_t sent = 0;
  for (uint8_t i = 0; i < TLS_NR_BOOT_FRAMES; i++) {
    const esp_err_t err = canTxTwaiBootTransmit(&out, canTxEpochSnapshot());
    tlsNrLastErr = (int16_t)err;
    if (err == ESP_OK) { tlsNrWakePrimeOk++; sent++; }
    else               { tlsNrWakePrimeFail++; }
    if ((uint8_t)(i + 1u) < TLS_NR_BOOT_FRAMES) delay(TLS_NR_BOOT_GAP_MS);
  }
  if (sent) {
    const uint32_t now = (uint32_t)millis();
    tlsNrBurst = sent;
    tlsNrTotalFrames += sent;
    tlsNrOpenFastWindow(now);
  }
}

// 独立开关写入（Web 任务调用）：成功后立即生效；重新打开时清窗口，下一拍按需重开。
static bool tlsNrSetEnabled(bool on) {
  Preferences p;
  if (!p.begin(TLS_NR_NS, false)) return false;
  const size_t n = p.putBool("eapNrOn", on);
  p.putUChar("eapNrDefV1", 1u);
  p.end();
  if (n == 0) return false;
  tlsNrEnabled = on;
  if (on && tlsNrFrameValid && !tlsNrPersisted) tlsNrPersistFrame();
  tlsNrArmedMs = 0;
  tlsNrBurst = 0;
  tlsNrStockMs = 0;
  return true;
}

// ── 车端 0x331 观察：记录「车确实在自己发」+ 缓存补丁后载荷 ──
// 由 can_runtime.h 的 CAN B 分发调用。开关关着也缓存（只写 RAM），
// 用户开启 TLSSC restore 时不会白等一轮上电。
static void tlsNrObserve331(const twai_message_t &f) {
  if (f.extd || f.rtr || f.data_length_code < 1) return;
  if (activeProfileIsYl()) return;  // YL 0x331 路由未验证，不缓存
  tlsNrStockRx++;
  tlsNrStockMs = (uint32_t)millis();
  uint8_t patched[8] = {};
  const uint8_t n = f.data_length_code > 8 ? 8 : f.data_length_code;
  for (uint8_t i = 0; i < n; i++) patched[i] = f.data[i];
  // 与 3CAN eapNrObserve331 一致：高 2 位保留、低 6 位取 fsdHideGradeFor331()。
  patched[0] = (uint8_t)((patched[0] & 0xC0U) | (fsdHideGradeFor331() & 0x3FU));
  bool changed = (tlsNrFrameLen != n) || !tlsNrFrameValid;
  for (uint8_t i = 0; i < n && !changed; i++)
    if (tlsNrFrame[i] != patched[i]) changed = true;
  if (changed) {
    for (uint8_t i = 0; i < n; i++) tlsNrFrame[i] = patched[i];
    tlsNrFrameLen = n;
    tlsNrFrameValid = true;
    // RX 热路径绝不写 flash；落盘由 Web 任务（tlsNrStatusJson / webTask loop）完成。
  }
}

// ── 发一帧缓存 0x331（快铺窗口与 P 档保活共用）───────────────
// 走统一 canTxTwaiTransmit（屏障 BOTH 新鲜 + epoch + 管理员暂停 + admission）。
static bool tlsNrReplayOnce(uint32_t now) {
  twai_message_t out = {};
  tlsNrBuildFrame(out);
  const uint32_t epoch = canTxEpochSnapshot();
  const esp_err_t err = canTxTwaiTransmit(&out, epoch);
  tlsNrLastErr = (int16_t)err;
  if (err == ESP_ERR_TIMEOUT) {  // 屏障被别的注入短暂占用：本周期让位、不推进节流
    tlsNrReplayBusy++;
    return false;
  }
  if (err == ESP_ERR_INVALID_STATE) tlsNrGateReject++;
  if (tlsNrLastReplayMs == 0u) tlsNrFirstReplayMs = now ? now : 1u;
  tlsNrLastReplayMs = now ? now : 1u;
  if (err == ESP_OK) tlsNrReplayOk++;
  else tlsNrReplayFail++;
  return true;
}

// ── 主动补发：只在「P 档 + 非 AP + 非召唤 + 车辆醒着 + 原车 0x331 断流 >2s」时工作 ──
// 由 CAN 监督任务每 100 ms 调用（对齐 3CAN eapNrTick 的调用点）。
static void tlsNrTick() {
  if (!tlsNrEnabled) return;
  if (!bannedCar || !tlsscRestoreEnabled) return;
  if (!activeProfileTlsscRestoreSupported()) return;
  if (!activeCanBIsChassis()) return;
  if (!twaiReady || canTxAdministrativeHold || canUsbPassive()) return;

  const uint32_t now = (uint32_t)millis();
  // 车辆休眠 / 总线静默期间绝不补发（对齐 3CAN 2026-12-24 修复）：车锁车休眠后
  // 原车 0x331 断流 >2 s，若不拦会往睡着的车总线上灌最多 40 帧 0x331 —— 板子常电
  // 时等于自己当唤醒源，把车机反复拉起 / 重启。唤醒时刻统一由 tlsNrOnVehicleWake()。
  if (recoverySleeping || !tlsNrVehicleAwake(now)) {
    tlsNrArmedMs = 0;
    tlsNrBurst = 0;
    tlsNrLastReplayMs = 0;
    return;
  }
  // P 档空闲（非 AP、非召唤）：离开就停、窗口清零；下次驻车重新开窗。
  // 行驶 / AP / 召唤期间主动补发 0x331 会干扰车机（3CAN 已按此门控）。
  if (!tlsscParkedIdleNow()) {
    tlsNrArmedMs = 0;
    return;
  }
  // 原车 0x331 新鲜：被动读改重发已经在工作，主动补发让位，窗口暂停不计时。
  const bool stockFresh = tlsNrStockMs &&
      (uint32_t)(now - tlsNrStockMs) < TLS_NR_STOCK_FRESH_MS;
  if (stockFresh) {
    tlsNrYielded++;
    tlsNrArmedMs = 0;
    tlsNrBurst = 0;
    tlsNrLastReplayMs = 0;
    return;
  }
  // 上电 / 唤醒后 60 s 内 10 Hz 连续铺缓存帧（对齐 3CAN）：上面 stockFresh 已让位。
  if (tlsNrFastUntilMs != 0u && (int32_t)(now - tlsNrFastUntilMs) < 0 &&
      tlsNrFastSent < TLS_NR_FAST_MAX_FRAMES) {
    if (!tlsNrFrameValid) return;
    if (tlsNrLastReplayMs &&
        (uint32_t)(now - tlsNrLastReplayMs) < TLS_NR_FAST_PERIOD_MS) return;
    if (tlsNrReplayOnce(now)) { tlsNrFastSent++; tlsNrTotalFrames++; }
    return;
  }
  if (tlsNrArmedMs == 0) {
    // 原车 0x331 断流超过 2 秒，才算进入「需要主动种子」的窗口。
    tlsNrArmedMs = now ? now : 1u;
    tlsNrBurst = 0;
    tlsNrLastReplayMs = 0;
  }
  if ((uint32_t)(now - tlsNrArmedMs) > TLS_NR_WINDOW_MS) return;
  if (tlsNrBurst >= TLS_NR_MAX_FRAMES) return;
  if (!tlsNrFrameValid) { tlsNrReplaySkip++; return; }
  const uint32_t period = tlsNrBurst < TLS_NR_FAST_FRAMES
      ? TLS_NR_FAST_PERIOD_MS
      : (tlsNrBurst < TLS_NR_MID_FRAMES ? TLS_NR_MID_PERIOD_MS : TLS_NR_LATE_PERIOD_MS);
  if (tlsNrLastReplayMs && (uint32_t)(now - tlsNrLastReplayMs) < period) return;
  if (tlsNrReplayOnce(now)) { tlsNrBurst++; tlsNrTotalFrames++; }
}

static const char *tlsNrErrName() {
  switch ((uint16_t)tlsNrLastErr) {
    case 0: return "OK";
    case 0x107: return "TX-busy";
    case 0x103: return "gate-closed";
    case 0x10B: return "send-failed";
    default: return "other";
  }
}

// /api/eap-norestart/stats 的 JSON（字段对齐 3CAN eapNrJson 的主要项）。
static String eapNrSwitchJson() {
  tlsNrPersistFrame();
  const uint32_t now = (uint32_t)millis();
  const bool stockFresh = tlsNrStockMs != 0u &&
      (uint32_t)(now - tlsNrStockMs) < TLS_NR_STOCK_FRESH_MS;
  const bool parkIdle = tlsscParkedIdleNow();
  String j = "{";
  j += "\"ok\":true";
  j += ",\"enabled\":"; j += tlsNrEnabled ? "true" : "false";
  j += ",\"active\":"; j += tlsNrActive() ? "true" : "false";
  j += ",\"prereq\":"; j += (bannedCar && tlsscRestoreEnabled) ? "true" : "false";
  j += ",\"banned\":"; j += bannedCar ? "true" : "false";
  j += ",\"restore\":"; j += tlsscRestoreEnabled ? "true" : "false";
  j += ",\"parkIdle\":"; j += parkIdle ? "true" : "false";
  j += ",\"stockFresh\":"; j += stockFresh ? "true" : "false";
  j += ",\"sleeping\":"; j += recoverySleeping ? "true" : "false";
  j += ",\"busAwake\":"; j += tlsNrVehicleAwake(now) ? "true" : "false";
  j += ",\"frameLimit\":"; j += String((unsigned)TLS_NR_MAX_FRAMES);
  j += ",\"windowLimitMs\":"; j += String((unsigned long)TLS_NR_WINDOW_MS);
  j += ",\"cacheValid\":"; j += tlsNrFrameValid ? "true" : "false";
  j += ",\"burst\":"; j += String((unsigned)tlsNrBurst);
  j += ",\"fastSent\":"; j += String((unsigned)tlsNrFastSent);
  j += ",\"replayOk\":"; j += String((unsigned long)tlsNrReplayOk);
  j += ",\"replayFail\":"; j += String((unsigned long)tlsNrReplayFail);
  j += ",\"replaySkip\":"; j += String((unsigned long)tlsNrReplaySkip);
  j += "}";
  return j;
}

// ── 状态 JSON（Web 任务调用；顺便完成 NVS 落盘）────────────────
static String tlsNrStatusJson() {
  tlsNrPersistFrame();  // 只在 Web 任务写 flash
  const uint32_t now = (uint32_t)millis();
  const bool stockFresh = tlsNrStockMs != 0u &&
      (uint32_t)(now - tlsNrStockMs) < TLS_NR_STOCK_FRESH_MS;
  const bool parkIdle = tlsscParkedIdleNow();
  String j = "{";
  j += "\"active\":"; j += tlsNrActive() ? "true" : "false";
  j += ",\"switchEnabled\":"; j += tlsNrEnabled ? "true" : "false";
  j += ",\"banned\":"; j += bannedCar ? "true" : "false";
  j += ",\"restore\":"; j += tlsscRestoreEnabled ? "true" : "false";
  j += ",\"sleeping\":"; j += recoverySleeping ? "true" : "false";
  j += ",\"busAwake\":"; j += tlsNrVehicleAwake(now) ? "true" : "false";
  j += ",\"parkIdle\":"; j += parkIdle ? "true" : "false";
  j += ",\"stockFresh\":"; j += stockFresh ? "true" : "false";
  j += ",\"cacheValid\":"; j += tlsNrFrameValid ? "true" : "false";
  j += ",\"cacheLen\":"; j += String((unsigned)tlsNrFrameLen);
  j += ",\"cacheHex\":\"";
  if (tlsNrFrameValid) {
    const uint8_t n = tlsNrFrameLen > 8 ? 8 : tlsNrFrameLen;
    for (uint8_t i = 0; i < n; i++) {
      char b[3];
      snprintf(b, sizeof(b), "%02X", tlsNrFrame[i]);
      j += b;
    }
  }
  j += "\"";
  j += ",\"stockRx\":"; j += String((unsigned long)tlsNrStockRx);
  j += ",\"replayOk\":"; j += String((unsigned long)tlsNrReplayOk);
  j += ",\"replayFail\":"; j += String((unsigned long)tlsNrReplayFail);
  j += ",\"replayBusy\":"; j += String((unsigned long)tlsNrReplayBusy);
  j += ",\"gateReject\":"; j += String((unsigned long)tlsNrGateReject);
  j += ",\"replaySkip\":"; j += String((unsigned long)tlsNrReplaySkip);
  j += ",\"yielded\":"; j += String((unsigned long)tlsNrYielded);
  j += ",\"firstReplayMs\":"; j += String((unsigned long)tlsNrFirstReplayMs);
  j += ",\"burst\":"; j += String((unsigned)tlsNrBurst);
  j += ",\"totalFrames\":"; j += String((unsigned long)tlsNrTotalFrames);
  j += ",\"maxWindowFrames\":"; j += String((unsigned)TLS_NR_MAX_FRAMES);
  j += ",\"bootOk\":"; j += String((unsigned long)tlsNrBootOk);
  j += ",\"bootFail\":"; j += String((unsigned long)tlsNrBootFail);
  j += ",\"bootPrimeDone\":"; j += tlsNrBootPrimeDone ? "true" : "false";
  j += ",\"wakePrimeCount\":"; j += String((unsigned long)tlsNrWakePrimeCount);
  j += ",\"wakePrimeOk\":"; j += String((unsigned long)tlsNrWakePrimeOk);
  j += ",\"wakePrimeFail\":"; j += String((unsigned long)tlsNrWakePrimeFail);
  j += ",\"fastSent\":"; j += String((unsigned)tlsNrFastSent);
  j += ",\"fastLeftMs\":";
  if (tlsNrFastUntilMs && (int32_t)(now - tlsNrFastUntilMs) < 0)
    j += String((unsigned long)(tlsNrFastUntilMs - now));
  else j += "0";
  j += ",\"windowLimitMs\":"; j += String((unsigned long)TLS_NR_WINDOW_MS);
  j += ",\"windowLeftMs\":";
  if (!parkIdle || stockFresh || tlsNrArmedMs == 0) j += "0";
  else {
    const uint32_t used = now - tlsNrArmedMs;
    j += String((unsigned long)(used > TLS_NR_WINDOW_MS ? 0 : (TLS_NR_WINDOW_MS - used)));
  }
  j += ",\"fastWindowMs\":"; j += String((unsigned long)TLS_NR_FAST_WINDOW_MS);
  j += ",\"lastErr\":"; j += String((int)tlsNrLastErr);
  j += ",\"lastErrName\":\""; j += tlsNrErrName();
  j += "\"}";
  return j;
}
