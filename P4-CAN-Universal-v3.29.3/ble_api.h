#pragma once
// ══════════════════════════════════════════════════════════════════════
// ble_api.h —— 给 App 用的 BLE 外设接口（GATT + 配对/绑定 + 调现有 HTTP API）
//
// 广播名：JIANG-P4-3can
// GATT 服务（与常见 BLE UART / NUS 相同 UUID，方便 App/调试工具直接使用）：
//   6E400001-B5A3-F393-E0A9-E50E24DCCA9E  Service
//   6E400002-B5A3-F393-E0A9-E50E24DCCA9E  RX（手机写入请求，要求加密/配对）
//   6E400003-B5A3-F393-E0A9-E50E24DCCA9E  TX（设备用 Notify 回响应，需订阅）
//
// 请求/响应：UTF-8 文本流，每行一条 JSON（\n 结尾；大响应会自动拆成多个 Notify，App 拼到换行为止）
//   请求：
//     {"id":1,"method":"GET","path":"/api/system/stats"}
//     {"id":2,"method":"POST","path":"/api/nag/update?enabled=0"}
//     {"id":3,"method":"POST","path":"/api/wifi/apply","body":"ssid=xx&password=yy"}
//     （也支持极简写法：GET /api/system/stats）
//   响应：
//     {"id":1,"ok":true,"status":200,"body":{...原始 /api JSON...}}
//     {"id":1,"ok":false,"status":404,"error":"not-found"} 等
//   只允许 /api/ 开头的路径，复用设备全部 HTTP API（由 P4WebServer capture 调度）。
//
// 配对：NimBLE，Just Works + LE Secure Connections + Bonding（NVS 持久化），
//      连上后主动发 Security Request，手机端会弹配对确认；RX 写入要求加密。
// 与 S3XY 蓝牙共存：同一 NimBLE 栈；本模块先接管后 S3XY 关闭时不再 deinit 整栈。
// ══════════════════════════════════════════════════════════════════════

#include <BLEDevice.h>
#include <BLEServer.h>
#include <BLEUtils.h>
#include <BLESecurity.h>
#include <BLE2902.h>
#if defined(CONFIG_NIMBLE_ENABLED)
#include <host/ble_hs.h>
#include <host/ble_gap.h>
#include <host/ble_hs_mbuf.h>
#include <host/ble_store.h>
#include <services/gap/ble_svc_gap.h>
#endif

#define P4_BLE_API_NAME "JIANG-P4-3can"
#define P4_BLE_SVC_UUID "6E400001-B5A3-F393-E0A9-E50E24DCCA9E"
#define P4_BLE_RX_UUID "6E400002-B5A3-F393-E0A9-E50E24DCCA9E"
#define P4_BLE_TX_UUID "6E400003-B5A3-F393-E0A9-E50E24DCCA9E"

#define P4_BLE_RX_RING 4096u
#define P4_BLE_LINE_MAX 2048u

static volatile bool p4BleApiTaskCreated = false;
static volatile bool p4BleApiOwnsStack = false;
static volatile bool p4BleApiReady = false;
static volatile bool p4BleConnected = false;
static volatile uint16_t p4BleConnHandle = 0xFFFFu;
static volatile uint16_t p4BleTxMtu = 20u;
static volatile uint32_t p4BleApiRequests = 0;
static volatile uint32_t p4BleApiErrors = 0;
static volatile uint32_t p4BleLastErrMs = 0;
static volatile uint32_t p4BleLastReqMs = 0;
static volatile uint32_t p4BleLastRxMs = 0;
static volatile uint32_t p4BleConnEvents = 0;
static volatile uint32_t p4BleDiscEvents = 0;
static volatile uint32_t p4BleNotifyOk = 0;
static volatile uint32_t p4BleNotifyErr = 0;
static volatile uint32_t p4BleLastNotifyStatus = 0;
static volatile uint32_t p4BleLastNotifyCode = 0;
static volatile bool p4BleConnUpdPending = false;
static volatile uint32_t p4BleConnAtMs = 0;
static volatile int32_t p4BleConnUpdRc = -999;
// 2026-12-22：配对结果观测 / 初始化超时 / 广播看门狗（借 No-Reboot/PureEdition 的 BLE 加固写法）
static volatile bool p4BleSecPending = false;
static volatile bool p4BleSecEncrypted = false;
static volatile uint32_t p4BleSecStartMs = 0;
static volatile uint32_t p4BleSecAttempts = 0;
static volatile uint32_t p4BleSecTimeouts = 0;
static volatile int32_t p4BleSecLastRc = 0;
static volatile uint32_t p4BleInitTimeouts = 0;
static volatile bool p4BleInitOk = false;
static volatile bool p4BleAdvStarted = false;
static volatile uint32_t p4BleAdvRestarts = 0;
static volatile uint32_t p4BleAdvLastCheckMs = 0;
static char p4BleLastError[64] = "";

