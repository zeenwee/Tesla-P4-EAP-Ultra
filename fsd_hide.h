#pragma once
// ─────────────────────────────────────────────────────────────
// 隐藏 FSD 界面 / 权益等级 — 移植自 P4-CAN Universal fsd_hide.h
// 0x7FF (GTW_carConfig) mux2：把 data[5] bit3..2 换成权益等级（tier 2/3）重发。
//   data[5] = (data[5] & 0xE3) | (tier << 2)
//   tier = (grade == 3) ? 3 : 2
// A/B 两条总线各自 250 ms 节流、各自计数；召唤/AP 激活立即停发并挂 30 s 冷却；
// 只在 P 挡 + 车速有效新鲜且为 0（raw 500..508）时改写；mux2 精确判 data[0]==2。
// 配置一次 3 字节 blob：命名空间 "fsdhide"、键 "cfg_v1"。
// 适配：本板 CAN A 是 MCP2515（用 canTxMcpSend）、CAN B 是 TWAI（用 canTxTwaiTransmit）。
// ─────────────────────────────────────────────────────────────

#define FSD_HIDE_NS             "fsdhide"
#define FSD_HIDE_KEY_CFG        "cfg_v1"

#define FSD_HIDE_TIER_FSD       3u
#define FSD_HIDE_TIER_EAP       2u
#define FSD_HIDE_THROTTLE_MS    250u
#define FSD_HIDE_COOLDOWN_MS    30000u
#define FSD_HIDE_SPEED_RAW_MIN  500u
#define FSD_HIDE_SPEED_RAW_MAX  508u
#define FSD_HIDE_SPEED_FRESH_MS 2000u

static volatile bool    fsdHideEnabled = false;
static volatile bool    fsdHideRewrite = false;
static volatile uint8_t fsdHideGrade   = FSD_HIDE_TIER_EAP;

static volatile uint32_t fsdHideRxA = 0;
static volatile uint32_t fsdHideRxB = 0;
static volatile uint32_t fsdHideTxA = 0;
static volatile uint32_t fsdHideTxB = 0;
static volatile uint32_t fsdHideTxFail = 0;
static volatile uint32_t fsdHideSkipSummon = 0;
static volatile uint32_t fsdHideSkipContext = 0;
static volatile uint32_t fsdHideSkipQueue = 0;
static volatile uint32_t fsdHideSkipThrottle = 0;
static volatile uint32_t fsdHideLastOkMs = 0;
static volatile uint32_t fsdHideCooldownUntil = 0;
static volatile uint32_t fsdHideLastRewriteA = 0;
static volatile uint32_t fsdHideLastRewriteB = 0;
static volatile uint8_t  fsdHideLastTier = 0;
static volatile uint8_t  fsdHideRaw5 = 0;

static inline uint8_t fsdHideTierOf(uint8_t grade) {
  return grade == FSD_HIDE_TIER_FSD ? 3u : 2u;
}

// tier → 0x331 权益码（byte0 低 6 位）
static inline uint8_t fsdHideGradeTo331(uint8_t tier) {
  return tier == FSD_HIDE_TIER_FSD ? 0x1Bu : 0x12u;
}

static void fsdHideLoad() {
  uint8_t buf[3] = {0u, 0u, FSD_HIDE_TIER_EAP};
  bool got = false;
  Preferences p;
  if (p.begin(FSD_HIDE_NS, true)) {
    if (p.getBytesLength(FSD_HIDE_KEY_CFG) == 3u) {
      p.getBytes(FSD_HIDE_KEY_CFG, buf, 3u);
      got = true;
    }
    p.end();
  }
  if (!got) {
    Preferences q;
    if (q.begin("features", true)) {
      buf[0] = q.getBool("fsdHideOn", false) ? 1u : 0u;
      buf[1] = q.getBool("fsdHideRw", false) ? 1u : 0u;
      const uint8_t old = q.getUChar("fsdHideGr", FSD_HIDE_TIER_EAP);
      buf[2] = (old == 0x1Bu || old == FSD_HIDE_TIER_FSD) ? FSD_HIDE_TIER_FSD : FSD_HIDE_TIER_EAP;
      q.end();
    }
  }
  if (buf[2] != FSD_HIDE_TIER_FSD && buf[2] != FSD_HIDE_TIER_EAP) buf[2] = FSD_HIDE_TIER_EAP;
  fsdHideEnabled = buf[0] != 0u;
  fsdHideRewrite = buf[1] != 0u;
  fsdHideGrade   = buf[2];
}

