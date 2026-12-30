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
//   只允许 /api/ 开头的路径，复用设备全部 HTTP API（由 BleWebServer capture 调度）。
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

// 重启类 /api handler 在 BLE capture 下会把重启延后到响应 Notify 之后再执行（见 t2BleApiProcessLine）。
static void restartT2CanSafely();

#define T2_BLE_API_NAME "JIANG-2CAN"
#define T2_BLE_SVC_UUID "6E400001-B5A3-F393-E0A9-E50E24DCCA9E"
#define T2_BLE_RX_UUID "6E400002-B5A3-F393-E0A9-E50E24DCCA9E"
#define T2_BLE_TX_UUID "6E400003-B5A3-F393-E0A9-E50E24DCCA9E"

#define T2_BLE_RX_RING 4096u
#define T2_BLE_LINE_MAX 2048u

static volatile bool t2BleApiTaskCreated = false;
static volatile bool t2BleApiOwnsStack = false;
static volatile bool t2BleApiReady = false;
static volatile bool t2BleConnected = false;
static volatile uint16_t t2BleConnHandle = 0xFFFFu;
static volatile uint16_t t2BleTxMtu = 20u;
static volatile uint32_t t2BleApiRequests = 0;
static volatile uint32_t t2BleApiErrors = 0;
static volatile uint32_t t2BleLastErrMs = 0;
static volatile uint32_t t2BleLastReqMs = 0;
static volatile uint32_t t2BleLastRxMs = 0;
static volatile uint32_t t2BleConnEvents = 0;
static volatile uint32_t t2BleDiscEvents = 0;
static volatile uint32_t t2BleNotifyOk = 0;
static volatile uint32_t t2BleNotifyErr = 0;
static volatile uint32_t t2BleLastNotifyStatus = 0;
static volatile uint32_t t2BleLastNotifyCode = 0;
static volatile bool t2BleConnUpdPending = false;
static volatile uint32_t t2BleConnAtMs = 0;
static volatile int32_t t2BleConnUpdRc = -999;
// 2026-12-22：配对结果观测 / 初始化超时 / 广播看门狗（借 No-Reboot/PureEdition 的 BLE 加固写法）
static volatile bool t2BleSecPending = false;
static volatile bool t2BleSecEncrypted = false;
static volatile uint32_t t2BleSecStartMs = 0;
static volatile uint32_t t2BleSecAttempts = 0;
static volatile uint32_t t2BleSecTimeouts = 0;
static volatile int32_t t2BleSecLastRc = 0;
static volatile uint32_t t2BleInitTimeouts = 0;
static volatile bool t2BleInitOk = false;
static volatile bool t2BleAdvStarted = false;
static volatile uint32_t t2BleAdvRestarts = 0;
static volatile uint32_t t2BleAdvLastCheckMs = 0;
static char t2BleLastError[64] = "";

static BLEServer *t2BleServer = nullptr;
static BLECharacteristic *t2BleRxChar = nullptr;
static BLECharacteristic *t2BleTxChar = nullptr;

static portMUX_TYPE t2BleRxMux = portMUX_INITIALIZER_UNLOCKED;
static uint8_t t2BleRxRing[T2_BLE_RX_RING];
static volatile uint16_t t2BleRxHead = 0;
static volatile uint16_t t2BleRxTail = 0;

static bool t2BleApiStackOwned() { return t2BleApiOwnsStack; }

static void t2BleRxPush(const uint8_t *d, size_t n) {
  if (!d || n == 0) return;
  portENTER_CRITICAL(&t2BleRxMux);
  for (size_t i = 0; i < n; ++i) {
    const uint16_t next = (uint16_t)((t2BleRxHead + 1u) % T2_BLE_RX_RING);
    if (next == t2BleRxTail) break;  // ring full
    t2BleRxRing[t2BleRxHead] = d[i];
    t2BleRxHead = next;
  }
  portEXIT_CRITICAL(&t2BleRxMux);
}

static int t2BleRxPop() {
  int v = -1;
  portENTER_CRITICAL(&t2BleRxMux);
  if (t2BleRxTail != t2BleRxHead) {
    v = (int)t2BleRxRing[t2BleRxTail];
    t2BleRxTail = (uint16_t)((t2BleRxTail + 1u) % T2_BLE_RX_RING);
  }
  portEXIT_CRITICAL(&t2BleRxMux);
  return v;
}