static BLEServer *p4BleServer = nullptr;
static BLECharacteristic *p4BleRxChar = nullptr;
static BLECharacteristic *p4BleTxChar = nullptr;

static portMUX_TYPE p4BleRxMux = portMUX_INITIALIZER_UNLOCKED;
static uint8_t p4BleRxRing[P4_BLE_RX_RING];
static volatile uint16_t p4BleRxHead = 0;
static volatile uint16_t p4BleRxTail = 0;

static bool p4BleApiStackOwned() { return p4BleApiOwnsStack; }

static void p4BleRxPush(const uint8_t *d, size_t n) {
  if (!d || n == 0) return;
  portENTER_CRITICAL(&p4BleRxMux);
  for (size_t i = 0; i < n; ++i) {
    const uint16_t next = (uint16_t)((p4BleRxHead + 1u) % P4_BLE_RX_RING);
    if (next == p4BleRxTail) break;  // ring full
    p4BleRxRing[p4BleRxHead] = d[i];
    p4BleRxHead = next;
  }
  portEXIT_CRITICAL(&p4BleRxMux);
}

static int p4BleRxPop() {
  int v = -1;
  portENTER_CRITICAL(&p4BleRxMux);
  if (p4BleRxTail != p4BleRxHead) {
    v = (int)p4BleRxRing[p4BleRxTail];
    p4BleRxTail = (uint16_t)((p4BleRxTail + 1u) % P4_BLE_RX_RING);
  }
  portEXIT_CRITICAL(&p4BleRxMux);
  return v;
}

static void p4BleSetLastError(const char *msg) {
  snprintf(p4BleLastError, sizeof(p4BleLastError), "%s", msg ? msg : "");
  p4BleLastErrMs = (uint32_t)millis();
}

class P4BleServerCallbacks : public BLEServerCallbacks {
 public:
  void onConnect(BLEServer *s) override {
    (void)s;
    p4BleConnected = true;
  }
  void onDisconnect(BLEServer *s) override {
    p4BleConnected = false;
    p4BleConnHandle = 0xFFFFu;
    p4BleConnUpdPending = false;
    p4BleSecPending = false;
    p4BleSecEncrypted = false;
    p4BleAdvStarted = false;
    if (s) {
      // 断开后重新广播，等待下一次连接
      BLEAdvertising *adv = BLEDevice::getAdvertising();
      if (adv) p4BleAdvStarted = adv->start();
    }
  }
#if defined(CONFIG_NIMBLE_ENABLED)
  void onConnect(BLEServer *s, ble_gap_conn_desc *desc) override {
    (void)s;
    p4BleConnEvents++;
    if (desc) p4BleConnHandle = desc->conn_handle;
    p4BleConnected = true;
    p4BleTxMtu = 20u;
    // 主动发起配对（Just Works + SC + 绑定）：手机连上后会弹出配对确认；
    // 记录尝试结果，由任务循环观测加密是否完成（超时重试/断开重广播）。
    p4BleSecEncrypted = desc ? desc->sec_state.encrypted : false;
    p4BleSecPending = true;
    p4BleSecStartMs = (uint32_t)millis() ? (uint32_t)millis() : 1u;
    if (desc) {
      const int rc = ble_gap_security_initiate(desc->conn_handle);
      p4BleSecLastRc = (int32_t)rc;
      p4BleSecAttempts++;
      ESP_LOGW("bleapi", "conn h=%u secInit=%d bonded=%u", (unsigned)desc->conn_handle, rc,
               (unsigned)desc->sec_state.bonded);
    }
    // 连接参数更新由 bleApi 任务在连接稳定后发起（见 p4BleTryConnUpd）
    p4BleConnUpdPending = true;
    p4BleConnAtMs = (uint32_t)millis();
  }
  void onDisconnect(BLEServer *s, ble_gap_conn_desc *desc) override {
    (void)desc;
    p4BleDiscEvents++;
    ESP_LOGW("bleapi", "disc h=%u", (unsigned)p4BleConnHandle);
    onDisconnect(s);
  }
  void onMtuChanged(BLEServer *s, ble_gap_conn_desc *desc, uint16_t mtu) override {
    (void)s;
    (void)desc;
    if (mtu > 3u) p4BleTxMtu = (uint16_t)(mtu - 3u > 240u ? 240u : mtu - 3u);
  }
#endif
};