static bool fsdHideCommit(bool en, bool rw, uint8_t gr) {
  if (gr != FSD_HIDE_TIER_FSD && gr != FSD_HIDE_TIER_EAP) return false;
  const uint8_t buf[3] = {(uint8_t)(en ? 1u : 0u), (uint8_t)(rw ? 1u : 0u), gr};
  Preferences p;
  if (!p.begin(FSD_HIDE_NS, false)) return false;
  const bool ok = (p.putBytes(FSD_HIDE_KEY_CFG, buf, 3u) == 3u);
  p.end();
  if (!ok) return false;
  fsdHideEnabled = en;
  fsdHideRewrite = rw;
  fsdHideGrade   = gr;
  return true;
}

// bus: 0 = CAN A，1 = CAN B
static void fsdHideObserve7ffRaw(bool extd, bool rtr, uint8_t dlc,
                                 const uint8_t *data, uint8_t bus) {
  if (extd || rtr || dlc != 8u || !data) return;
  if (!fsdHideEnabled) return;

  const uint32_t now = (uint32_t)millis();
  const bool onA = (bus == 0u);

  portENTER_CRITICAL(&stateMux);
  if (onA) fsdHideRxA++; else fsdHideRxB++;
  fsdHideRaw5 = data[5];
  const uint32_t lastRw = onA ? fsdHideLastRewriteA : fsdHideLastRewriteB;
  if ((uint32_t)(now - lastRw) < FSD_HIDE_THROTTLE_MS) {
    fsdHideSkipThrottle++;
    portEXIT_CRITICAL(&stateMux);
    return;
  }
  portEXIT_CRITICAL(&stateMux);

  // 召唤 / AP 激活：硬停发并挂 30 秒冷却
  portENTER_CRITICAL(&stateMux);
  const bool summonActive = gateSummoning || gateAPActive;
  portEXIT_CRITICAL(&stateMux);
  if (summonActive) {
    portENTER_CRITICAL(&stateMux);
    fsdHideCooldownUntil = now + FSD_HIDE_COOLDOWN_MS;
    fsdHideSkipSummon++;
    portEXIT_CRITICAL(&stateMux);
    return;
  }
  if (fsdHideCooldownUntil != 0u && (int32_t)(now - fsdHideCooldownUntil) < 0) {
    portENTER_CRITICAL(&stateMux);
    fsdHideSkipSummon++;
    portEXIT_CRITICAL(&stateMux);
    return;
  }

  // 工况：P 挡 + 车速有效新鲜 + 车速为 0（raw 500..508）
  portENTER_CRITICAL(&stateMux);
  const bool parked = gateParked;
  portEXIT_CRITICAL(&stateMux);
  const uint16_t raw = nagCtx.vehicleSpeedRaw;
  const unsigned long spdMs = nagCtx.lastVehicleSpeedMs;
  const bool speedFresh = nagCtx.vehicleSpeedValid && spdMs != 0u &&
                          (uint32_t)(now - (uint32_t)spdMs) < FSD_HIDE_SPEED_FRESH_MS;
  const bool speedZero = speedFresh &&
                         raw >= FSD_HIDE_SPEED_RAW_MIN && raw <= FSD_HIDE_SPEED_RAW_MAX;
  if (!parked || !speedZero) {
    portENTER_CRITICAL(&stateMux);
    fsdHideSkipContext++;
    portEXIT_CRITICAL(&stateMux);
    return;
  }

  if (!twaiNonSummonAdmissionOpen()) {
    portENTER_CRITICAL(&stateMux);
    fsdHideSkipQueue++;
    portEXIT_CRITICAL(&stateMux);
    return;
  }

  // mux2 精确判定
  if (data[0] != 0x02u) return;

  uint8_t d[8];
  memcpy(d, data, 8u);
  const uint8_t tier = fsdHideTierOf(fsdHideGrade);
  d[5] = (uint8_t)((d[5] & 0xE3u) | (uint8_t)((tier & 0x07u) << 2));

  const uint32_t txEpoch = canTxEpochSnapshot();
  bool ok = false;
  if (onA) {
    if (mcpReady) {
      struct can_frame cf = {};
      cf.can_id = 0x7FFu;
      cf.can_dlc = 8u;
      memcpy(cf.data, d, 8u);
      MCP2515::ERROR errOut = MCP2515::ERROR_FAIL;
      ok = canTxMcpSend(&cf, txEpoch, errOut, nullptr) && errOut == MCP2515::ERROR_OK;
    }
  } else {
    if (twaiReady) {
      twai_message_t out = {};
      out.identifier = 0x7FFu;
      out.extd = 0;
      out.rtr = 0;
      out.data_length_code = 8u;
      memcpy(out.data, d, 8u);
      ok = canTxTwaiTransmit(&out, txEpoch) == ESP_OK;
    }
  }

  portENTER_CRITICAL(&stateMux);
  if (ok) {
    if (onA) { fsdHideTxA++; fsdHideLastRewriteA = now; }
    else     { fsdHideTxB++; fsdHideLastRewriteB = now; }
    fsdHideLastTier = fsdHideTierOf(fsdHideGrade);
    fsdHideLastOkMs = now;
  } else {
    fsdHideTxFail++;
  }
  portEXIT_CRITICAL(&stateMux);
}