static void t2BleSetLastError(const char *msg) {
  snprintf(t2BleLastError, sizeof(t2BleLastError), "%s", msg ? msg : "");
  t2BleLastErrMs = (uint32_t)millis();
}

class T2BleServerCallbacks : public BLEServerCallbacks {
 public:
  void onConnect(BLEServer *s) override {
    (void)s;
    t2BleConnected = true;
  }
  void onDisconnect(BLEServer *s) override {
    t2BleConnected = false;
    t2BleConnHandle = 0xFFFFu;
    t2BleConnUpdPending = false;
    t2BleSecPending = false;
    t2BleSecEncrypted = false;
    t2BleAdvStarted = false;
    if (s) {
      // 断开后重新广播，等待下一次连接
      BLEAdvertising *adv = BLEDevice::getAdvertising();
      if (adv) t2BleAdvStarted = adv->start();
    }
  }
#if defined(CONFIG_NIMBLE_ENABLED)
  void onConnect(BLEServer *s, ble_gap_conn_desc *desc) override {
    (void)s;
    t2BleConnEvents++;
    if (desc) t2BleConnHandle = desc->conn_handle;
    t2BleConnected = true;
    t2BleTxMtu = 20u;
    // 主动发起配对（Just Works + SC + 绑定）：手机连上后会弹出配对确认；
    // 记录尝试结果，由任务循环观测加密是否完成（超时重试/断开重广播）。
    t2BleSecEncrypted = desc ? desc->sec_state.encrypted : false;
    t2BleSecPending = true;
    t2BleSecStartMs = (uint32_t)millis() ? (uint32_t)millis() : 1u;
    if (desc) {
      const int rc = ble_gap_security_initiate(desc->conn_handle);
      t2BleSecLastRc = (int32_t)rc;
      t2BleSecAttempts++;
      ESP_LOGW("bleapi", "conn h=%u secInit=%d bonded=%u", (unsigned)desc->conn_handle, rc,
               (unsigned)desc->sec_state.bonded);
    }
    // 连接参数更新由 bleApi 任务在连接稳定后发起（见 t2BleTryConnUpd）
    t2BleConnUpdPending = true;
    t2BleConnAtMs = (uint32_t)millis();
  }
  void onDisconnect(BLEServer *s, ble_gap_conn_desc *desc) override {
    (void)desc;
    t2BleDiscEvents++;
    ESP_LOGW("bleapi", "disc h=%u", (unsigned)t2BleConnHandle);
    onDisconnect(s);
  }
  void onMtuChanged(BLEServer *s, ble_gap_conn_desc *desc, uint16_t mtu) override {
    (void)s;
    (void)desc;
    if (mtu > 3u) t2BleTxMtu = (uint16_t)(mtu - 3u > 240u ? 240u : mtu - 3u);
  }
#endif
};

class T2BleRxCallbacks : public BLECharacteristicCallbacks {
 public:
  void onWrite(BLECharacteristic *c) override {
    if (!c) return;
    const String v = c->getValue();
    if (v.length() == 0) return;
    t2BleLastRxMs = (uint32_t)millis();
    ESP_LOGW("bleapi", "rx len=%u", (unsigned)v.length());
    t2BleRxPush((const uint8_t *)v.c_str(), v.length());
  }
};

class T2BleTxCallbacks : public BLECharacteristicCallbacks {
 public:
  void onStatus(BLECharacteristic *c, Status s, uint32_t code) override {
    (void)c;
    if (s == Status::SUCCESS_NOTIFY) {
      t2BleNotifyOk++;
    } else {
      t2BleNotifyErr++;
      t2BleLastNotifyStatus = (uint32_t)s;
      t2BleLastNotifyCode = code;
      ESP_LOGW("bleapi", "tx status=%d code=%u", (int)s, (unsigned)code);
    }
  }
};