class P4BleRxCallbacks : public BLECharacteristicCallbacks {
 public:
  void onWrite(BLECharacteristic *c) override {
    if (!c) return;
    const String v = c->getValue();
    if (v.length() == 0) return;
    p4BleLastRxMs = (uint32_t)millis();
    ESP_LOGW("bleapi", "rx len=%u", (unsigned)v.length());
    p4BleRxPush((const uint8_t *)v.c_str(), v.length());
  }
};

class P4BleTxCallbacks : public BLECharacteristicCallbacks {
 public:
  void onStatus(BLECharacteristic *c, Status s, uint32_t code) override {
    (void)c;
    if (s == Status::SUCCESS_NOTIFY) {
      p4BleNotifyOk++;
    } else {
      p4BleNotifyErr++;
      p4BleLastNotifyStatus = (uint32_t)s;
      p4BleLastNotifyCode = code;
      ESP_LOGW("bleapi", "tx status=%d code=%u", (int)s, (unsigned)code);
    }
  }
};

// ── 极简 JSON 读取（只覆盖本协议需要的字段）───────────────────────────
static int p4BleJsonValueStart(const String &s, const char *key) {
  const String pat = String("\"") + key + String("\"");
  const int i = s.indexOf(pat);
  if (i < 0) return -1;
  int p = i + (int)pat.length();
  const int n = (int)s.length();
  while (p < n && (s[p] == ' ' || s[p] == '\t' || s[p] == '\r' || s[p] == '\n')) ++p;
  if (p >= n || s[p] != ':') return -1;
  ++p;
  while (p < n && (s[p] == ' ' || s[p] == '\t' || s[p] == '\r' || s[p] == '\n')) ++p;
  return p < n ? p : -1;
}

static bool p4BleJsonGetString(const String &s, const char *key, String &out) {
  const int p = p4BleJsonValueStart(s, key);
  if (p < 0 || s[p] != '"') return false;
  String r;
  int i = p + 1;
  const int n = (int)s.length();
  while (i < n) {
    const char c = s[i++];
    if (c == '"') {
      out = r;
      return true;
    }
    if (c == '\\' && i < n) {
      const char e = s[i++];
      if (e == 'n') r += '\n';
      else if (e == 'r') r += '\r';
      else if (e == 't') r += '\t';
      else if (e == 'u' && i + 3 < n) {
        i += 4;
        r += '?';
      } else {
        r += e;
      }
    } else {
      r += c;
    }
  }
  return false;
}

static bool p4BleJsonGetRawId(const String &s, String &out) {
  const int p = p4BleJsonValueStart(s, "id");
  if (p < 0) return false;
  const int n = (int)s.length();
  if (s[p] == '"') {
    const int e = s.indexOf('"', p + 1);
    if (e < 0) return false;
    out = s.substring(p, e + 1);
    return true;
  }
  int i = p;
  while (i < n && s[i] != ',' && s[i] != '}' && s[i] != ' ' && s[i] != '\t' && s[i] != '\r' &&
         s[i] != '\n') {
    ++i;
  }
  if (i == p) return false;
  out = s.substring(p, i);
  return true;
}

