#pragma once
// Service Mode entry (0x339 VCSEC_authentication) — 移植自 P4-CAN Universal service_settings.h，
// 适配本板 2 路 CAN：bus 1 = CAN A（MCP2515），bus 2 = CAN B（TWAI），0 = 无效。
//
// 语义与 P4 版一致：
//   1) 有实车 0x339 模板时，镜像模板、只把 d5 bit7 抬起来，在收到模板的那一路立刻回发；
//   2) 没有模板（老款车停着不发 0x339）时，按 BODY/CHASSIS 两路轮询盲发，120 ms 一次；
//   3) 模板路线 1.2 s 内没等到 0x284 d0 bit3（UI_serviceMode）回显，就向另一路 250 ms 一次扇出；
//   4) 整个尝试 12 s 后过期，最多发 24 帧；全部只在 RAM，重启不重放。
static constexpr uint8_t SERVICE_MODE_BUS_COUNT = 3u;  // index 0 未用；1=CAN A，2=CAN B
static constexpr uint16_t SERVICE_MODE_ID = 0x339u;          // VCSEC_authentication
static constexpr uint16_t SERVICE_MODE_ECHO_ID = 0x284u;     // UI_vehicleModes
static constexpr uint8_t SERVICE_MODE_D5 = 5u;
static constexpr uint8_t SERVICE_MODE_D5_SET = 0x80u;        // d5 bit7 = request
static constexpr uint8_t SERVICE_MODE_D5_CLEAR = 0x7Fu;
static constexpr uint8_t SERVICE_MODE_ECHO_D0 = 0u;
static constexpr uint8_t SERVICE_MODE_ECHO_MASK = 0x08u;     // d0 bit3 UI_serviceMode
static constexpr uint8_t SERVICE_MODE_MAX_TX = 24u;
static constexpr uint32_t SERVICE_MODE_TEMPLATE_VALID_MS = 1500u;
static constexpr uint32_t SERVICE_MODE_PENDING_TIMEOUT_MS = 12000u;
static constexpr uint32_t SERVICE_MODE_BLIND_RETRY_MS = 120u;
static constexpr uint32_t SERVICE_MODE_FANOUT_DELAY_MS = 1200u;
static constexpr uint32_t SERVICE_MODE_FANOUT_RETRY_MS = 250u;

static portMUX_TYPE serviceSettingsMux = portMUX_INITIALIZER_UNLOCKED;

// 文档里的车型帧形状，仅在没抓到实车 0x339 时用于盲发。
static uint8_t serviceModeTemplate[8] = {0x05u, 0xF1u, 0xFEu, 0x00u, 0x80u, 0x02u, 0x80u, 0x08u};
static uint8_t serviceModeTemplateDlc = 8u;
static bool serviceModeTemplateLive = false;
static uint32_t serviceModeTemplateMs = 0u;
static uint8_t serviceModeTemplateBus = 0xFFu;
static bool serviceModePending = false;
static uint8_t serviceModeTxCount = 0u;
static uint32_t serviceModeTxOk = 0u, serviceModeTxFail = 0u;
static bool serviceModeEchoSeen = false;
static uint32_t serviceModeEchoMs = 0u;
static uint8_t serviceModeEchoBus = 0xFFu;
static uint32_t serviceModeArmedMs = 0u;
static uint32_t serviceModeLastBlindMs = 0u;
static uint32_t serviceModeLastFanoutMs = 0u;
static uint8_t serviceModeBlindNext = 0u;
static uint8_t serviceModeFanoutNext = 0u;
static uint16_t serviceModeTxByBus[SERVICE_MODE_BUS_COUNT] = {};
static uint32_t serviceMode339LastMs[SERVICE_MODE_BUS_COUNT] = {};
static uint16_t serviceMode339Count[SERVICE_MODE_BUS_COUNT] = {};
static uint16_t serviceMode284Count[SERVICE_MODE_BUS_COUNT] = {};
static uint8_t serviceMode339Last[SERVICE_MODE_BUS_COUNT][8] = {};