// ── 极简 JSON 读取（只覆盖本协议需要的字段）───────────────────────────
static int t2BleJsonValueStart(const String &s, const char *key) {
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

static bool t2BleJsonGetString(const String &s, const char *key, String &out) {
  const int p = t2BleJsonValueStart(s, key);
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

static bool t2BleJsonGetRawId(const String &s, String &out) {
  const int p = t2BleJsonValueStart(s, "id");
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

static String t2BleJsonEscape(const String &in) {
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
static bool t2BleRawNotifyChunk(const uint8_t *data, size_t len) {
  if (!t2BleTxChar || t2BleConnHandle == 0xFFFFu) return false;
  const uint16_t handle = t2BleTxChar->getHandle();
  for (int attempt = 0; attempt < 80; ++attempt) {
    if (!t2BleConnected) return false;
    os_mbuf *om = ble_hs_mbuf_from_flat(data, (uint16_t)len);
    if (!om) {
      t2BleNotifyErr++;
      t2BleLastNotifyStatus = 4u;  // ERROR_GATT
      t2BleLastNotifyCode = (uint32_t)BLE_HS_ENOMEM;
      vTaskDelay(pdMS_TO_TICKS(12));
      continue;
    }
    const int rc = ble_gatts_notify_custom(t2BleConnHandle, handle, om);
    if (rc == 0) {
      t2BleNotifyOk++;
      return true;
    }
    t2BleNotifyErr++;
    t2BleLastNotifyStatus = 4u;  // ERROR_GATT
    t2BleLastNotifyCode = (uint32_t)rc;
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

static void t2BleNotifyLine(const String &line) {
  if (!t2BleTxChar || !t2BleConnected) return;
  const String out = line + String("\n");
  size_t chunk = (size_t)t2BleTxMtu;
  if (chunk < 20u) chunk = 20u;
  if (chunk > 240u) chunk = 240u;
#if defined(CONFIG_NIMBLE_ENABLED)
  if (t2BleConnHandle == 0xFFFFu) return;
  const size_t total = out.length();
  for (size_t off = 0; off < total; off += chunk) {
    const size_t n = (total - off < chunk) ? (total - off) : chunk;
    if (!t2BleRawNotifyChunk((const uint8_t *)out.c_str() + off, n)) break;
    // 分片之间按 MTU 自适应节流（ENOMEM 重试已自带退避，这里只做轻量让出）
    const uint32_t pauseMs = (chunk <= 23u) ? 8u : (chunk <= 60u ? 10u : 4u);
    vTaskDelay(pdMS_TO_TICKS(pauseMs));
  }
#else
  for (size_t off = 0; off < out.length(); off += chunk) {
    const String part = out.substring(off, off + chunk);
    t2BleTxChar->setValue((const uint8_t *)part.c_str(), part.length());
    t2BleTxChar->notify();
    vTaskDelay(pdMS_TO_TICKS(6));
  }
#endif
}

static void t2BleApiProcessLine(String line) {
  line.trim();
  if (line.length() == 0) return;
  t2BleLastReqMs = (uint32_t)millis();
  t2BleApiRequests++;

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
    if (!t2BleJsonGetString(line, "path", path) || path.length() == 0u) {
      t2BleApiErrors++;
      t2BleSetLastError("missing path");
      t2BleNotifyLine("{\"id\":null,\"ok\":false,\"status\":400,\"error\":\"missing path\"}");
      return;
    }
    t2BleJsonGetString(line, "method", method);
    t2BleJsonGetString(line, "body", body);
    (void)t2BleJsonGetRawId(line, idRaw);
  }

  if (!path.startsWith("/api/")) {
    t2BleApiErrors++;
    t2BleSetLastError("path must start with /api/");
    t2BleNotifyLine(String("{\"id\":") + idRaw +
                    ",\"ok\":false,\"status\":403,\"error\":\"only /api/ paths allowed\"}");
    return;
  }

  const uint32_t tTake0 = (uint32_t)millis();
  const bool locked = bleApiExecMutex &&
                      xSemaphoreTake(bleApiExecMutex, pdMS_TO_TICKS(8000)) == pdTRUE;
  if (!locked) {
    t2BleApiErrors++;
    t2BleSetLastError("api busy");
    ESP_LOGW("bleapi", "busy wait=%ums", (unsigned)((uint32_t)millis() - tTake0));
    t2BleNotifyLine(String("{\"id\":") + idRaw +
                    ",\"ok\":false,\"status\":503,\"error\":\"api busy\"}");
    return;
  }
  BleHttpResult r;
  const uint32_t tInv0 = (uint32_t)millis();
  const bool found = server.invokeBleApi(method, path, body, r);
  const uint32_t invMs = (uint32_t)millis() - tInv0;
  xSemaphoreGive(bleApiExecMutex);
  ESP_LOGW("bleapi", "req %s %s found=%d status=%d bodyLen=%u take=%ums inv=%ums",
           method.c_str(), path.c_str(), found ? 1 : 0, r.status, (unsigned)r.body.length(),
           (unsigned)(tInv0 - tTake0), (unsigned)invMs);

  if (!found) {
    t2BleApiErrors++;
    t2BleSetLastError("route not found");
    t2BleNotifyLine(String("{\"id\":") + idRaw +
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
  else resp += String("\"") + t2BleJsonEscape(r.body) + "\"";
  resp += "}";
  t2BleNotifyLine(resp);

  // 车型保存/恢复出厂/重启等 handler 在 capture 模式下只登记 deferredReboot，
  // 这里等响应完整发出去后再重启（否则 App 永远收不到 {"ok":true,"rebooting":true}）。
  if (server.takeDeferredReboot()) {
    ESP_LOGW("bleapi", "deferred reboot after response");
    vTaskDelay(pdMS_TO_TICKS(350));
    restartT2CanSafely();
  }
}

#if defined(CONFIG_NIMBLE_ENABLED)
// 连接稳定后由 bleApi 任务请求更快的连接参数（15~30ms 间隔、0 延迟、4s 超时）。
// 默认慢速参数 + 20 字节分片下单次通知吞吐过低，大响应（如 /api/system/stats 6KB+）会被拖到超时。
// 说明：NimBLE 不允许外设角色主动发起 ATT MTU 交换（返回 BLE_HS_EALREADY），
// MTU 由中心端（手机 App / 系统）连接后协商，协商结果经 onMtuChanged 更新分片大小（上限 240）。
static void t2BleTryConnUpd() {
  if (!t2BleConnected || t2BleConnHandle == 0xFFFFu) return;
  if (!t2BleConnUpdPending) return;
  if ((uint32_t)(millis() - t2BleConnAtMs) < 600u) return;
  t2BleConnUpdPending = false;
  struct ble_gap_upd_params up;
  memset(&up, 0, sizeof(up));
  up.itvl_min = 12;                 // 15ms
  up.itvl_max = 24;                 // 30ms
  up.latency = 0;
  up.supervision_timeout = 400;     // 4s
  up.min_ce_len = 0;
  up.max_ce_len = 0;
  const int rc = ble_gap_update_params(t2BleConnHandle, &up);
  t2BleConnUpdRc = (int32_t)rc;
  ESP_LOGW("bleapi", "conn upd rc=%d", rc);
}
#endif

// 配对观测 + 广播看门狗（每 ~100ms 由 BLE 任务调用一次）
static void t2BleMaintenanceTick() {
#if defined(CONFIG_NIMBLE_ENABLED)
  const uint32_t now = (uint32_t)millis();
  // 1) 加密/配对结果观测：看 conn_desc.sec_state.encrypted；10s 未加密重试一次，再失败断开重广播
  if (t2BleConnected && t2BleConnHandle != 0xFFFFu) {
    ble_gap_conn_desc desc = {};
    if (ble_gap_conn_find(t2BleConnHandle, &desc) == 0) {
      const bool enc = desc.sec_state.encrypted != 0;
      if (enc != t2BleSecEncrypted) t2BleSecEncrypted = enc;
      if (enc) t2BleSecPending = false;
    }
    if (t2BleSecPending && (uint32_t)(now - t2BleSecStartMs) >= 10000u) {
      if (t2BleSecAttempts < 2u) {
        const int rc = ble_gap_security_initiate(t2BleConnHandle);
        t2BleSecLastRc = (int32_t)rc;
        t2BleSecAttempts++;
        t2BleSecStartMs = now ? now : 1u;
      } else {
        t2BleSecPending = false;
        t2BleSecTimeouts++;
        t2BleSetLastError("pairing-timeout");
        (void)ble_gap_terminate(t2BleConnHandle, 0x13);  // 远端用户终止，触发断开重广播
      }
    }
  }
#endif
  // 2) 广播看门狗：未连接且广播意外停止时每 5s 重开（BLE 自愈）
  if (t2BleApiReady && !t2BleConnected && (uint32_t)(now - t2BleAdvLastCheckMs) >= 5000u) {
    t2BleAdvLastCheckMs = now ? now : 1u;
    BLEAdvertising *adv = BLEDevice::getAdvertising();
    if (adv && !adv->isAdvertising()) {
      adv->setName(T2_BLE_API_NAME);
      adv->addServiceUUID(T2_BLE_SVC_UUID);
      adv->setScanResponse(true);
      t2BleAdvStarted = adv->start();
      t2BleAdvRestarts++;
      ESP_LOGW("bleapi", "adv watchdog restart ok=%d", t2BleAdvStarted ? 1 : 0);
    }
  }
}

struct T2BleInitCtx {
  volatile bool done;
  volatile bool ok;
};
static T2BleInitCtx t2BleInitCtx = {false, false};
static volatile bool t2BleInitHelperAlive = false;

// BLEDevice::init() 等 NimBLE 同步无超时（C5 从机不响应 HCI 会永久阻塞）：放到独立任务限时等待。
static void t2BleInitHelperTask(void *arg) {
  (void)arg;
  t2BleInitCtx.ok = BLEDevice::init(T2_BLE_API_NAME);
  t2BleInitCtx.done = true;
  t2BleInitHelperAlive = false;
  vTaskDelete(nullptr);
}

static bool t2BleInitStackBounded() {
  if (t2BleInitHelperAlive) return false;
  t2BleInitCtx.done = false;
  t2BleInitCtx.ok = false;
  t2BleInitHelperAlive = true;
  if (xTaskCreatePinnedToCore(t2BleInitHelperTask, "bleInit", 4096, nullptr, 1, nullptr, 0) != pdPASS) {
    t2BleInitHelperAlive = false;
    return false;
  }
  const uint32_t started = (uint32_t)millis();
  while (!t2BleInitCtx.done) {
    if ((uint32_t)((uint32_t)millis() - started) > 20000u) {
      t2BleInitTimeouts++;
      t2BleSetLastError("ble-init-timeout");
      return false;
    }
    vTaskDelay(pdMS_TO_TICKS(50));
  }
  return t2BleInitCtx.ok;
}

static void t2BleApiTask(void *arg) {
  (void)arg;
  // 2CAN：webTask 在注册完全部路由后才会启动本任务（此时热点已启动）。

  for (;;) {
    if (!t2BleApiOwnsStack) t2BleApiOwnsStack = true;
    if (!t2BleInitHelperAlive && t2BleInitStackBounded()) {
      t2BleInitOk = true;
      T2CAN_SERIAL_PRINTLN("[BLE API] stack ready");
      break;
    }
    if (!t2BleInitHelperAlive) t2BleSetLastError("bledevice-init-failed");
    T2CAN_SERIAL_PRINTLN("[BLE API] BLEDevice::init not ready; retry");
    vTaskDelay(pdMS_TO_TICKS(3000));
  }

#if defined(CONFIG_NIMBLE_ENABLED)
  // 即使 S3XY 先初始化过 BLEDevice，也把广播名改回本设备的默认名
  ble_svc_gap_device_name_set(T2_BLE_API_NAME);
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

  t2BleServer = BLEDevice::createServer();
  if (!t2BleServer) {
    t2BleSetLastError("ble-server-create-failed");
    T2CAN_SERIAL_PRINTLN("[BLE API] createServer failed");
    vTaskDelete(nullptr);
    return;
  }
  t2BleServer->setCallbacks(new T2BleServerCallbacks());

  BLEService *svc = t2BleServer->createService(T2_BLE_SVC_UUID);
  if (!svc) {
    t2BleSetLastError("ble-service-create-failed");
    vTaskDelete(nullptr);
    return;
  }
  t2BleRxChar = svc->createCharacteristic(
      T2_BLE_RX_UUID,
      BLECharacteristic::PROPERTY_WRITE | BLECharacteristic::PROPERTY_WRITE_NR |
          BLECharacteristic::PROPERTY_WRITE_ENC);
  if (t2BleRxChar) t2BleRxChar->setCallbacks(new T2BleRxCallbacks());
  t2BleTxChar = svc->createCharacteristic(T2_BLE_TX_UUID, BLECharacteristic::PROPERTY_NOTIFY);
  if (t2BleTxChar) t2BleTxChar->setCallbacks(new T2BleTxCallbacks());
  svc->start();

  BLEAdvertising *adv = BLEDevice::getAdvertising();
  if (adv) {
    adv->setName(T2_BLE_API_NAME);
    adv->addServiceUUID(T2_BLE_SVC_UUID);
    adv->setScanResponse(true);
    t2BleAdvStarted = adv->start();
  }
  t2BleApiReady = true;
  t2BleAdvLastCheckMs = (uint32_t)millis();
  T2CAN_SERIAL_PRINTLN("[BLE API] advertising " T2_BLE_API_NAME);

  String line;
  line.reserve(256);
  uint32_t lastByteMs = 0;
  uint32_t lastMaintMs = 0;
  for (;;) {
#if defined(CONFIG_NIMBLE_ENABLED)
    t2BleTryConnUpd();
#endif
    if ((uint32_t)((uint32_t)millis() - lastMaintMs) >= 100u) {
      lastMaintMs = (uint32_t)millis();
      t2BleMaintenanceTick();
    }
    const int c = t2BleRxPop();
    if (c < 0) {
      if (line.length() > 0u && (uint32_t)(millis() - lastByteMs) > 1500u) line = "";
      vTaskDelay(pdMS_TO_TICKS(8));
      continue;
    }
    const char ch = (char)c;
    if (ch == '\r') continue;
    if (ch == '\n') {
      if (line.length() > 0u) t2BleApiProcessLine(line);
      line = "";
      continue;
    }
    if (line.length() < T2_BLE_LINE_MAX) {
      line += ch;
      lastByteMs = (uint32_t)millis();
    } else {
      line = "";
      t2BleSetLastError("request too long");
    }
  }
}

static void t2BleApiEnsureStarted() {
  if (t2BleApiTaskCreated) return;
  t2BleApiTaskCreated = true;
  BaseType_t ok = xTaskCreatePinnedToCore(t2BleApiTask, "bleApi", 12288, nullptr, 1, nullptr, 0);
  if (ok != pdPASS) {
    t2BleApiTaskCreated = false;
    t2BleSetLastError("ble-task-create-failed");
    T2CAN_SERIAL_PRINTLN("[BLE API] task create failed");
  }
}

static String t2BleApiStatusJson() {
  String s;
  s.reserve(384);
  JsonWriterArduino jw(s);
  jw.boolean("ok", true);
  jw.boolean("supported", true);
  jw.string("name", T2_BLE_API_NAME);
  jw.boolean("taskCreated", t2BleApiTaskCreated);
  jw.boolean("stackOwned", t2BleApiOwnsStack);
  jw.boolean("ready", t2BleApiReady);
  jw.boolean("connected", t2BleConnected);
  jw.u32("connHandle", t2BleConnHandle);
  jw.u32("mtu", t2BleTxMtu);
  jw.u32("requests", t2BleApiRequests);
  jw.u32("errors", t2BleApiErrors);
  jw.u32("connEvents", t2BleConnEvents);
  jw.u32("discEvents", t2BleDiscEvents);
  jw.u32("notifyOk", t2BleNotifyOk);
  jw.u32("notifyErr", t2BleNotifyErr);
  jw.u32("lastNotifyStatus", t2BleLastNotifyStatus);
  jw.u32("lastNotifyCode", t2BleLastNotifyCode);
  jw.i32("connUpdRc", t2BleConnUpdRc);
  jw.boolean("stackInitOk", t2BleInitOk);
  jw.u32("initTimeouts", t2BleInitTimeouts);
  jw.boolean("advStarted", t2BleAdvStarted);
  jw.u32("advRestarts", t2BleAdvRestarts);
  jw.boolean("secEncrypted", t2BleSecEncrypted);
  jw.boolean("secPending", t2BleSecPending);
  jw.u32("secAttempts", t2BleSecAttempts);
  jw.u32("secTimeouts", t2BleSecTimeouts);
  jw.i32("secLastRc", t2BleSecLastRc);
  jw.u32("lastReqAgeMs", t2BleLastReqMs ? (uint32_t)(millis() - t2BleLastReqMs) : 0u);
  jw.u32("lastRxAgeMs", t2BleLastRxMs ? (uint32_t)(millis() - t2BleLastRxMs) : 0u);
  jw.string("lastError", t2BleLastError);
  jw.string("serviceUuid", T2_BLE_SVC_UUID);
  jw.string("rxUuid", T2_BLE_RX_UUID);
  jw.string("txUuid", T2_BLE_TX_UUID);
  jw.boolean("encryptedWrite", true);
  jw.string("pairing", "JustWorks+SC+bonding");
  jw.finish();
  return s;
}

// 清空本机保存的 BLE 绑定信息（NimBLE NVS store）；返回 true 表示成功。
static bool t2BleApiForgetBonds() {
#if defined(CONFIG_NIMBLE_ENABLED)
  if (!t2BleApiOwnsStack) return false;
  return ble_store_clear() == 0;
#else
  return false;
#endif
}