static String p4BleJsonEscape(const String &in) {
  String out;
  out.reserve(in.length() + 16u);
  for (size_t i = 0; i < in.length(); ++i) {
    const char c = in[i];
    switch (c) {
      case '"': out += "\\\""; break;
      case '\\': out += "\\\\"; break;
      case '\n': out += "\\n"; break;
      case '\r': out += "\\r"; break;
      case '\t': out += "\\t"; break;
      default:
        if ((uint8_t)c < 0x20u) out += '?';
        else out += c;
        break;
    }
  }
  return out;
}

#if defined(CONFIG_NIMBLE_ENABLED)
// 发送单片通知并检查 NimBLE 返回码：ENOMEM/EBUSY/EAGAIN 时退避重试，避免把 mbuf 打满后整条链路哑掉。
static bool p4BleRawNotifyChunk(const uint8_t *data, size_t len) {
  if (!p4BleTxChar || p4BleConnHandle == 0xFFFFu) return false;
  const uint16_t handle = p4BleTxChar->getHandle();
  for (int attempt = 0; attempt < 80; ++attempt) {
    if (!p4BleConnected) return false;
    os_mbuf *om = ble_hs_mbuf_from_flat(data, (uint16_t)len);
    if (!om) {
      p4BleNotifyErr++;
      p4BleLastNotifyStatus = 4u;  // ERROR_GATT
      p4BleLastNotifyCode = (uint32_t)BLE_HS_ENOMEM;
      vTaskDelay(pdMS_TO_TICKS(12));
      continue;
    }
    const int rc = ble_gatts_notify_custom(p4BleConnHandle, handle, om);
    if (rc == 0) {
      p4BleNotifyOk++;
      return true;
    }
    p4BleNotifyErr++;
    p4BleLastNotifyStatus = 4u;  // ERROR_GATT
    p4BleLastNotifyCode = (uint32_t)rc;
    if (rc == BLE_HS_ENOMEM || rc == BLE_HS_EBUSY || rc == BLE_HS_EAGAIN) {
      vTaskDelay(pdMS_TO_TICKS(12));
      continue;
    }
    ESP_LOGW("bleapi", "notify rc=%d len=%u", rc, (unsigned)len);
    return false;
  }
  ESP_LOGW("bleapi", "notify retry exhausted len=%u", (unsigned)len);
  return false;
}
#endif

static void p4BleNotifyLine(const String &line) {
  if (!p4BleTxChar || !p4BleConnected) return;
  const String out = line + String("\n");
  size_t chunk = (size_t)p4BleTxMtu;
  if (chunk < 20u) chunk = 20u;
  if (chunk > 240u) chunk = 240u;
#if defined(CONFIG_NIMBLE_ENABLED)
  if (p4BleConnHandle == 0xFFFFu) return;
  const size_t total = out.length();
  for (size_t off = 0; off < total; off += chunk) {
    const size_t n = (total - off < chunk) ? (total - off) : chunk;
    if (!p4BleRawNotifyChunk((const uint8_t *)out.c_str() + off, n)) break;
    // 分片之间按 MTU 自适应节流（ENOMEM 重试已自带退避，这里只做轻量让出）
    const uint32_t pauseMs = (chunk <= 23u) ? 8u : (chunk <= 60u ? 10u : 4u);
    vTaskDelay(pdMS_TO_TICKS(pauseMs));
  }
#else
  for (size_t off = 0; off < out.length(); off += chunk) {
    const String part = out.substring(off, off + chunk);
    p4BleTxChar->setValue((const uint8_t *)part.c_str(), part.length());
    p4BleTxChar->notify();
    vTaskDelay(pdMS_TO_TICKS(6));
  }
#endif
}