// 该拓扑下 BODY 所在的物理路（1=CAN A / 2=CAN B / 0=不可用）。
static uint8_t serviceModeDefaultBus() {
  if (!vehicleProfileTopologyValid(activeVehicleProfile, activeVehicleTopology)) return 0u;
  if (activeProfileUsesYlTopology()) return 2u;
  return activeCanAIsBody() ? 1u : 0u;
}

static bool serviceModeValidateRouteCanA(struct can_frame *, void *context) {
  return labMenuEnabled && context && *static_cast<uint8_t *>(context) == 1u;
}
static bool serviceModeValidateRouteCanB(twai_message_t *, void *context) {
  return labMenuEnabled && context && *static_cast<uint8_t *>(context) == 2u;
}

// 最近一次实车 0x339 出现的那一路；都没见过则退回拓扑默认的 BODY 路。
static uint8_t serviceModePickTemplateBus() {
  uint8_t best = 0u;
  uint32_t bestMs = 0u;
  for (uint8_t b = 1u; b < SERVICE_MODE_BUS_COUNT; ++b) {
    const uint32_t m = serviceMode339LastMs[b];
    if (m == 0u) continue;
    if (bestMs == 0u || (int32_t)(m - bestMs) > 0) { bestMs = m; best = b; }
  }
  return best != 0u ? best : serviceModeDefaultBus();
}

static bool serviceModeSendOnBus(uint8_t bus, const uint8_t *payload, uint8_t dlc, bool request) {
  if ((bus != 1u && bus != 2u) || !payload) return false;
  if (canTxAdministrativeHold || canUsbPassive()) return false;
  const uint32_t epoch = canTxEpochSnapshot();
  if (epoch == 0u) return false;
  uint8_t data[8] = {0};
  const uint8_t n = dlc > 8u ? 8u : dlc;
  memcpy(data, payload, n);
  data[SERVICE_MODE_D5] =
      (uint8_t)((data[SERVICE_MODE_D5] & SERVICE_MODE_D5_CLEAR) | (request ? SERVICE_MODE_D5_SET : 0u));
  bool ok = false;
  if (bus == 1u) {
    if (!mcpReady) return false;
    struct can_frame frame = {};
    frame.can_id = SERVICE_MODE_ID;
    frame.can_dlc = 8u;
    memcpy(frame.data, data, 8u);
    MCP2515::ERROR err = MCP2515::ERROR_FAIL;
    uint8_t ctx = 1u;
    ok = canTxMcpSendValidated(&frame, epoch, serviceModeValidateRouteCanA, &ctx, err) &&
         err == MCP2515::ERROR_OK;
  } else {
    if (!twaiReady) return false;
    twai_message_t frame = {};
    frame.identifier = SERVICE_MODE_ID;
    frame.data_length_code = 8u;
    memcpy(frame.data, data, 8u);
    uint8_t ctx = 2u;
    ok = canTxTwaiTransmitValidated(&frame, epoch, CAN_TX_FRESH_BOTH,
                                    serviceModeValidateRouteCanB, &ctx) == ESP_OK;
  }
  portENTER_CRITICAL(&serviceSettingsMux);
  if (ok) {
    serviceModeTxOk++;
    if (serviceModeTxCount < 255u) serviceModeTxCount++;
    if (serviceModeTxByBus[bus] < 0xFFFFu) serviceModeTxByBus[bus]++;
  } else {
    serviceModeTxFail++;
  }
  portEXIT_CRITICAL(&serviceSettingsMux);
  return ok;
}

// 用当前模板（实车镜像或文档形状）发送一帧；request=true 抬 d5 bit7。
static bool serviceModeTransmitOn(uint8_t bus, bool request) {
  if (bus != 1u && bus != 2u) return false;
  uint8_t buf[8] = {0};
  uint8_t dlc = 8u;
  portENTER_CRITICAL(&serviceSettingsMux);
  dlc = serviceModeTemplateDlc;
  memcpy(buf, serviceModeTemplate, 8u);
  portEXIT_CRITICAL(&serviceSettingsMux);
  return serviceModeSendOnBus(bus, buf, dlc, request);
}