static void fsdHideObserve7ff(const twai_message_t &src, uint8_t bus) {
  fsdHideObserve7ffRaw(src.extd != 0, src.rtr != 0, src.data_length_code, src.data, bus);
}

// 「改写权益等级」关着时保持原来的 0x1B 行为。
static inline uint8_t fsdHideGradeFor331() {
  return fsdHideRewrite ? fsdHideGradeTo331(fsdHideGrade) : 0x1Bu;
}

static String fsdHideJson() {
  portENTER_CRITICAL(&stateMux);
  const bool en = fsdHideEnabled, rw = fsdHideRewrite;
  const uint8_t gr = fsdHideGrade;
  const uint32_t rxA = fsdHideRxA, rxB = fsdHideRxB;
  const uint32_t txA = fsdHideTxA, txB = fsdHideTxB;
  const uint32_t txFail = fsdHideTxFail;
  const uint32_t skSummon = fsdHideSkipSummon, skCtx = fsdHideSkipContext;
  const uint32_t skQueue = fsdHideSkipQueue, skThrottle = fsdHideSkipThrottle;
  const uint32_t lastOk = fsdHideLastOkMs;
  const uint8_t lastTier = fsdHideLastTier;
  portEXIT_CRITICAL(&stateMux);

  const uint32_t now = (uint32_t)millis();
  String j;
  j.reserve(380);
  j += "{\"enabled\":";        j += en ? "true" : "false";
  j += ",\"rewriteGrade\":";  j += rw ? "true" : "false";
  j += ",\"grade\":";         j += String((int)gr);
  j += ",\"gradeRaw\":";      j += String((int)fsdHideGradeTo331(gr));
  j += ",\"targetTier\":";    j += String((int)fsdHideTierOf(gr));
  j += ",\"rxA\":";           j += String(rxA);
  j += ",\"rxB\":";           j += String(rxB);
  j += ",\"txA\":";           j += String(txA);
  j += ",\"txB\":";           j += String(txB);
  j += ",\"skipSummon\":";    j += String(skSummon);
  j += ",\"skipContext\":";   j += String(skCtx);
  j += ",\"skipQueue\":";     j += String(skQueue);
  j += ",\"skipThrottle\":";  j += String(skThrottle);
  j += ",\"txFail\":";        j += String(txFail);
  j += ",\"lastTier\":";      j += String((int)lastTier);
  j += ",\"lastAgeMs\":";     j += String(lastOk ? (uint32_t)(now - lastOk) : 999999u);
  j += ",\"cooldownRemainingMs\":0}";
  return j;
}