static void p4BleApiProcessLine(String line) {
  line.trim();
  if (line.length() == 0) return;
  p4BleLastReqMs = (uint32_t)millis();
  p4BleApiRequests++;

  String idRaw = "null";
  String method = "GET";
  String path = String();
  String body = String();

  // 极简写法：GET /api/xxx  或  POST /api/xxx
  if (line.startsWith("GET ") || line.startsWith("POST ") || line.startsWith("PUT ") ||
      line.startsWith("DELETE ") || line.startsWith("PATCH ")) {
    const int sp = line.indexOf(' ');
    method = line.substring(0, sp);
    path = line.substring(sp + 1);
    path.trim();
  } else {
    if (!p4BleJsonGetString(line, "path", path) || path.length() == 0u) {
      p4BleApiErrors++;
      p4BleSetLastError("missing path");
      p4BleNotifyLine("{\"id\":null,\"ok\":false,\"status\":400,\"error\":\"missing path\"}");
      return;
    }
    p4BleJsonGetString(line, "method", method);
    p4BleJsonGetString(line, "body", body);
    (void)p4BleJsonGetRawId(line, idRaw);
  }

  if (!path.startsWith("/api/")) {
    p4BleApiErrors++;
    p4BleSetLastError("path must start with /api/");
    p4BleNotifyLine(String("{\"id\":") + idRaw +
                    ",\"ok\":false,\"status\":403,\"error\":\"only /api/ paths allowed\"}");
    return;
  }

  const uint32_t tTake0 = (uint32_t)millis();
  const bool locked = p4ApiExecMutex &&
                      xSemaphoreTake(p4ApiExecMutex, pdMS_TO_TICKS(8000)) == pdTRUE;
  if (!locked) {
    p4BleApiErrors++;
    p4BleSetLastError("api busy");
    ESP_LOGW("bleapi", "busy wait=%ums", (unsigned)((uint32_t)millis() - tTake0));
    p4BleNotifyLine(String("{\"id\":") + idRaw +
                    ",\"ok\":false,\"status\":503,\"error\":\"api busy\"}");
    return;
  }
  P4BleHttpResult r;
  const uint32_t tInv0 = (uint32_t)millis();
  const bool found = server.invokeBleApi(method, path, body, r);
  const uint32_t invMs = (uint32_t)millis() - tInv0;
  xSemaphoreGive(p4ApiExecMutex);
  ESP_LOGW("bleapi", "req %s %s found=%d status=%d bodyLen=%u take=%ums inv=%ums",
           method.c_str(), path.c_str(), found ? 1 : 0, r.status, (unsigned)r.body.length(),
           (unsigned)(tInv0 - tTake0), (unsigned)invMs);

  if (!found) {
    p4BleApiErrors++;
    p4BleSetLastError("route not found");
    p4BleNotifyLine(String("{\"id\":") + idRaw +
                    ",\"ok\":false,\"status\":404,\"error\":\"not-found\"}");
    return;
  }
  const bool isJson = r.body.length() > 0u && (r.body[0] == '{' || r.body[0] == '[');
  String resp;
  resp.reserve(r.body.length() + 96u);
  resp = String("{\"id\":") + idRaw;
  resp += ",\"ok\":";
  resp += (r.status >= 200 && r.status < 300) ? "true" : "false";
  resp += ",\"status\":";
  resp += String((unsigned)r.status);
  resp += ",\"body\":";
  if (isJson) resp += r.body;
  else resp += String("\"") + p4BleJsonEscape(r.body) + "\"";
  resp += "}";
  p4BleNotifyLine(resp);
}

#if defined(CONFIG_NIMBLE_ENABLED)
// 连接稳定后由 bleApi 任务请求更快的连接参数（15~30ms 间隔、0 延迟、4s 超时）。
// 默认慢速参数 + 20 字节分片下单次通知吞吐过低，大响应（如 /api/system/stats 6KB+）会被拖到超时。
// 说明：NimBLE 不允许外设角色主动发起 ATT MTU 交换（返回 BLE_HS_EALREADY），
// MTU 由中心端（手机 App / 系统）连接后协商，协商结果经 onMtuChanged 更新分片大小（上限 240）。
static void p4BleTryConnUpd() {
  if (!p4BleConnected || p4BleConnHandle == 0xFFFFu) return;
  if (!p4BleConnUpdPending) return;
  if ((uint32_t)(millis() - p4BleConnAtMs) < 600u) return;
  p4BleConnUpdPending = false;
  struct ble_gap_upd_params up;
  memset(&up, 0, sizeof(up));
  up.itvl_min = 12;                 // 15ms
  up.itvl_max = 24;                 // 30ms
  up.latency = 0;
  up.supervision_timeout = 400;     // 4s
  up.min_ce_len = 0;
  up.max_ce_len = 0;
  const int rc = ble_gap_update_params(p4BleConnHandle, &up);
  p4BleConnUpdRc = (int32_t)rc;
  ESP_LOGW("bleapi", "conn upd rc=%d", rc);
}
#endif