// 盲发：两路轮询。
static uint8_t serviceModeBlindBus() {
  for (uint8_t i = 0u; i < 2u; ++i) {
    const uint8_t b = (uint8_t)(1u + ((serviceModeBlindNext + i) % 2u));
    serviceModeBlindNext = (uint8_t)(1u + ((b - 1u + 1u) % 2u));
    if (b == 1u && !mcpReady) continue;
    if (b == 2u && !twaiReady) continue;
    return b;
  }
  return serviceModePickTemplateBus();
}

// 模板扇出：挑另一路。
static uint8_t serviceModeFanoutBus(uint8_t templateBus) {
  for (uint8_t i = 0u; i < 2u; ++i) {
    const uint8_t b = (uint8_t)(1u + ((serviceModeFanoutNext + i) % 2u));
    serviceModeFanoutNext = (uint8_t)(1u + ((b - 1u + 1u) % 2u));
    if (b == templateBus) continue;
    if (b == 1u && !mcpReady) continue;
    if (b == 2u && !twaiReady) continue;
    return b;
  }
  return serviceModePickTemplateBus();
}

// 一次点击 = 一个 armed 请求：立刻发一帧，之后 tick 持续重试/扇出直到车确认或 12 s 过期。
static bool serviceSettingsEnter() {
  if (!labMenuEnabled) return false;
  if (canTxAdministrativeHold || canUsbPassive() || canTxEpochSnapshot() == 0u) return false;
  const uint32_t now = (uint32_t)millis();
  portENTER_CRITICAL(&serviceSettingsMux);
  serviceModePending = true;
  serviceModeEchoSeen = false;
  serviceModeEchoBus = 0xFFu;
  serviceModeTxCount = 0u;
  for (uint8_t b = 0u; b < SERVICE_MODE_BUS_COUNT; ++b) serviceModeTxByBus[b] = 0u;
  serviceModeArmedMs = now;
  serviceModeLastBlindMs = now - 0x80000000u;  // 让 tick 立即接手
  serviceModeLastFanoutMs = now;
  portEXIT_CRITICAL(&serviceSettingsMux);
  (void)serviceModeTransmitOn(serviceModePickTemplateBus(), true);
  return true;
}

static void serviceSettingsTick(uint32_t nowMs) {
  portENTER_CRITICAL(&serviceSettingsMux);
  const bool pending = serviceModePending;
  const uint8_t count = serviceModeTxCount;
  const uint32_t armed = serviceModeArmedMs;
  const bool live = serviceModeTemplateLive &&
      (uint32_t)(nowMs - serviceModeTemplateMs) <= SERVICE_MODE_TEMPLATE_VALID_MS;
  const uint32_t lastBlind = serviceModeLastBlindMs;
  const uint32_t lastFanout = serviceModeLastFanoutMs;
  const uint8_t tplBus = serviceModeTemplateBus;
  portEXIT_CRITICAL(&serviceSettingsMux);
  if (!pending) return;
  if ((uint32_t)(nowMs - armed) >= SERVICE_MODE_PENDING_TIMEOUT_MS) {
    portENTER_CRITICAL(&serviceSettingsMux);
    serviceModePending = false;
    portEXIT_CRITICAL(&serviceSettingsMux);
    return;
  }
  if (count >= SERVICE_MODE_MAX_TX) return;
  if (live) {
    // 模板路线靠 RX 钩子每帧镜像一次；1.2 s 仍没回显就扇出到另一路。
    if ((uint32_t)(nowMs - armed) < SERVICE_MODE_FANOUT_DELAY_MS) return;
    if ((uint32_t)(nowMs - lastFanout) < SERVICE_MODE_FANOUT_RETRY_MS) return;
    portENTER_CRITICAL(&serviceSettingsMux);
    serviceModeLastFanoutMs = nowMs;
    portEXIT_CRITICAL(&serviceSettingsMux);
    (void)serviceModeTransmitOn(serviceModeFanoutBus(tplBus), true);
    return;
  }
  if ((uint32_t)(nowMs - lastBlind) < SERVICE_MODE_BLIND_RETRY_MS) return;
  portENTER_CRITICAL(&serviceSettingsMux);
  serviceModeLastBlindMs = nowMs;
  portEXIT_CRITICAL(&serviceSettingsMux);
  (void)serviceModeTransmitOn(serviceModeBlindBus(), true);
}