// 配对观测 + 广播看门狗（每 ~100ms 由 BLE 任务调用一次）
static void p4BleMaintenanceTick() {
#if defined(CONFIG_NIMBLE_ENABLED)
  const uint32_t now = (uint32_t)millis();
  // 1) 加密/配对结果观测：看 conn_desc.sec_state.encrypted；10s 未加密重试一次，再失败断开重广播
  if (p4BleConnected && p4BleConnHandle != 0xFFFFu) {
    ble_gap_conn_desc desc = {};
    if (ble_gap_conn_find(p4BleConnHandle, &desc) == 0) {
      const bool enc = desc.sec_state.encrypted != 0;
      if (enc != p4BleSecEncrypted) p4BleSecEncrypted = enc;
      if (enc) p4BleSecPending = false;
    }
    if (p4BleSecPending && (uint32_t)(now - p4BleSecStartMs) >= 10000u) {
      if (p4BleSecAttempts < 2u) {
        const int rc = ble_gap_security_initiate(p4BleConnHandle);
        p4BleSecLastRc = (int32_t)rc;
        p4BleSecAttempts++;
        p4BleSecStartMs = now ? now : 1u;
      } else {
        p4BleSecPending = false;
        p4BleSecTimeouts++;
        p4BleSetLastError("pairing-timeout");
        (void)ble_gap_terminate(p4BleConnHandle, 0x13);  // 远端用户终止，触发断开重广播
      }
    }
  }
#endif
  // 2) 广播看门狗：未连接且广播意外停止时每 5s 重开（BLE 自愈）
  if (p4BleApiReady && !p4BleConnected && (uint32_t)(now - p4BleAdvLastCheckMs) >= 5000u) {
    p4BleAdvLastCheckMs = now ? now : 1u;
    BLEAdvertising *adv = BLEDevice::getAdvertising();
    if (adv && !adv->isAdvertising()) {
      adv->setName(P4_BLE_API_NAME);
      adv->addServiceUUID(P4_BLE_SVC_UUID);
      adv->setScanResponse(true);
      p4BleAdvStarted = adv->start();
      p4BleAdvRestarts++;
      ESP_LOGW("bleapi", "adv watchdog restart ok=%d", p4BleAdvStarted ? 1 : 0);
    }
  }
}

struct P4BleInitCtx {
  volatile bool done;
  volatile bool ok;
};
static P4BleInitCtx p4BleInitCtx = {false, false};
static volatile bool p4BleInitHelperAlive = false;

// BLEDevice::init() 等 NimBLE 同步无超时（C5 从机不响应 HCI 会永久阻塞）：放到独立任务限时等待。
static void p4BleInitHelperTask(void *arg) {
  (void)arg;
  p4BleInitCtx.ok = BLEDevice::init(P4_BLE_API_NAME);
  p4BleInitCtx.done = true;
  p4BleInitHelperAlive = false;
  vTaskDelete(nullptr);
}

static bool p4BleInitStackBounded() {
  if (p4BleInitHelperAlive) return false;
  p4BleInitCtx.done = false;
  p4BleInitCtx.ok = false;
  p4BleInitHelperAlive = true;
  if (xTaskCreatePinnedToCore(p4BleInitHelperTask, "bleInit", 4096, nullptr, 1, nullptr, 0) != pdPASS) {
    p4BleInitHelperAlive = false;
    return false;
  }
  const uint32_t started = (uint32_t)millis();
  while (!p4BleInitCtx.done) {
    if ((uint32_t)((uint32_t)millis() - started) > 20000u) {
      p4BleInitTimeouts++;
      p4BleSetLastError("ble-init-timeout");
      return false;
    }
    vTaskDelay(pdMS_TO_TICKS(50));
  }
  return p4BleInitCtx.ok;
}

static void p4BleApiTask(void *arg) {
  (void)arg;
  // 2026-12-27：不再死等「热点成功」。Hosted 链路就绪（wifiStarted）即可起 BLE；
  // 热点起不来时 BLE 是唯一控制通道，最多等 15 秒作为兜底窗口，超时也尝试一次初始化。
  {
    const uint32_t bleGateStart = (uint32_t)millis();
    while (!p4NetworkAllowsBle() &&
           (uint32_t)((uint32_t)millis() - bleGateStart) < 15000u) {
      vTaskDelay(pdMS_TO_TICKS(300));
    }
  }

  for (;;) {
    if (!p4BleApiOwnsStack) p4BleApiOwnsStack = true;
    if (!p4BleInitHelperAlive && p4BleInitStackBounded()) {
      p4BleInitOk = true;
      Serial.println("[BLE API] stack ready");
      break;
    }
    if (!p4BleInitHelperAlive) p4BleSetLastError("bledevice-init-failed");
    Serial.println("[BLE API] BLEDevice::init not ready; retry");
    vTaskDelay(pdMS_TO_TICKS(3000));
  }

#if defined(CONFIG_NIMBLE_ENABLED)
  // 即使 S3XY 先初始化过 BLEDevice，也把广播名改回本设备的默认名
  ble_svc_gap_device_name_set(P4_BLE_API_NAME);
#endif

  BLEDevice::setMTU(256);

  // 配对/绑定：Just Works + LE Secure Connections + bonding（NimBLE 存到 NVS）
  BLESecurity::setCapability(ESP_IO_CAP_NONE);
  BLESecurity::setAuthenticationMode(false, false, false);  // 直接设置 ble_hs_cfg 下面
  BLESecurity::setForceAuthentication(false);
  BLESecurity::setInitEncryptionKey(ESP_BLE_ENC_KEY_MASK | ESP_BLE_ID_KEY_MASK);
  BLESecurity::setRespEncryptionKey(ESP_BLE_ENC_KEY_MASK | ESP_BLE_ID_KEY_MASK);
#if defined(CONFIG_NIMBLE_ENABLED)
  ble_hs_cfg.sm_bonding = 1;
  ble_hs_cfg.sm_mitm = 0;
  ble_hs_cfg.sm_sc = 1;
  ble_hs_cfg.sm_io_cap = BLE_HS_IO_NO_INPUT_OUTPUT;
  ble_hs_cfg.sm_our_key_dist = BLE_SM_PAIR_KEY_DIST_ENC | BLE_SM_PAIR_KEY_DIST_ID;
  ble_hs_cfg.sm_their_key_dist = BLE_SM_PAIR_KEY_DIST_ENC | BLE_SM_PAIR_KEY_DIST_ID;
#endif

  p4BleServer = BLEDevice::createServer();
  if (!p4BleServer) {
    p4BleSetLastError("ble-server-create-failed");
    Serial.println("[BLE API] createServer failed");
    vTaskDelete(nullptr);
    return;
  }
  p4BleServer->setCallbacks(new P4BleServerCallbacks());

  BLEService *svc = p4BleServer->createService(P4_BLE_SVC_UUID);
  if (!svc) {
    p4BleSetLastError("ble-service-create-failed");
    vTaskDelete(nullptr);
    return;
  }
  p4BleRxChar = svc->createCharacteristic(
      P4_BLE_RX_UUID,
      BLECharacteristic::PROPERTY_WRITE | BLECharacteristic::PROPERTY_WRITE_NR |
          BLECharacteristic::PROPERTY_WRITE_ENC);
  if (p4BleRxChar) p4BleRxChar->setCallbacks(new P4BleRxCallbacks());
  p4BleTxChar = svc->createCharacteristic(P4_BLE_TX_UUID, BLECharacteristic::PROPERTY_NOTIFY);
  if (p4BleTxChar) p4BleTxChar->setCallbacks(new P4BleTxCallbacks());
  svc->start();

  BLEAdvertising *adv = BLEDevice::getAdvertising();
  if (adv) {
    adv->setName(P4_BLE_API_NAME);
    adv->addServiceUUID(P4_BLE_SVC_UUID);
    adv->setScanResponse(true);
    p4BleAdvStarted = adv->start();
  }
  p4BleApiReady = true;
  p4BleAdvLastCheckMs = (uint32_t)millis();
  Serial.println("[BLE API] advertising " P4_BLE_API_NAME);

  String line;
  line.reserve(256);
  uint32_t lastByteMs = 0;
  uint32_t lastMaintMs = 0;
  for (;;) {
#if defined(CONFIG_NIMBLE_ENABLED)
    p4BleTryConnUpd();
#endif
    if ((uint32_t)((uint32_t)millis() - lastMaintMs) >= 100u) {
      lastMaintMs = (uint32_t)millis();
      p4BleMaintenanceTick();
    }
    const int c = p4BleRxPop();
    if (c < 0) {
      if (line.length() > 0u && (uint32_t)(millis() - lastByteMs) > 1500u) line = "";
      vTaskDelay(pdMS_TO_TICKS(8));
      continue;
    }
    const char ch = (char)c;
    if (ch == '\r') continue;
    if (ch == '\n') {
      if (line.length() > 0u) p4BleApiProcessLine(line);
      line = "";
      continue;
    }
    if (line.length() < P4_BLE_LINE_MAX) {
      line += ch;
      lastByteMs = (uint32_t)millis();
    } else {
      line = "";
      p4BleSetLastError("request too long");
    }
  }
}