// 两路 RX 循环都调用：缓存实车 0x339 模板、armed 时按帧镜像、盯 0x284 回显。
static void serviceModeObserve(uint8_t bus, uint16_t id, uint8_t dlc,
                               const uint8_t *data, uint32_t ms) {
  if (!data || bus == 0u || bus >= SERVICE_MODE_BUS_COUNT) return;
  if (id == SERVICE_MODE_ID && dlc >= (uint8_t)(SERVICE_MODE_D5 + 1u)) {
    uint8_t target = 0u;
    portENTER_CRITICAL(&serviceSettingsMux);
    if (serviceMode339Count[bus] < 0xFFFFu) serviceMode339Count[bus]++;
    serviceMode339LastMs[bus] = ms;
    memcpy(serviceMode339Last[bus], data, 8u);
    portEXIT_CRITICAL(&serviceSettingsMux);
    target = serviceModePickTemplateBus();
    portENTER_CRITICAL(&serviceSettingsMux);
    if (bus == target) {
      memcpy(serviceModeTemplate, data, 8u);
      serviceModeTemplateDlc = dlc;
      serviceModeTemplateLive = true;
      serviceModeTemplateMs = ms;
      serviceModeTemplateBus = bus;
    }
    const bool pending = serviceModePending;
    const uint8_t count = serviceModeTxCount;
    portEXIT_CRITICAL(&serviceSettingsMux);
    if (bus == target && pending && count < SERVICE_MODE_MAX_TX)
      (void)serviceModeTransmitOn(bus, true);
    return;
  }
  if (id == SERVICE_MODE_ECHO_ID && dlc >= 1u) {
    portENTER_CRITICAL(&serviceSettingsMux);
    if (serviceMode284Count[bus] < 0xFFFFu) serviceMode284Count[bus]++;
    if ((data[SERVICE_MODE_ECHO_D0] & SERVICE_MODE_ECHO_MASK) != 0u) {
      serviceModeEchoSeen = true;
      serviceModeEchoMs = ms;
      serviceModeEchoBus = bus;
      serviceModePending = false;
    }
    portEXIT_CRITICAL(&serviceSettingsMux);
  }
}

struct ServiceModeSnapshot {
  bool pending, echoSeen, templateLive;
  uint8_t templateBus, echoBus, defaultBus, templateDlc;
  uint32_t txOk, txFail, txCount, armedMs, echoMs, templateMs;
  uint16_t txByBus[SERVICE_MODE_BUS_COUNT];
  uint16_t count339[SERVICE_MODE_BUS_COUNT];
  uint16_t count284[SERVICE_MODE_BUS_COUNT];
  uint8_t templateData[8];
};

static void serviceModeSnapshotRead(ServiceModeSnapshot &out) {
  memset(&out, 0, sizeof(out));
  out.defaultBus = serviceModeDefaultBus();
  out.templateBus = 0xFFu;
  out.echoBus = 0xFFu;
  portENTER_CRITICAL(&serviceSettingsMux);
  out.pending = serviceModePending;
  out.echoSeen = serviceModeEchoSeen;
  out.templateLive = serviceModeTemplateLive;
  out.templateBus = serviceModeTemplateBus;
  out.echoBus = serviceModeEchoBus;
  out.templateDlc = serviceModeTemplateDlc;
  out.txOk = serviceModeTxOk;
  out.txFail = serviceModeTxFail;
  out.txCount = serviceModeTxCount;
  out.armedMs = serviceModeArmedMs;
  out.echoMs = serviceModeEchoMs;
  out.templateMs = serviceModeTemplateMs;
  memcpy(out.txByBus, serviceModeTxByBus, sizeof(out.txByBus));
  memcpy(out.count339, serviceMode339Count, sizeof(out.count339));
  memcpy(out.count284, serviceMode284Count, sizeof(out.count284));
  memcpy(out.templateData, serviceModeTemplate, sizeof(out.templateData));
  portEXIT_CRITICAL(&serviceSettingsMux);
}