static void p4BleApiEnsureStarted() {
  if (!p4BoardIsWifi()) return;
  if (p4BleApiTaskCreated) return;
  p4BleApiTaskCreated = true;
  BaseType_t ok = xTaskCreatePinnedToCore(p4BleApiTask, "bleApi", 12288, nullptr, 1, nullptr, 0);
  if (ok != pdPASS) {
    p4BleApiTaskCreated = false;
    p4BleSetLastError("ble-task-create-failed");
    Serial.println("[BLE API] task create failed");
  }
}

static String p4BleApiStatusJson() {
  String s;
  s.reserve(384);
  JsonWriterArduino jw(s);
  jw.boolean("ok", true);
  jw.boolean("supported", p4BoardIsWifi());
  jw.string("name", P4_BLE_API_NAME);
  jw.boolean("taskCreated", p4BleApiTaskCreated);
  jw.boolean("stackOwned", p4BleApiOwnsStack);
  jw.boolean("ready", p4BleApiReady);
  jw.boolean("connected", p4BleConnected);
  jw.u32("connHandle", p4BleConnHandle);
  jw.u32("mtu", p4BleTxMtu);
  jw.u32("requests", p4BleApiRequests);
  jw.u32("errors", p4BleApiErrors);
  jw.u32("connEvents", p4BleConnEvents);
  jw.u32("discEvents", p4BleDiscEvents);
  jw.u32("notifyOk", p4BleNotifyOk);
  jw.u32("notifyErr", p4BleNotifyErr);
  jw.u32("lastNotifyStatus", p4BleLastNotifyStatus);
  jw.u32("lastNotifyCode", p4BleLastNotifyCode);
  jw.i32("connUpdRc", p4BleConnUpdRc);
  jw.boolean("stackInitOk", p4BleInitOk);
  jw.u32("initTimeouts", p4BleInitTimeouts);
  jw.boolean("advStarted", p4BleAdvStarted);
  jw.u32("advRestarts", p4BleAdvRestarts);
  jw.boolean("secEncrypted", p4BleSecEncrypted);
  jw.boolean("secPending", p4BleSecPending);
  jw.u32("secAttempts", p4BleSecAttempts);
  jw.u32("secTimeouts", p4BleSecTimeouts);
  jw.i32("secLastRc", p4BleSecLastRc);
  jw.u32("lastReqAgeMs", p4BleLastReqMs ? (uint32_t)(millis() - p4BleLastReqMs) : 0u);
  jw.u32("lastRxAgeMs", p4BleLastRxMs ? (uint32_t)(millis() - p4BleLastRxMs) : 0u);
  jw.string("lastError", p4BleLastError);
  jw.string("serviceUuid", P4_BLE_SVC_UUID);
  jw.string("rxUuid", P4_BLE_RX_UUID);
  jw.string("txUuid", P4_BLE_TX_UUID);
  jw.boolean("encryptedWrite", true);
  jw.string("pairing", "JustWorks+SC+bonding");
  jw.finish();
  return s;
}

// 清空本机保存的 BLE 绑定信息（NimBLE NVS store）；返回 true 表示成功。
static bool p4BleApiForgetBonds() {
#if defined(CONFIG_NIMBLE_ENABLED)
  if (!p4BleApiOwnsStack) return false;
  return ble_store_clear() == 0;
#else
  return false;
#endif
}
