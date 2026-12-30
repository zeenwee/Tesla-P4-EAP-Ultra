// Host-side runtime tests: compiles the away-park blocks extracted from
// 03_宿主原文件/vehicle_logic.h against minimal stubs, then exercises the
// fixed state machine (DONE restore, 0x3C2 loop, second round, abort/fault
// fallback, doors, configurable 0x399 bits).
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <algorithm>
#include <fstream>
#include <map>
#include <string>
#include <utility>
#include <vector>

#include "../../P4-CAN-Universal-v3.29.3/away_park_pure.h"
#include "../../P4-CAN-Universal-v3.29.3/away_park_simulation_pure.h"
#include "../../P4-CAN-Universal-v3.29.3/vehicle_detect_pure.h"

// ── minimal firmware stubs ──────────────────────────────────────────────
typedef int esp_err_t;
enum {
  ESP_OK = 0,
  ESP_FAIL = -1,
  ESP_ERR_INVALID_STATE = 0x103,
  ESP_ERR_TIMEOUT = 0x107,
};
typedef int portMUX_TYPE;
#define portMUX_INITIALIZER_UNLOCKED 0
static inline void portENTER_CRITICAL(portMUX_TYPE *) {}
static inline void portEXIT_CRITICAL(portMUX_TYPE *) {}
typedef int SemaphoreHandle_t;
static SemaphoreHandle_t canTxBarrierMutex = 1;
#define pdTRUE 1
static bool g_barrierBusy = false;
static uint32_t g_waitViolations = 0;
static inline int xSemaphoreTake(SemaphoreHandle_t, uint32_t wait) {
  if (wait != 0u) ++g_waitViolations;
  return g_barrierBusy ? 0 : pdTRUE;
}
static inline void xSemaphoreGive(SemaphoreHandle_t) {}
static inline void delay(uint32_t) { ++g_waitViolations; }
static inline void vTaskDelay(uint32_t) { ++g_waitViolations; }
typedef uint32_t TickType_t;
#define pdMS_TO_TICKS(x) (x)

enum P4CanBusStub : uint8_t { P4_BODY = 0, P4_CHASSIS = 1, P4_PARTY = 2, P4_CAN_COUNT = 3 };
struct CanFrame { uint32_t can_id; uint8_t can_dlc; uint8_t bus; uint8_t data[8]; };
struct twai_message_t { uint32_t identifier; uint8_t data_length_code; bool extd; bool rtr; uint8_t data[8]; };

static uint8_t g_now = 0;
static uint32_t g_nowMs = 0;
static inline uint32_t millis() { return g_nowMs; }
static inline uint8_t p4CanBusA() { return P4_BODY; }
static inline uint8_t p4CanBusB() { return P4_CHASSIS; }
static inline bool p4CanAllRunning() { return true; }
static volatile uint32_t p4CanBusOffCount[P4_CAN_COUNT] = {};

static bool g_admissionOpen = true;
static inline bool twaiNonSummonAdmissionOpen() { return g_admissionOpen; }
static inline uint32_t canTxEpochSnapshot() { return 1u; }

struct FakeTx { uint16_t id; uint8_t dlc; uint8_t bus; uint8_t data[8]; };
static std::vector<FakeTx> g_tx;
static bool g_failTx = false;

static void recordTx(uint16_t id, uint8_t dlc, uint8_t bus, const uint8_t *data) {
  FakeTx f{};
  f.id = id;
  f.dlc = dlc;
  f.bus = bus;
  if (data) memcpy(f.data, data, dlc > 8 ? 8 : dlc);
  g_tx.push_back(f);
}
static inline esp_err_t p4CanSendFrame(const CanFrame *in) {
  if (g_failTx) return ESP_FAIL;
  recordTx((uint16_t)in->can_id, in->can_dlc, in->bus, in->data);
  return ESP_OK;
}
static inline bool canTxNativeASend(const CanFrame *out, uint32_t, esp_err_t &errOut, void *) {
  if (g_failTx) { errOut = ESP_FAIL; return true; }
  recordTx((uint16_t)out->can_id, out->can_dlc, out->bus, out->data);
  errOut = ESP_OK;
  return true;
}
static inline esp_err_t canTxTwaiTransmitWithMaskTagged(const twai_message_t *msg, uint32_t,
                                                        uint8_t, uint8_t) {
  if (g_failTx) return ESP_FAIL;
  recordTx((uint16_t)msg->identifier, msg->data_length_code, P4_CHASSIS, msg->data);
  return ESP_OK;
}
static inline void researchCaptureObserveTxVh(uint16_t, uint8_t, const uint8_t *, bool) {}
static int g_researchCaptureRequests = 0;
static inline bool researchCaptureRequest(uint8_t) { ++g_researchCaptureRequests; return true; }
#define NATIVE_A_TX_OK 1
#define NATIVE_A_TX_SEND_ERROR 2
#define CAN_TX_TRACE_SOURCE_DEFAULT 0
#define CAN_TX_FRESH_VH 1
static inline void canATraceRecordTx(const CanFrame *, int, esp_err_t, int) {}
static bool featureBoolPersist(const char *, bool) { return true; }

static uint8_t g_nvsDasR = 24, g_nvsDasP = 25, g_nvsDasW = 26;
static uint8_t g_nvsCdSec = 20;
class Preferences {
public:
  bool begin(const char *, bool) { return true; }
  void end() {}
  size_t putUChar(const char *key, uint8_t value) {
    if (strcmp(key, "apDasR") == 0) g_nvsDasR = value;
    else if (strcmp(key, "apDasP") == 0) g_nvsDasP = value;
    else if (strcmp(key, "apDasW") == 0) g_nvsDasW = value;
    else if (strcmp(key, "apCdSec") == 0) g_nvsCdSec = value;
      return 1;
  }
  size_t putBool(const char *, bool) { return 1; }
};

// ── gear stubs for auto-P reset check (2026-12-22) ──────────────────────
enum TeslaGearStub : uint8_t {
  TESLA_GEAR_INVALID = 0,
  TESLA_GEAR_P = 1,
  TESLA_GEAR_R = 2,
  TESLA_GEAR_N = 3,
  TESLA_GEAR_D = 4,
};
static portMUX_TYPE stateMux = 0;
static bool g_stubGearFresh = false;
static uint8_t g_stubGearRaw = TESLA_GEAR_INVALID;
static bool r79FreshGearRawLocked(uint32_t, uint8_t &rawOut) {
  if (!g_stubGearFresh) return false;
  rawOut = g_stubGearRaw;
  return true;
}

// ── extracted host runtime ──────────────────────────────────────────────
#include "away_park_runtime_extract.inc"

// ── minimal web_api stubs + extracted away-park HTTP handlers ───────────
class String {
public:
  std::string s;
  String() {}
  String(const char *p) : s(p ? p : "") {}
  size_t length() const { return s.size(); }
  char operator[](size_t i) const { return s[i]; }
  long toInt() const { return std::strtol(s.c_str(), nullptr, 10); }
  String &operator+=(const char *p) { if (p) s += p; return *this; }
  String &operator+=(const String &o) { s += o.s; return *this; }
  String &operator+=(char c) { s += c; return *this; }
  friend String operator+(const String &a, const String &b) { String r; r.s = a.s + b.s; return r; }
  friend String operator+(const String &a, const char *b) { String r; r.s = a.s + (b ? b : ""); return r; }
};

class JsonWriterArduino {
public:
  explicit JsonWriterArduino(String &out) : out_(out), first_(true) { out_.s += "{"; }
  void key(const char *k) {
    if (!first_) out_.s += ",";
    first_ = false;
    out_.s += "\"";
    out_.s += k;
    out_.s += "\":";
  }
  void boolean(const char *k, bool v) { key(k); out_.s += v ? "true" : "false"; }
  void u32(const char *k, uint32_t v) { key(k); out_.s += std::to_string(v); }
  void i32(const char *k, int32_t v) { key(k); out_.s += std::to_string(v); }
  void string(const char *k, const char *v) { key(k); out_.s += "\""; out_.s += v ? v : ""; out_.s += "\""; }
  void raw(const char *k, const String &v) { key(k); out_.s += v.s; }
  void raw(const char *k, const char *v) { key(k); out_.s += v ? v : "null"; }
  void finish() { out_.s += "}"; }
private:
  String &out_;
  bool first_;
};

struct WebServerStub {
  std::vector<std::pair<std::string, std::string>> args;
  int status = 0;
  String body;
  bool hasArg(const char *name) const {
    for (const auto &kv : args) if (kv.first == name) return true;
    return false;
  }
  String arg(const char *name) const {
    for (const auto &kv : args) if (kv.first == name) return String(kv.second.c_str());
    return String();
  }
  void sendHeader(const char *, const char *) {}
  void send(int code, const char *, const String &b) { status = code; body = b; }
  void clear() { args.clear(); status = 0; body = String(); }
};
static WebServerStub server;

static bool httpBoolArg(const char *name, bool &out) {
  if (!server.hasArg(name)) return false;
  const String v = server.arg(name);
  if (v.s == "1" || v.s == "true") { out = true; return true; }
  if (v.s == "0" || v.s == "false") { out = false; return true; }
  return false;
}

#include "web_api_away_park_extract.inc"

// ── test helpers ────────────────────────────────────────────────────────
static int g_checks = 0;
static int g_failures = 0;
#define CHECK(cond) do { \
  ++g_checks; \
  if (!(cond)) { \
    ++g_failures; \
    std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
  } \
} while (0)

static void clearTx() { g_tx.clear(); }
static int countTxId(uint16_t id) {
  int n = 0;
  for (const auto &f : g_tx) if (f.id == id) ++n;
  return n;
}
static int countTxIdBus(uint16_t id, uint8_t bus) {
  int n = 0;
  for (const auto &f : g_tx) if (f.id == id && f.bus == bus) ++n;
  return n;
}
static const FakeTx *findTx(uint16_t id, int skip = 0) {
  for (const auto &f : g_tx) {
    if (f.id != id) continue;
    if (skip-- == 0) return &f;
  }
  return nullptr;
}

static void feedDas(bool ready, bool parked, bool waitBrake = false) {
  uint8_t d[8] = {};
  d[3] = (uint8_t)((ready ? 1 : 0) | (parked ? 2 : 0) | (waitBrake ? 4 : 0));
  awayParkObserveDas399(d, 8, 0);
}
static void feed293CanB(const uint8_t *data) {
  twai_message_t f{};
  f.identifier = 0x293;
  f.data_length_code = 8;
  memcpy(f.data, data, 8);
  awayParkObserve293CanB(f);
}
static void feed293CanBDefault() {
  uint8_t d[8] = {0x01, 0x02, 0x03, 0x00, 0x05, 0x06, 0x00, 0x00};
  d[7] = teslaAdditiveChecksumPure(0x293, d);
  feed293CanB(d);
}
static void feed30a() {
  uint8_t d[8] = {0x00, 0x11, 0x22, 0x33, 0x44, 0x55, 0x00, 0x00};
  d[7] = awayParkSimulationChecksum30aPure(d);
  CanFrame f{};
  f.can_id = 0x30A;
  f.can_dlc = 8;
  f.bus = P4_BODY;  // 2026-12-18: PARTY 禁止注入帧回发，测试模板改挂 BODY
  memcpy(f.data, d, 8);
  awayParkSimulationObserveA(f, millis());
}
static void feed3a1A() {
  uint8_t d[8] = {0, 0, 0, 0, 0x03, 0, 0x12, 0};
  d[7] = awayParkSimulationChecksum3a1Pure(d);
  CanFrame f{};
  f.can_id = 0x3A1;
  f.can_dlc = 8;
  f.bus = P4_BODY;
  memcpy(f.data, d, 8);
  awayParkSimulationObserveA(f, millis());
}
static void feed3c2Stock() {
  uint8_t d[8] = {0x00, 0, 0, 0, 0, 0, 0x05, 0x00};
  awayParkStockObserve3c2(P4_CHASSIS, 0x3C2, 8, d, millis());
}
static void feedDoorsOpen() {
  uint8_t d102[8] = {0x10, 0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77};  // front latch OPEN, rear nibble 1
  uint8_t d2e1[8] = {0x08, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x55};  // mux0; anyClosureOpen|anyDoorOpen set
  awayParkSimulationObserveDoor(P4_CHASSIS, 0x102, 8, d102, millis());
  awayParkSimulationObserveDoor(P4_CHASSIS, 0x2E1, 8, d2e1, millis());
}

static void feedDoorsClosed() {
  uint8_t d102[8] = {0x12, 0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77};  // front latch CLOSED(2), rear nibble 1
  uint8_t d2e1[8] = {0x08, 0x01, 0x02, 0x03, 0x04, 0x05, 0x00, 0x55};  // mux0; closure/door open bits clear
  awayParkSimulationObserveDoor(P4_CHASSIS, 0x102, 8, d102, millis());
  awayParkSimulationObserveDoor(P4_CHASSIS, 0x2E1, 8, d2e1, millis());
}

static void feedSlot(uint8_t slotType, bool valid = true) {
  uint8_t d[8] = {0, 0, 0, 0, 0, 0, 40, 60};
  d[0] = (uint8_t)(slotType & 3u);
  if (!valid) { d[6] = 0xFF; d[7] = 0xFF; }
  awayParkObserveSlot24E(2u, AWAY_PARK_SLOT_VEH_ID_PURE, d, 8, millis());
}

static void keepAlive(uint32_t t) {
  g_nowMs = t;
  feedDas(true, false);
  feed293CanBDefault();
  feedSlot(1);
}

static void resetUpstreamForTest() {
  // 2026-12-22：新板 CAN3 发送正常 → 默认直发 PARTY、关 BODY/CHASSIS 改路
  awayParkAllowParty30a = true;
  awayParkSeat30aAltBus = false;
  awayParkBrakeBypass = false;
  awayParkBrakeSeenHigh = false;
  awayParkBrakePulseUntilMs = 0u;
  awayParkBrakeTxCount = 0u;
  awayParkSeatLogReset();
}

static void resetAll() {
  resetUpstreamForTest();
  g_tx.clear();
  g_failTx = false;
  g_admissionOpen = true;
  g_nowMs = 0;
  awayParkEnabledApply(false);
  awayParkEnabled = false;
  awayParkSimulationEnabled = false;
  awayParkSimulation30aValid = false;
  awayParkSimulation3a1AValid = false;
  awayParkSimulation3a1BValid = false;
  memset(awayParkStock3c2Valid, 0, sizeof(awayParkStock3c2Valid));
  memset(awayParkStock3c2Ms, 0, sizeof(awayParkStock3c2Ms));
  memset(awayParkStock102Valid, 0, sizeof(awayParkStock102Valid));
  memset(awayParkStock2e1Valid, 0, sizeof(awayParkStock2e1Valid));
  awayParkRaw102Seen = false;
  awayParkRaw2e1Seen = false;
  awayParkRaw102Closed = false;
  awayParkRaw2e1Closed = false;
  awayParkRaw102Ms = 0u;
  awayParkRaw2e1Ms = 0u;
  awayParkDasBitsApply(24, 25, 26);
  awayParkReset();
  awayParkPhase = AWAY_PARK_PHASE_IDLE;
  awayParkPhaseMs = 0;
  awayParkRequest = AWAY_PARK_REQ_NONE_PURE;
  awayParkRestoreDone = true;
  awayParkRestoreState = AP_RESTORE_NONE;
  awayParkRestoreAttempts = 0;
  awayParkRestoreAccepted = 0;
  awayParkAbortPending = false;
  awayParkAbortFailed = false;
  awayParkSlotInvalidSinceMs = 0;
  awayParkClearRoundLocked();
  g_barrierBusy = false;
  awayParkTriggerBlocked = false;
  awayParkSessionStartMs = 0u;
  awayParkDoorOpenSeen = false;
  awayParkDoorClosedSinceMs = 0u;
  awayParkCountdownDeadlineMs = 0u;
  awayParkConditionsLostSinceMs = 0u;
  awayParkLastTxMs = 0;
  awayParkLastTxOkMs = 0;
  awayParkConsecutiveTxFail = 0;
  awayParkLastTxErr = 0;
  awayParkLastStockMs = 0u;
  awayParkLastAStockMs = 0u;
  awayParkLastBStockMs = 0u;
  awayParkLastAStockDlc = 0u;
  awayParkLastBStockDlc = 0u;
  awayParkSlotMs = 0u;
  awayParkSlotType = 0xFF;
  awayParkSlotEverValid = false;
  awayParkDasMs = 0u;
  awayParkDasFresh = false;
  awayParkReady = false;
  awayParkParked = false;
  awayParkWaitBrake = false;
  for (uint8_t b = 0; b < P4_CAN_COUNT; ++b) awayParkSimulation3c2LastMsBus[b] = 0u;
  awayParkSimulation3a1LastMs = 0u;
  awayParkSafetyTest = false;
  awayParkManualSlot = false;
  awayParkSwcEnabled = false;
  awayParkSwcSource = AWAY_PARK_SWC_LEFT_PRESS_PURE;
  awayParkCountdownSec = AWAY_PARK_COUNTDOWN_DEFAULT_SEC_PURE;
  g_nvsCdSec = AWAY_PARK_COUNTDOWN_DEFAULT_SEC_PURE;
  awayParkSwcHits = 0u;
  awayParkInjectKickPending = false;
  awayParkNeedRearm = false;
  awayParkAutoResetCount = 0u;
  awayParkAutoParkResetCount = 0u;
  awayParkAutoDisablePersistPending = false;
  awayParkSimFailStreak = 0;
  awayParkSimLastOkMs = 0u;
  awayParkSimLastAttemptMs = 0u;
  awayParkSessionSawNonPark = false;
  g_stubGearFresh = false;
  g_stubGearRaw = TESLA_GEAR_INVALID;
  awayParkSimulation3a1ANextValid = false;
  awayParkSimulation3a1BNextValid = false;
  awayParkSimulationRetryClear();
  awayParkSimRetryEnqueued = 0u;
  awayParkSimRetryOk = 0u;
  awayParkSimRetryFail = 0u;
  awayParkSimRetryDropped = 0u;
  for (uint8_t b = 0; b < P4_CAN_COUNT; ++b) {
    awayParkGood102Valid[b] = false;
    awayParkGood2e1Valid[b] = false;
    awayParkGood3c2Valid[b] = false;
  }
  awayParkGoodDoorMs = 0u;
  awayParkGood3c2Ms = 0u;
  awayParkDoorOpenCapturePending = false;
  awayParkRaw102Seen = false;
  awayParkRaw102Closed = false;
  for (uint8_t b = 0; b < P4_CAN_COUNT; ++b) p4CanBusOffCount[b] = 0u;
  g_tx.clear();
}

static void primeReady(uint32_t t) {
  g_nowMs = t;
  feedDas(true, false);
  feed293CanBDefault();
}

// 总开关已授权后：喂齐模板/就绪/车位/原车 0x293，再 tick 触发 B1 自动注入。
static void startAutoInjection(uint32_t t, uint8_t slotType = 1) {
  g_nowMs = t;
  feed30a();
  feed3a1A();
  feed3c2Stock();
  feedDoorsClosed();
  feedDas(true, false);
  feed293CanBDefault();
  feedSlot(slotType);
  awayParkTick(t);
}

static void openThenCloseDoorAndReachCountdown(uint32_t &openAt, uint32_t &cdStart) {
  openAt = g_nowMs + 100;
  g_nowMs = openAt;
  keepAlive(openAt);
  feedDoorsOpen();
  awayParkTick(openAt);
  CHECK(awayParkPhase == AWAY_PARK_PHASE_WAIT_EXIT);
  CHECK(awayParkDoorOpenSeen);

  uint32_t closeAt = openAt + 100;
  g_nowMs = closeAt;
  keepAlive(closeAt);
  feedDoorsClosed();
  awayParkTick(closeAt);  // closedSince = closeAt
  CHECK(awayParkPhase == AWAY_PARK_PHASE_WAIT_EXIT);

  g_nowMs = closeAt + AWAY_PARK_DOOR_CLOSED_DEBOUNCE_MS_PURE - 1;
  keepAlive(g_nowMs);
  feedDoorsClosed();
  awayParkTick(g_nowMs);
  CHECK(awayParkPhase == AWAY_PARK_PHASE_WAIT_EXIT);

  g_nowMs = closeAt + AWAY_PARK_DOOR_CLOSED_DEBOUNCE_MS_PURE;
  keepAlive(g_nowMs);
  feedDoorsClosed();
  awayParkTick(g_nowMs);
  CHECK(awayParkPhase == AWAY_PARK_PHASE_COUNTDOWN);
  CHECK(awayParkCountdownDeadlineMs == g_nowMs + (uint32_t)awayParkCountdownSec * 1000u);
  cdStart = g_nowMs;
}

// No blocking/retry work on a normal service iteration. Time is simulated here.
static void drainCleanup() {
  for (int i = 0; i < 16 && awayParkRestoreState == AP_RESTORE_PENDING; ++i) {
    const auto count = g_tx.size();
    awayParkTick(++g_nowMs);
    CHECK(g_tx.size() <= count + 1);
  }
  CHECK(awayParkRestoreState != AP_RESTORE_PENDING);
  CHECK(g_waitViolations == 0);
}

static void testDoneRestoreAndSecondRound() {
  resetAll();
  CHECK(awayParkEnabledApply(true));
  CHECK(awayParkPhase == AWAY_PARK_PHASE_IDLE);
  CHECK(!awayParkSimulationGateLocked());  // 总开关常开仅授权，不立刻注入

  startAutoInjection(1000);
  CHECK(awayParkPhase == AWAY_PARK_PHASE_WAIT_EXIT);
  CHECK(!awayParkRestoreDone);
  CHECK(awayParkSimulationGateLocked());

  // 没检测到车门打开过：即使车门一直关也不能进入倒计时
  g_nowMs = 1200;
  keepAlive(1200);
  feedDoorsClosed();
  awayParkTick(1200);
  CHECK(awayParkPhase == AWAY_PARK_PHASE_WAIT_EXIT);
  CHECK(!awayParkDoorOpenSeen);

  uint32_t openAt = 0, cdStart = 0;
  openThenCloseDoorAndReachCountdown(openAt, cdStart);

  // 20 秒倒计时：每秒喂新鲜帧与关门帧，保持 COUNTDOWN
  uint32_t lastDoorAt = cdStart;
  for (uint32_t t = cdStart + 1000; t < cdStart + AWAY_PARK_COUNTDOWN_MS_PURE; t += 1000) {
    g_nowMs = t;
    keepAlive(t);
    if ((uint32_t)(t - lastDoorAt) >= 1000u) {
      feedDoorsClosed();
      lastDoorAt = t;
    }
    awayParkTick(t);
    CHECK(awayParkPhase == AWAY_PARK_PHASE_COUNTDOWN);
  }
  g_nowMs = cdStart + AWAY_PARK_COUNTDOWN_MS_PURE - 1;
  keepAlive(g_nowMs);
  feedDoorsClosed();
  awayParkTick(g_nowMs);
  CHECK(awayParkPhase == AWAY_PARK_PHASE_COUNTDOWN);

  g_nowMs = cdStart + AWAY_PARK_COUNTDOWN_MS_PURE;
  keepAlive(g_nowMs);
  feedDoorsClosed();
  awayParkTick(g_nowMs);
  CHECK(awayParkPhase == AWAY_PARK_PHASE_BEGIN);
  CHECK(awayParkRequest == AWAY_PARK_REQ_BEGIN_PURE);
  CHECK(awayParkActiveDirection == 2u);  // slotType 1 -> direction 2

  // 原车 0x293 来帧触发回发开始码 12
  clearTx();
  g_nowMs += 10;
  feed293CanBDefault();
  const FakeTx *cmd = findTx(0x293);
  CHECK(cmd != nullptr);
  if (cmd) CHECK(((cmd->data[3] >> 4) & 0x0F) == 2u);  // slotType 1 -> direction 2 preserved

  // BEGIN 期间仿真安全帧正常改写
  clearTx();
  g_nowMs += 40;
  feed30a();
  const FakeTx *m30a = findTx(0x30A);
  CHECK(m30a != nullptr);
  if (m30a) CHECK((m30a->data[0] & 0x1Fu) == 0x09u);

  // 0x399 parked=1 -> DONE 还原原车帧并停止注入
  clearTx();
  g_nowMs += 100;
  feedDas(true, true);
  awayParkTick(g_nowMs);
  CHECK(awayParkPhase == AWAY_PARK_PHASE_DONE);
  CHECK(awayParkRequest == AWAY_PARK_REQ_NONE_PURE);
  CHECK(awayParkRestoreDone);
  CHECK(!awayParkSimulationGateLocked());
  CHECK(!awayParkTriggerBlocked);  // 2026-12-19：不再锁存
  CHECK(g_tx.size() <= 1u);
  drainCleanup();
  CHECK(countTxId(0x30A) == 1);
  CHECK(countTxId(0x3A1) == 0); // 超过新鲜度，不能回放
  CHECK(countTxId(0x3C2) == 1);
  CHECK(countTxId(0x102) == 1);
  CHECK(countTxId(0x2E1) == 1);
  CHECK(awayParkRestoreState == AP_RESTORE_FAILED); // 快照不完整
  const FakeTx *r3c2 = findTx(0x3C2);
  CHECK(r3c2 && (r3c2->data[6] & 0x0F) == 0x05u);
  const FakeTx *r30a = findTx(0x30A);
  CHECK(r30a && (r30a->data[0] & 0x1Fu) == 0x00u);

  // DONE 后停止注入，观察点不再回发改写帧
  clearTx();
  g_nowMs += 50;
  feed30a();
  feed3c2Stock();
  awayParkTick(g_nowMs + 10);
  CHECK(countTxId(0x30A) == 0);
  CHECK(countTxId(0x3C2) == 0);

  // DONE 8s 后自动复位回 IDLE：清车位确认/锁存，只留一次“重新确认”防手滑循环触发
  const uint32_t donePhaseMs = awayParkPhaseMs;
  g_nowMs = donePhaseMs + AWAY_PARK_FAULT_FALLBACK_MS_PURE;
  awayParkTick(g_nowMs);
  CHECK(awayParkPhase == AWAY_PARK_PHASE_IDLE);
  CHECK(awayParkRestoreDone);
  CHECK(!awayParkTriggerBlocked);
  CHECK(!awayParkManualSlot);
  CHECK(awayParkNeedRearm);
  CHECK(awayParkAutoResetCount >= 1u);
  CHECK(!awayParkSafetyTest);

  // 条件仍满足、但刚自动复位：需要用户重新点「已选好车位」/手动开始，不会自己打转
  g_nowMs += 100;
  keepAlive(g_nowMs);
  feedDoorsClosed();
  feedSlot(1);
  awayParkTick(g_nowMs);
  CHECK(awayParkPhase == AWAY_PARK_PHASE_IDLE);
  CHECK(awayParkNeedRearm);

  // 用户明确确认车位后即可重新进入注入（不再有旧“锁存必须重开总开关”）
  CHECK(awayParkManualSlotSet(true));
  CHECK(!awayParkNeedRearm);
  g_nowMs += 100;
  keepAlive(g_nowMs);
  feedDoorsClosed();
  feedSlot(1);
  awayParkTick(g_nowMs);
  CHECK(awayParkPhase == AWAY_PARK_PHASE_WAIT_EXIT);
  CHECK(!awayParkTriggerBlocked);
}

static void test3c2Loop() {
  resetAll();
  g_nowMs = 5000;
  CHECK(awayParkEnabledApply(true));
  startAutoInjection(5000);
  CHECK(awayParkPhase == AWAY_PARK_PHASE_WAIT_EXIT);
  clearTx();
  g_nowMs = 5100;
  keepAlive(5100);
  feed3c2Stock();
  // observe sends modified 0x3C2 immediately while injection is active
  CHECK(countTxId(0x3C2) == 1);
  const FakeTx *f = findTx(0x3C2);
  CHECK(f && (f->data[6] & 0x0F) == 0x0Au);  // buckle ON + occupancy ON
  CHECK(f && f->bus == P4_CHASSIS);
  // 2026-12-27 安全带保持：默认关（= 旧版“不周期灌帧”，只 1:1 回发）；只有手动打开才每 100ms 补发 0x3C2。
  CHECK(!awayParkSeatHold);
  clearTx();
  g_nowMs = 5200;
  keepAlive(5200);
  awayParkTick(5200);
  CHECK(countTxId(0x3C2) == 0);
  CHECK(awayParkSeatHoldSet(true));
  clearTx();
  g_nowMs = 5400;
  keepAlive(5400);
  awayParkTick(5400);
  CHECK(countTxId(0x3C2) >= 1);
  {
    const FakeTx *h = findTx(0x3C2);
    CHECK(h && (h->data[6] & 0x0F) == 0x0Au);
  }
  CHECK(awayParkSeatHoldSet(false));
  clearTx();
  g_nowMs = 5600;
  keepAlive(5600);
  awayParkTick(5600);
  CHECK(countTxId(0x3C2) == 0);
}

static void testDoors() {
  resetAll();
  g_nowMs = 6000;
  CHECK(awayParkEnabledApply(true));
  startAutoInjection(6000);
  CHECK(awayParkPhase == AWAY_PARK_PHASE_WAIT_EXIT);
  clearTx();
  g_nowMs = 6100;
  keepAlive(6100);
  feedDoorsOpen();
  const FakeTx *f102 = findTx(0x102);
  CHECK(f102 != nullptr);
  if (f102) CHECK(f102->data[0] == 0x12u);  // front latch CLOSED(2), rear nibble 1 preserved
  const FakeTx *f2e1 = findTx(0x2E1);
  CHECK(f2e1 != nullptr);
  if (f2e1) CHECK(f2e1->data[6] == 0x00u);  // bits 1/2 cleared
  // 原始车门状态必须记录成“打开”，用于开->关确认
  bool seen102 = false, seen2e1 = false, allClosed = false, anyOpen = false;
  awayParkRawDoorSnapshot(millis(), seen102, seen2e1, allClosed, anyOpen);
  CHECK(seen102 && seen2e1);
  CHECK(!allClosed);
  CHECK(anyOpen);
  // 已经是全关的原始帧不再重复回发
  clearTx();
  g_nowMs = 6150;
  keepAlive(6150);
  feedDoorsClosed();
  CHECK(countTxId(0x102) == 0);
  CHECK(countTxId(0x2E1) == 0);
  awayParkRawDoorSnapshot(millis(), seen102, seen2e1, allClosed, anyOpen);
  CHECK(allClosed && !anyOpen);
  // 0x2E1 其它 mux 页（byte0&7 != 0）即使 byte6 bit1/2=1 也必须被忽略，
  // 不能把 raw 状态顶成“开门”也不能触发误改写（修复页面车门状态闪烁）。
  clearTx();
  g_nowMs = 6200;
  keepAlive(6200);
  feedDoorsClosed();
  uint8_t mux1OpenBits[8] = {0x09, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x55};
  for (uint8_t mux = 1; mux < 8; ++mux) {
    uint8_t d[8];
    memcpy(d, mux1OpenBits, 8);
    d[0] = (uint8_t)(mux | 0x08u);
    awayParkSimulationObserveDoor(P4_CHASSIS, 0x2E1, 8, d, g_nowMs);
  }
  CHECK(countTxId(0x2E1) == 0);
  awayParkRawDoorSnapshot(millis(), seen102, seen2e1, allClosed, anyOpen);
  CHECK(allClosed && !anyOpen);
}

static void testAbortAndFaultFallback() {
  resetAll();
  g_nowMs = 10000;
  CHECK(awayParkEnabledApply(true));
  primeReady(10000);
  feedDoorsClosed();
  feedSlot(1);
  CHECK(awayParkBegin());
  CHECK(awayParkPhase == AWAY_PARK_PHASE_BEGIN);
  // abort -> ABORTING 期间 CAN 轮每轮最多做一项还原（非阻塞）；1s 保持后自动复位回 IDLE（不再锁存）
  CHECK(awayParkAbort());
  CHECK(awayParkPhase == AWAY_PARK_PHASE_ABORTING);
  for (uint32_t t = 10001; t < 11000; t += 100) {
    awayParkTick(t);
  }
  g_nowMs = 11001;
  awayParkTick(11001);
  CHECK(awayParkPhase == AWAY_PARK_PHASE_IDLE);
  CHECK(awayParkRequest == AWAY_PARK_REQ_NONE_PURE);
  CHECK(!awayParkTriggerBlocked);
  CHECK(!awayParkManualSlot);
  drainCleanup();
  CHECK(awayParkRestoreState == AP_RESTORE_UNCONFIRMED);

  // 中止后自动复位：重新喂新鲜帧即可再次手动开始（无需重开总开关）
  g_nowMs = 11200;
  feedDas(true, false);
  feedDoorsClosed();
  feed293CanBDefault();
  feedSlot(1);
  CHECK(awayParkBegin());
  CHECK(awayParkPhase == AWAY_PARK_PHASE_BEGIN);

  // fault auto-reset: begin again, fail all TX; after 1.5s -> 直接自动复位回 IDLE（不再停留在 FAULT）
  resetAll();
  g_nowMs = 12000;
  CHECK(awayParkEnabledApply(true));
  feedDas(true, false);
  feedDoorsClosed();
  feed293CanBDefault();
  feedSlot(1);
  CHECK(awayParkBegin());
  CHECK(awayParkPhase == AWAY_PARK_PHASE_BEGIN);
  g_failTx = true;
  g_nowMs = 12010;
  feed293CanBDefault();
  g_nowMs = 13500;
  feedDas(true, false);
  feedDoorsClosed();
  feed293CanBDefault();  // keep stock fresh, fails
  clearTx();
  g_nowMs = 13600;
  awayParkTick(13600);
  CHECK(awayParkPhase == AWAY_PARK_PHASE_IDLE);
  CHECK(awayParkLastReason == 7u);
  CHECK(awayParkRestoreDone);
  CHECK(!awayParkTriggerBlocked);
  CHECK(!awayParkManualSlot);
  CHECK(awayParkEnabled);                      // 2026-12-25：失败自动复位保留总开关授权
  CHECK(awayParkSimulationEnabled);
  CHECK(awayParkNeedRearm);                    // 等条件释放或重新确认车位后再自动触发
  CHECK(!awayParkAutoDisablePersistPending);   // 不再落盘 apEnabled=false
  CHECK(!awayParkSimulationGateLocked());
  CHECK(awayParkAutoResetCount >= 1u);
  // 失败后的还原仍在后台进行，不会阻塞主流程
  g_failTx = false;
  drainCleanup();

  // manual reset returns to IDLE and clears failure display/rearm
  g_nowMs += 1000;
  CHECK(awayParkReset());
  CHECK(awayParkPhase == AWAY_PARK_PHASE_IDLE);
  CHECK(awayParkRestoreDone);
  CHECK(awayParkLastTxErr == 0);
  CHECK(awayParkRequest == AWAY_PARK_REQ_NONE_PURE);
  CHECK(!awayParkNeedRearm);

  // 授权保留（无需重开总开关）；条件满足即可再次自动触发
  g_nowMs += 100;
  CHECK(awayParkEnabled);
  feedDas(true, false);
  feedDoorsClosed();
  feed293CanBDefault();
  feedSlot(1);
  awayParkTick(g_nowMs);
  CHECK(awayParkPhase == AWAY_PARK_PHASE_WAIT_EXIT);
}

static void testDasBitsConfig() {
  resetAll();
  CHECK(awayParkDasBitsApply(8, 9, 10));
  CHECK(awayParkDasReadyBit == 8 && awayParkDasParkedBit == 9 && awayParkDasWaitBrakeBit == 10);
  g_nowMs = 30000;
  uint8_t d[8] = {};
  d[1] = (uint8_t)((1 << 0) | (1 << 2));  // bit8 ready + bit10 waitBrake
  d[3] = 0xFF;  // legacy bits must NOT be interpreted under custom config
  awayParkObserveDas399(d, 8, 0);
  CHECK(awayParkReady);
  CHECK(!awayParkParked);
  CHECK(awayParkWaitBrake);
  CHECK(!awayParkDasBitsValidPure(8, 8, 10));
  CHECK(awayParkDasBitsApply(24, 25, 26));
  d[3] = 0x00;
  awayParkObserveDas399(d, 8, 0);
  CHECK(!awayParkReady);
  CHECK(!awayParkParked);
  CHECK(!awayParkWaitBrake);
  d[3] = 0x01;
  awayParkObserveDas399(d, 8, 0);
  CHECK(awayParkReady);
}

static void testWebApi() {
  resetAll();
  server.clear();
  // no args -> 400
  httpAwayParkUpdate();
  CHECK(server.status == 400);
  // enable + configure DAS bits in one call
  server.clear();
  server.args = {{"enabled", "1"}, {"dasReadyBit", "8"}, {"dasParkedBit", "9"},
                 {"dasWaitBrakeBit", "10"}};
  httpAwayParkUpdate();
  CHECK(server.status == 200);
  CHECK(g_nvsDasR == 8 && g_nvsDasP == 9 && g_nvsDasW == 10);
  CHECK(awayParkDasReadyBit == 8 && awayParkDasParkedBit == 9 && awayParkDasWaitBrakeBit == 10);
  CHECK(server.body.s.find("\"dasReadyBit\":8") != std::string::npos);
  CHECK(server.body.s.find("\"autoAuthorized\":true") != std::string::npos);
  CHECK(server.body.s.find("\"rewriting\":false") != std::string::npos);  // 仅授权，未触发注入
  CHECK(server.body.s.find("\"phase\":\"idle\"") != std::string::npos);
  // partial DAS bits -> 400 and no state change
  server.clear();
  server.args = {{"dasReadyBit", "20"}};
  httpAwayParkUpdate();
  CHECK(server.status == 400);
  CHECK(awayParkDasReadyBit == 8);
  // out-of-range / duplicate bits -> 400
  server.clear();
  server.args = {{"dasReadyBit", "8"}, {"dasParkedBit", "8"}, {"dasWaitBrakeBit", "10"}};
  httpAwayParkUpdate();
  CHECK(server.status == 400);
  // reset handler always 200 and restores defaults? bits stay custom; phase idle + restoreDone
  server.clear();
  httpAwayParkReset();
  CHECK(server.status == 200);
  CHECK(awayParkPhase == AWAY_PARK_PHASE_IDLE);
  CHECK(awayParkRestoreDone);
  CHECK(server.body.s.find("\"restoreDone\":false") != std::string::npos);
  CHECK(server.body.s.find("\"restoreStatus\":\"none\"") != std::string::npos);
  CHECK(server.body.s.find("\"exitPermitted\":false") != std::string::npos);
  CHECK(server.body.s.find("\"phase\":\"idle\"") != std::string::npos);
  // stats snapshot fields
  const String js = awayParkStatsJson();
  CHECK(js.s.find("\"txFailStreak\":") != std::string::npos);
  CHECK(js.s.find("\"lastTxOkAgeMs\":") != std::string::npos);
  CHECK(js.s.find("\"faultCount\":") != std::string::npos);
  CHECK(js.s.find("\"autoAuthorized\":") != std::string::npos);
  CHECK(js.s.find("\"triggerCondition\":") != std::string::npos);
  CHECK(js.s.find("\"triggerBlocked\":") != std::string::npos);
  CHECK(js.s.find("\"sessionRemainMs\":") != std::string::npos);
  CHECK(js.s.find("\"countdownRemainMs\":") != std::string::npos);
  CHECK(js.s.find("\"doorAllClosed\":") != std::string::npos);
  CHECK(awayParkDasBitsApply(24, 25, 26));
}

static void testSessionTimeoutNoDoorCycle() {
  resetAll();
  CHECK(awayParkEnabledApply(true));
  startAutoInjection(10000);
  CHECK(awayParkPhase == AWAY_PARK_PHASE_WAIT_EXIT);
  CHECK(awayParkSimulationGateLocked());
  CHECK(awayParkDoorOpenSeen == false);
  const uint32_t sessionStart = awayParkSessionStartMs;
  CHECK(sessionStart == 10000u);

  // 一直只喂新鲜帧与“车门全关”，从未出现开门事件，接近 120s 时仍等待
  uint32_t lastDoorAt = 10000;
  for (uint32_t t = 11000; t < sessionStart + AWAY_PARK_SESSION_TIMEOUT_MS_PURE; t += 1000) {
    g_nowMs = t;
    keepAlive(t);
    if ((uint32_t)(t - lastDoorAt) >= 1000u) {
      feedDoorsClosed();
      lastDoorAt = t;
    }
    awayParkTick(t);
    CHECK(awayParkPhase == AWAY_PARK_PHASE_WAIT_EXIT);
  }
  g_nowMs = sessionStart + AWAY_PARK_SESSION_TIMEOUT_MS_PURE - 1;
  keepAlive(g_nowMs);
  feedDoorsClosed();
  awayParkTick(g_nowMs);
  CHECK(awayParkPhase == AWAY_PARK_PHASE_WAIT_EXIT);

  // 120s 到点：取消注入 + 排还原 + **立即自动复位回 IDLE**（不再进 FAULT 锁存）
  clearTx();
  g_nowMs = sessionStart + AWAY_PARK_SESSION_TIMEOUT_MS_PURE;
  keepAlive(g_nowMs);
  feedDoorsClosed();
  awayParkTick(g_nowMs);
  CHECK(awayParkPhase == AWAY_PARK_PHASE_IDLE);
  CHECK(awayParkLastReason == AWAY_PARK_REASON_SESSION_TIMEOUT);
  CHECK(awayParkRestoreDone);
  CHECK(!awayParkSimulationGateLocked());
  CHECK(!awayParkTriggerBlocked);
  CHECK(!awayParkManualSlot);
  CHECK(awayParkEnabled);                // 失败自动复位保留总开关授权
  CHECK(awayParkSimulationEnabled);
  CHECK(awayParkNeedRearm);              // 等条件释放或重新确认车位
  CHECK(!awayParkAutoDisablePersistPending);
  CHECK(awayParkAutoResetCount >= 1u);
  drainCleanup();
  CHECK(countTxId(0x30A) == 0); // 不重放两分钟前的快照
  CHECK(countTxId(0x3A1) == 0);
  CHECK(countTxId(0x3C2) == 0);
  CHECK(countTxId(0x102) == 1);
  CHECK(countTxId(0x2E1) == 1);
  CHECK(awayParkRestoreState == AP_RESTORE_FAILED);

  // 授权保留：点「已选好车位」重新确认车位（清 needRearm）后即可按条件再次自动触发
  g_nowMs += 100;
  CHECK(awayParkManualSlotSet(true));
  keepAlive(g_nowMs);
  feedDoorsClosed();
  feedSlot(1);
  awayParkTick(g_nowMs);
  CHECK(awayParkPhase == AWAY_PARK_PHASE_WAIT_EXIT);
  CHECK(!awayParkTriggerBlocked);
}

static void testConditionsLostAndAbortAutoFlow() {
  // 车位失效超过 1s 宽限：取消注入 + 还原原车帧（原因 12）
  resetAll();
  CHECK(awayParkEnabledApply(true));
  startAutoInjection(20000);
  CHECK(awayParkPhase == AWAY_PARK_PHASE_WAIT_EXIT);

  g_nowMs = 20100;
  keepAlive(20100);
  feedDoorsOpen();
  awayParkTick(20100);
  CHECK(awayParkPhase == AWAY_PARK_PHASE_WAIT_EXIT);
  CHECK(awayParkDoorOpenSeen);

  // 2026-12-22：WAIT_EXIT/COUNTDOWN 不再因车位/就绪/0x293 短时丢失自动复位或停注入
  //（与安全帧测试对齐）；只在 120s 会话超时 / DONE / 中止 / 关总开关时停。
  bool gateStayedOpen = false;
  for (uint32_t t = 20200; t <= 25200; t += 100) {
    g_nowMs = t;
    feedDas(true, false);
    feed293CanBDefault();
    feedSlot(1, false);  // 车位失效（非全零：d6/d7=0xFF）
    feedDoorsClosed();
    awayParkTick(t);
    CHECK(awayParkPhase == AWAY_PARK_PHASE_WAIT_EXIT);
    if (awayParkSimulationGateLocked()) gateStayedOpen = true;
  }
  CHECK(gateStayedOpen);
  CHECK(awayParkPhase == AWAY_PARK_PHASE_WAIT_EXIT);
  CHECK(awayParkSimulationGateLocked());
  // 会话总超时（120s）仍会停注入 + 还原 + 自动复位
  const uint32_t timeoutAt = 20000u + AWAY_PARK_SESSION_TIMEOUT_MS_PURE + 100u;
  g_nowMs = timeoutAt;
  feedDas(true, false);
  feed293CanBDefault();
  feedSlot(1, false);
  feedDoorsClosed();
  awayParkTick(timeoutAt);
  CHECK(awayParkPhase == AWAY_PARK_PHASE_IDLE);
  CHECK(awayParkLastReason == AWAY_PARK_REASON_SESSION_TIMEOUT);
  CHECK(awayParkRestoreDone);
  CHECK(!awayParkSimulationGateLocked());
  CHECK(!awayParkManualSlot);
  CHECK(awayParkEnabled);                // 失败自动复位保留总开关授权
  CHECK(awayParkNeedRearm);
  CHECK(!awayParkAutoDisablePersistPending);
  CHECK(awayParkAutoResetCount >= 1u);
  drainCleanup();

  // 等待下车/倒计时阶段点中止：直接停注入、还原原车帧，不回发 0x293 开始/中止；自动复位回 IDLE
  resetAll();
  CHECK(awayParkEnabledApply(true));
  startAutoInjection(30000);
  CHECK(awayParkPhase == AWAY_PARK_PHASE_WAIT_EXIT);
  uint32_t openAt = 0, cdStart = 0;
  openThenCloseDoorAndReachCountdown(openAt, cdStart);
  CHECK(awayParkPhase == AWAY_PARK_PHASE_COUNTDOWN);
  clearTx();
  CHECK(awayParkAbort());
  CHECK(awayParkPhase == AWAY_PARK_PHASE_IDLE);
  CHECK(awayParkRestoreDone);
  CHECK(!awayParkSimulationGateLocked());
  CHECK(!awayParkTriggerBlocked);
  CHECK(!awayParkManualSlot);
  CHECK(g_tx.empty()); // HTTP 中止在 Web 线程不能抢 TX
  drainCleanup();
  CHECK(countTxId(0x293) == 0);
  CHECK(countTxId(0x30A) == 1);
  CHECK(awayParkRestoreState == AP_RESTORE_UNCONFIRMED);
}

static void testNewFixes20261216() {
  // 1a) 有 0x24E 车位的车型：车位丢失后手动开始被拒（NO_SLOT）
  resetAll();
  CHECK(awayParkEnabledApply(true));
  g_nowMs = 5000;
  primeReady(5000);
  feedSlot(2);  // 该车给出过合法 0x24E 车位
  {
    uint8_t zero[8] = {};
    awayParkObserveSlot24E(2u, AWAY_PARK_SLOT_VEH_ID_PURE, zero, 8, 5000);
  }
  CHECK(!awayParkBegin());
  CHECK(awayParkLastTxErr == AWAY_PARK_TX_ERR_NO_SLOT);
  CHECK(awayParkPhase == AWAY_PARK_PHASE_IDLE);

  // 1b) 实车 2026-12-18：本车 0x24E 恒全零（从未给过合法车位），0x399 bit24 ready 即
  //     “已选好车位 + 准备就绪”。方向未知（0x293 恒为 9 SEARCH）时仍允许开始，写入开始码 12。
  resetAll();
  CHECK(awayParkEnabledApply(true));
  g_nowMs = 5200;
  primeReady(5200);
  CHECK(!awayParkSlotEverValid);
  feedDoorsClosed();
  CHECK(awayParkBegin());
  CHECK(awayParkPhase == AWAY_PARK_PHASE_BEGIN);
  CHECK(awayParkActiveDirection == 0u);
  clearTx();
  g_nowMs = 5260;
  feed293CanBDefault();  // 原车新一帧 0x293 → 板端改写为开始码 12 回发
  {
    const FakeTx *b = findTx(0x293);
    CHECK(b != nullptr);
    if (b) CHECK(((b->data[3] >> 4) & 0x0F) == 12u);
  }
  awayParkEnabledApply(false);  // 清理：本项测试结束
  drainCleanup();

  // 1c) 2026-12-18 实车：往 CAN3(PARTY) 回发注入帧会把该路打成 bus-off（TxAccepted 45 / BusOff 44）。
  //     注入与还原一律不往 PARTY 发；BODY/CHASSIS 照常。
  resetAll();
  CHECK(awayParkEnabledApply(true));
  startAutoInjection(5400);
  CHECK(awayParkPhase == AWAY_PARK_PHASE_WAIT_EXIT);
  clearTx();
  {
    uint8_t d102[8] = {0x10, 0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77};  // front latch OPEN
    uint8_t d2e1[8] = {0x08, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x55};  // anyDoorOpen set
    awayParkSimulationObserveDoor(P4_PARTY, 0x102, 8, d102, millis());
    awayParkSimulationObserveDoor(P4_PARTY, 0x2E1, 8, d2e1, millis());
    awayParkSimulationObserveDoor(P4_BODY, 0x102, 8, d102, millis());
  }
  CHECK(g_tx.size() > 0);
  for (size_t i = 0; i < g_tx.size(); ++i) CHECK(g_tx[i].bus != P4_PARTY);
  {
    int body = 0;
    for (size_t i = 0; i < g_tx.size(); ++i)
      if (g_tx[i].id == 0x102 && g_tx[i].bus == P4_BODY) ++body;
    CHECK(body == 1);  // BODY 仍正常回发
  }

  // 2) 0x24E 全零页立即清；非全零无效帧 300ms 清
  resetAll();
  CHECK(awayParkEnabledApply(true));
  g_nowMs = 6000;
  feedDas(true, false);
  feed293CanBDefault();
  feedSlot(2);
  CHECK(awayParkSlotMs != 0u && awayParkSlotType == 2);
  {
    uint8_t zero[8] = {};
    awayParkObserveSlot24E(2u, AWAY_PARK_SLOT_VEH_ID_PURE, zero, 8, 6100);
    CHECK(awayParkSlotMs == 0u && awayParkSlotType == 0xFFu);
  }
  feedSlot(2);
  CHECK(awayParkSlotMs != 0u);
  {
    uint8_t bad[8] = {0, 0, 0, 0, 0, 0, 0xFF, 0xFF};
    awayParkObserveSlot24E(2u, AWAY_PARK_SLOT_VEH_ID_PURE, bad, 8, 6200);
    CHECK(awayParkSlotMs != 0u);
    awayParkObserveSlot24E(2u, AWAY_PARK_SLOT_VEH_ID_PURE, bad, 8, 6400);
    CHECK(awayParkSlotMs != 0u);
    awayParkObserveSlot24E(2u, AWAY_PARK_SLOT_VEH_ID_PURE, bad, 8, 6500);
    CHECK(awayParkSlotMs == 0u);
  }

  // 3) 多路模板回发：0x102 / 0x2E1 / 0x3C2 在两条总线上都回发
  resetAll();
  CHECK(awayParkEnabledApply(true));
  startAutoInjection(20000);
  CHECK(awayParkPhase == AWAY_PARK_PHASE_WAIT_EXIT);
  clearTx();
  {
    uint8_t d102open[8] = {0x10, 0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77};
    awayParkSimulationObserveDoor(P4_BODY, 0x102, 8, d102open, millis());
    awayParkSimulationObserveDoor(P4_CHASSIS, 0x102, 8, d102open, millis());
    int body = 0, chassis = 0;
    for (size_t i = 0; i < g_tx.size(); ++i) {
      if (g_tx[i].id == 0x102 && g_tx[i].bus == P4_BODY) ++body;
      if (g_tx[i].id == 0x102 && g_tx[i].bus == P4_CHASSIS) ++chassis;
    }
    CHECK(body == 1);
    CHECK(chassis == 1);
    uint8_t d2e1open[8] = {0x08, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x55};
    g_tx.clear();
    awayParkSimulationObserveDoor(P4_BODY, 0x2E1, 8, d2e1open, millis());
    awayParkSimulationObserveDoor(P4_CHASSIS, 0x2E1, 8, d2e1open, millis());
    body = chassis = 0;
    for (size_t i = 0; i < g_tx.size(); ++i) {
      if (g_tx[i].id == 0x2E1 && g_tx[i].bus == P4_BODY) ++body;
      if (g_tx[i].id == 0x2E1 && g_tx[i].bus == P4_CHASSIS) ++chassis;
    }
    CHECK(body == 1);
    CHECK(chassis == 1);
    uint8_t d3c2[8] = {0x00, 0x55, 0x55, 0x55, 0x00, 0x00, 0x59, 0x45};
    g_tx.clear();
    awayParkStockObserve3c2(P4_BODY, 0x3C2, 8, d3c2, millis());
    awayParkStockObserve3c2(P4_CHASSIS, 0x3C2, 8, d3c2, millis());
    body = chassis = 0;
    for (size_t i = 0; i < g_tx.size(); ++i) {
      if (g_tx[i].id == 0x3C2 && g_tx[i].bus == P4_BODY) { ++body; CHECK((g_tx[i].data[6] & 0x0F) == 0x0A); }
      if (g_tx[i].id == 0x3C2 && g_tx[i].bus == P4_CHASSIS) { ++chassis; CHECK((g_tx[i].data[6] & 0x0F) == 0x0A); }
    }
    CHECK(body == 1);
    CHECK(chassis == 1);
  }

  // 4) 3A1 实车帧（seed 0x14）被接受并注入，注入帧校验用 0x14
  resetAll();
  CHECK(awayParkEnabledApply(true));
  startAutoInjection(30000);
  CHECK(awayParkPhase == AWAY_PARK_PHASE_WAIT_EXIT);
  clearTx();
  {
    uint8_t d[8] = {0xE8, 0x4F, 0x00, 0x8A, 0x05, 0x78, 0xC2, 0x14};
    CanFrame f{};
    f.can_id = 0x3A1;
    f.can_dlc = 8;
    f.bus = P4_BODY;
    memcpy(f.data, d, 8);
    awayParkSimulationObserveA(f, millis());
    int n3a1 = 0;
    for (size_t i = 0; i < g_tx.size(); ++i) {
      if (g_tx[i].id != 0x3A1) continue;
      ++n3a1;
      CHECK(g_tx[i].bus == P4_BODY);
      CHECK(awayParkSimulation3a1SeedMatchPure(g_tx[i].data) == 0x14u);
      CHECK((g_tx[i].data[3] & 0x40) != 0);
    }
    CHECK(n3a1 == 1);
  }

  // 5) 新诊断字段出现在 stats / das JSON 中
  {
    String js = awayParkStatsJson();
    CHECK(js.s.find("\"simulationLastTxAgeMs\":") != std::string::npos);
    CHECK(js.s.find("\"simulationTx30a\":") != std::string::npos);
    CHECK(js.s.find("\"simulation3c2Valid\":") != std::string::npos);
    CHECK(js.s.find("\"simulationRestoreCount\":") != std::string::npos);
    String djs = awayParkDasDiagJson();
    CHECK(djs.s.find("\"slotRaw\":") != std::string::npos);
    CHECK(djs.s.find("\"door102Raw\":") != std::string::npos);
    CHECK(djs.s.find("\"door2e1Raw\":") != std::string::npos);
    CHECK(djs.s.find("\"simTx30a\":") != std::string::npos);
    CHECK(djs.s.find("\"sim3c2Valid\":") != std::string::npos);
  }

  // 6) 还原帧推进 0x30A 计数器并保持校验有效
  resetAll();
  CHECK(awayParkEnabledApply(true));
  startAutoInjection(40000);
  CHECK(awayParkPhase == AWAY_PARK_PHASE_WAIT_EXIT);
  clearTx();
  CHECK(awayParkAbort());
  drainCleanup();
  {
    int n = 0;
    for (size_t i = 0; i < g_tx.size(); ++i) {
      if (g_tx[i].id != 0x30A) continue;
      ++n;
      CHECK(awayParkSimulationChecksum30aPure(g_tx[i].data) == g_tx[i].data[7]);
    }
    CHECK(n == 1);
    CHECK(awayParkSimRestoreCount >= 1u);
  }
}

static void testSafetyBoundaries() {
  resetAll();
  CHECK(awayParkSupported());
  {
    const String js = awayParkStatsJson();
    CHECK(js.s.find("\"supported\":true") != std::string::npos);
    CHECK(js.s.find("\"monitorOnly\":false") != std::string::npos);
    CHECK(js.s.find("\"exitPermitted\":false") != std::string::npos);
    CHECK(js.s.find("\"vehicleConfirmed\":false") != std::string::npos);
  }
  CHECK(awayParkEnabledApply(true));
  CHECK(awayParkPhase == AWAY_PARK_PHASE_IDLE);
  server.clear(); server.args = {{"enabled", "0"}}; httpAwayParkUpdate(); CHECK(server.status == 200);
  server.clear(); server.args = {{"enabled", "1"}}; httpAwayParkUpdate(); CHECK(server.status == 200);
  startAutoInjection(3000);
  CHECK(awayParkPhase == AWAY_PARK_PHASE_WAIT_EXIT);
  clearTx(); g_nowMs += 10; feed30a(); CHECK(countTxId(0x30A) > 0); // 板端具备实际写入路径

  // 手动开始后车辆未就绪 → ARMED 等 30s；超时自动复位回 IDLE（不再卡在 FAULT/锁存）
  resetAll();
  CHECK(awayParkEnabledApply(true));
  g_nowMs = 3100;
  feedDas(false, false); feed293CanBDefault(); feedSlot(1); feedDoorsClosed();
  CHECK(awayParkBegin());
  CHECK(awayParkPhase == AWAY_PARK_PHASE_ARMED);
  CHECK(!awayParkBegin());
  clearTx();
  g_nowMs += AWAY_PARK_ARM_WINDOW_MS_PURE;
  feedDas(false, false); feed293CanBDefault(); feedSlot(1); feedDoorsClosed();
  awayParkTick(g_nowMs);
  CHECK(awayParkPhase == AWAY_PARK_PHASE_IDLE);
  CHECK(awayParkLastReason == 5u);
  CHECK(!awayParkTriggerBlocked);
  CHECK(!awayParkManualSlot);
  CHECK(awayParkEnabled);               // 失败自动复位保留总开关授权
  CHECK(awayParkNeedRearm);
  CHECK(!awayParkAutoDisablePersistPending);
  CHECK(awayParkRequest == AWAY_PARK_REQ_NONE_PURE);
  CHECK(countTxId(0x293) == 0);
  drainCleanup();
  // 授权保留：无需重开总开关即可重新手动开始（手动开始会清 needRearm，无锁存）
  g_nowMs += 100;
  CHECK(awayParkEnabled);
  feedDas(true, false); feed293CanBDefault(); feedSlot(1); feedDoorsClosed();
  CHECK(awayParkBegin());
  CHECK(awayParkPhase == AWAY_PARK_PHASE_BEGIN);
  awayParkEnabledApply(false);
  drainCleanup();

  resetAll(); CHECK(awayParkEnabledApply(true)); startAutoInjection(4000);
  CHECK(!awayParkBegin());
  CHECK(awayParkLastTxErr == AWAY_PARK_TX_ERR_BUSY);
  awayParkSimulationRecordTx(0, 0, true, 4000);
  g_nowMs = 4050;
  const auto previous = awayParkRoundOk;
  awayParkSimulationRecordTx(0, 0, false, 4050);
  CHECK(awayParkRoundOk == previous && awayParkRoundLastOkMs == 4000u);
  CHECK(!awayParkRoundLastAccepted);
  CHECK(awayParkStatsJson().s.find("\"simulationInjected\":false") != std::string::npos);
  CHECK(awayParkAbort());
  g_failTx = true;
  drainCleanup();
  CHECK(awayParkRestoreAttempts > 0 && awayParkRestoreAccepted == 0);
  CHECK(awayParkRestoreState == AP_RESTORE_FAILED);
  CHECK(awayParkStatsJson().s.find("\"restoreDone\":false") != std::string::npos);
  g_failTx = false;
  CHECK(awayParkBegin());  // 中止自动复位后无锁存，可直接重新手动开始
  CHECK(awayParkPhase == AWAY_PARK_PHASE_BEGIN);
  CHECK(awayParkAbort());
  drainCleanup();
  CHECK(awayParkEnabledApply(false)); CHECK(awayParkEnabledApply(true));
  CHECK(awayParkRoundOk == 0 && awayParkRoundLastOkMs == 0);
  CHECK(!awayParkRoundLastAccepted);

  resetAll(); CHECK(awayParkEnabledApply(true)); startAutoInjection(6000);
  uint32_t at, start;
  openThenCloseDoorAndReachCountdown(at, start);
  CHECK(!awayParkBegin());
  keepAlive(start + AWAY_PARK_COUNTDOWN_MS_PURE);
  feedDoorsClosed(); feedDas(false, false);
  awayParkTick(g_nowMs);
  CHECK(awayParkRequest == AWAY_PARK_REQ_NONE_PURE);
  CHECK(awayParkCountdownDeadlineMs == 0u);
  CHECK(awayParkPhase != AWAY_PARK_PHASE_BEGIN);

  resetAll(); CHECK(awayParkEnabledApply(true)); startAutoInjection(0xFFFFFFA0u);
  clearTx(); CHECK(awayParkAbort());
  g_barrierBusy = true;
  drainCleanup();
  CHECK(awayParkRestoreState == AP_RESTORE_FAILED);
  CHECK(g_waitViolations == 0 && g_tx.empty());
  resetAll(); CHECK(awayParkEnabledApply(true)); startAutoInjection(0xFFFFFFA0u);
  clearTx(); CHECK(awayParkAbort());
  g_nowMs += AP_CLEANUP_MAX_MS;
  awayParkTick(g_nowMs);
  CHECK(awayParkRestoreState == AP_RESTORE_FAILED && g_tx.empty());

  // 显式复位可重新授权；清理进行中不允许复位，复位后同车位/就绪可再次自动注入。
  resetAll(); CHECK(awayParkEnabledApply(true)); startAutoInjection(7000);
  uint32_t oa = 0, cs = 0; openThenCloseDoorAndReachCountdown(oa, cs);
  g_nowMs = cs + AWAY_PARK_COUNTDOWN_MS_PURE;
  keepAlive(g_nowMs); feedDoorsClosed(); awayParkTick(g_nowMs);
  CHECK(awayParkPhase == AWAY_PARK_PHASE_BEGIN);
  clearTx(); g_nowMs += 10; feedDas(true, true); awayParkTick(g_nowMs);
  CHECK(awayParkPhase == AWAY_PARK_PHASE_DONE);
  // 先把终态清理排空，再复位才能重新授权。
  CHECK(!awayParkReset()); // pending restore
  drainCleanup();
  g_nowMs = awayParkPhaseMs + AWAY_PARK_FAULT_FALLBACK_MS_PURE;
  awayParkTick(g_nowMs);
  CHECK(awayParkPhase == AWAY_PARK_PHASE_IDLE && !awayParkTriggerBlocked && awayParkNeedRearm);
  CHECK(awayParkReset());
  CHECK(!awayParkTriggerBlocked);
  CHECK(!awayParkNeedRearm);
  keepAlive(g_nowMs + 100);
  feedDoorsClosed(); awayParkTick(g_nowMs);
  CHECK(awayParkPhase == AWAY_PARK_PHASE_WAIT_EXIT);
}

// 安全帧测试模式（2026-12-18）：不看相位/就绪/车位，持续重发「司机在座+门已关」改写帧。
static void testSafetyFrameTestMode() {
  resetAll();
  // 关模式时门的注入闸门是关的（enabled 也未开）。
  CHECK(!awayParkSimulationGateLocked());
  CHECK(awayParkSafetyTestSet(true));
  CHECK(awayParkSimulationGateLocked());

  const uint8_t d102closed[8] = {0x22, 0xB3, 0x48, 0x04, 0x90, 0x6C, 0xA1, 0x09};
  const uint8_t d2e1closed[8] = {0x10, 0x21, 0x0B, 0x00, 0x12, 0x00, 0x20, 0x08};
  const uint8_t d3c2on[8] = {0x00, 0x55, 0x55, 0x55, 0x00, 0x00, 0x5A, 0x45};
  g_nowMs = 20000;

  // 2026-12-18 原作 README：「只在收到原车帧时基于该帧改写回发一次；不周期灌帧（连续灌会被判重复帧，反而直接挂 P）」。
  // 关门原帧进来：存 good 快照，但原车已关门 → 不回发（重复帧有害）。
  clearTx();
  awayParkSimulationObserveDoor(P4_BODY, 0x102, 8, d102closed, 20000);
  awayParkSimulationObserveDoor(P4_BODY, 0x2E1, 8, d2e1closed, 20000);
  awayParkStockObserve3c2(P4_BODY, 0x3C2, 8, d3c2on, 20000);
  CHECK(g_tx.empty());

  // 开门原帧（真实 2026-12-18 抓包值）：observe 立刻回发「整帧关门快照」，只一帧。
  clearTx();
  const uint8_t d102open[8] = {0x21, 0x33, 0x49, 0x84, 0x90, 0x6C, 0xA1, 0x09};
  awayParkSimulationObserveDoor(P4_BODY, 0x102, 8, d102open, 20100);
  CHECK(g_tx.size() == 1);
  if (g_tx.size() == 1) {
    CHECK(g_tx[0].id == 0x102);
    CHECK(g_tx[0].bus == P4_BODY);
    CHECK(memcmp(g_tx[0].data, d102closed, 8) == 0);  // 整帧关门快照，不是半改帧
  }

  // 2E1 mux0 开门页（byte6 0x20→0x26）→ 回发清掉开门位的 0x20。
  clearTx();
  const uint8_t d2e1open[8] = {0x10, 0x21, 0x04, 0x00, 0x12, 0x00, 0x26, 0x08};
  awayParkSimulationObserveDoor(P4_BODY, 0x2E1, 8, d2e1open, 20200);
  CHECK(g_tx.size() == 1);
  if (g_tx.size() == 1) CHECK(g_tx[0].id == 0x2E1 && (g_tx[0].data[6] & 0x06) == 0);

  // 3C2 mux0 安全带 OFF 页（0x59）→ 改写成 ON（0x0A 低半字节）回发。
  clearTx();
  const uint8_t d3c2off[8] = {0x10, 0x55, 0x55, 0x55, 0x00, 0x00, 0x59, 0x55};
  awayParkStockObserve3c2(P4_BODY, 0x3C2, 8, d3c2off, 20300);
  CHECK(g_tx.size() == 1);
  if (g_tx.size() == 1) CHECK(g_tx[0].id == 0x3C2 && (g_tx[0].data[6] & 0x0F) == 0x0A);

  // 打开安全帧测试时挂了一次性 kick：第一次 resend tick 把缓存的「关门/在座」各推一帧；
  // 之后不周期灌帧（没有失败重试时再跑 tick 一帧不发）。
  clearTx();
  awayParkSimulationResendTick(20400);
  CHECK(countTxId(0x102) == 1);
  CHECK(countTxId(0x2E1) == 1);
  CHECK(countTxId(0x3C2) >= 1);
  clearTx();
  awayParkSimulationResendTick(20500);
  // 2026-12-27 安全带保持默认关：回到“不周期灌帧”（0x102/0x2E1/0x3C2 都不再补发）；
  // 打开开关后才每 100ms 补发 0x3C2；关掉即停。
  CHECK(countTxId(0x102) == 0);
  CHECK(countTxId(0x2E1) == 0);
  CHECK(countTxId(0x3C2) == 0);
  CHECK(awayParkSeatHoldSet(true));
  clearTx();
  awayParkSimulationResendTick(20510);
  CHECK(countTxId(0x3C2) >= 1);
  CHECK(awayParkSeatHoldSet(false));
  clearTx();
  awayParkSimulationResendTick(20550);
  CHECK(g_tx.empty());

  // 原车回到关门帧：不再需要回发。
  clearTx();
  awayParkSimulationObserveDoor(P4_BODY, 0x102, 8, d102closed, 20600);
  CHECK(g_tx.empty());

  CHECK(awayParkSafetyTestSet(false));
  CHECK(!awayParkSimulationGateLocked());

  // 0x102 关门→开门：置 pending，并在 awayParkTick（CAN 任务）里自动触发一次研究抓包。
  resetAll();
  g_researchCaptureRequests = 0;
  g_nowMs = 30000;
  awayParkSimulationObserveDoor(P4_BODY, 0x102, 8, d102closed, 30000);     // 先关门
  CHECK(!awayParkDoorOpenCapturePending);
  {
    uint8_t d102open[8] = {0x11, 0x00, 0x48, 0x04, 0x90, 0x6C, 0xA1, 0x09}; // 开门
    awayParkSimulationObserveDoor(P4_BODY, 0x102, 8, d102open, 30100);
  }
  CHECK(awayParkDoorOpenCapturePending);
  g_nowMs = 30200;
  awayParkTick(30200);
  CHECK(g_researchCaptureRequests == 1);
  CHECK(!awayParkDoorOpenCapturePending);
}

// 手动确认车位 + 方向盘确认键（2026-12-19）。
static void testManualSlotAndSwc() {
  resetAll();
  CHECK(!awayParkManualSlot);
  CHECK(awayParkManualSlotSet(true));
  CHECK(awayParkManualSlot);
  CHECK(awayParkManualSlotSet(false));

  CHECK(awayParkSwcConfigApply(true, AWAY_PARK_SWC_LEFT_PRESS_PURE));
  CHECK(awayParkSwcEnabled);
  CHECK(awayParkSwcSource == AWAY_PARK_SWC_LEFT_PRESS_PURE);
  uint8_t swc[8] = {0x29, 0x55, 0, 0, 0, 0, 0, 0x80};  // mux1, 左右键 OFF(1)
  awayParkSwcObserve(0x3C2, 8, swc);
  CHECK(!awayParkManualSlot);
  swc[0] = 0x49;  // 左键 ON(2)（bits5-6 == 2）
  awayParkSwcObserve(0x3C2, 8, swc);
  CHECK(awayParkManualSlot);
  CHECK(awayParkSwcHits >= 1u);

  awayParkManualSlotSet(false);
  swc[0] = 0x48;  // 非 mux1 页（byte0&3==0）→ 不认
  awayParkSwcObserve(0x3C2, 8, swc);
  CHECK(!awayParkManualSlot);

  swc[0] = 0x49;
  CHECK(awayParkSwcConfigApply(false, AWAY_PARK_SWC_LEFT_PRESS_PURE));
  awayParkSwcObserve(0x3C2, 8, swc);  // 关掉开关后不触发
  CHECK(!awayParkManualSlot);
}

// 2026-12-19：安全注入可靠性（失败重试 / 0x3A1 离座页仍回“在座页” / ready 掉不关闸 / 失败自动复位 / 逐步测试）
static void testReliabilityFixes20261219() {
  // 1) 互斥锁忙导致首次发送失败 → 进重试槽，下一轮重发成功（不再直接丢帧）
  resetAll();
  g_nowMs = 50000;
  CHECK(awayParkSafetyTestSet(true));
  clearTx();
  awayParkSimulationResendTick(50000);  // 消费安全帧测试的 kick
  clearTx();
  const uint8_t d102closed[8] = {0x22, 0xB3, 0x48, 0x04, 0x90, 0x6C, 0xA1, 0x09};
  const uint8_t d102open[8] = {0x21, 0x33, 0x49, 0x84, 0x90, 0x6C, 0xA1, 0x09};
  const uint8_t d2e1closed[8] = {0x10, 0x21, 0x0B, 0x00, 0x12, 0x00, 0x20, 0x08};
  awayParkSimulationObserveDoor(P4_BODY, 0x102, 8, d102closed, 50100);
  awayParkSimulationObserveDoor(P4_BODY, 0x2E1, 8, d2e1closed, 50100);
  clearTx();
  g_barrierBusy = true;
  awayParkSimulationObserveDoor(P4_BODY, 0x102, 8, d102open, 50200);
  CHECK(countTxId(0x102) == 0);
  CHECK(awayParkSimRetryPending >= 1u);
  g_barrierBusy = false;
  awayParkSimulationResendTick(50200 + AWAY_PARK_TX_RETRY_GAP_MS);
  CHECK(countTxId(0x102) == 1);
  CHECK(awayParkSimRetryOk >= 1u);
  CHECK(awayParkSimRetryPending == 0);
  {
    const FakeTx *f = findTx(0x102);
    CHECK(f && memcmp(f->data, d102closed, 8) == 0);
  }

  // 2) 驱动发送返回失败 → 同样进重试槽；一次失败不会让“开门瞬间”漏帧
  clearTx();
  awayParkSimulationObserveDoor(P4_BODY, 0x102, 8, d102closed, 50250);
  clearTx();
  g_failTx = true;
  awayParkSimulationObserveDoor(P4_CHASSIS, 0x102, 8, d102open, 50300);
  // CHASSIS 没有关门快照时也会用当前帧做半改兜底
  CHECK(countTxId(0x102) == 0);
  CHECK(awayParkSimRetryPending >= 1u);
  g_failTx = false;
  awayParkSimulationResendTick(50300 + AWAY_PARK_TX_RETRY_GAP_MS);
  int chassis102 = 0;
  for (const auto &f : g_tx) {
    if (f.id == 0x102 && f.bus == P4_CHASSIS) {
      ++chassis102;
      CHECK(awayParkDoor102LatchClosedPure(f.data, 8));
    }
  }
  CHECK(chassis102 == 1);

  // 3) 0x3A1：司机离座后原车切到“离座页”(driverPresent=0)，仍要每帧回发缓存“在座页”改写帧；
  //    与原车同频（每收一帧回一帧），且超过旧的 3s 模板有效期后仍能继续（会话内 120s）。
  resetAll();
  g_nowMs = 60000;
  CHECK(awayParkSafetyTestSet(true));
  clearTx();
  awayParkSimulationResendTick(60000);
  clearTx();
  const uint8_t d3a1present[8] = {0xE8, 0x4E, 0x00, 0xCA, 0x00, 0x78, 0x62, 0xEE};
  const uint8_t d3a1absent[8] = {0x29, 0xFA, 0x40, 0x43, 0x3D, 0x00, 0xF0, 0xE7};
  {
    CanFrame f{};
    f.can_id = 0x3A1; f.can_dlc = 8; f.bus = P4_BODY;
    memcpy(f.data, d3a1present, 8);
    awayParkSimulationObserveA(f, 60100);
  }
  CHECK(g_tx.empty());  // 原车本身已是“在座”正确值，不需要回发
  clearTx();
  {
    CanFrame f{};
    f.can_id = 0x3A1; f.can_dlc = 8; f.bus = P4_BODY;
    memcpy(f.data, d3a1absent, 8);
    awayParkSimulationObserveA(f, 60500);
  }
  CHECK(countTxId(0x3A1) == 1);
  {
    const FakeTx *f = findTx(0x3A1);
    CHECK(f && f->bus == P4_BODY);
    if (f) {
      CHECK((f->data[0] & 0x80u) != 0u);       // driverPresent=1
      CHECK((f->data[3] & 0x40u) != 0u);       // driverBuckleStatus=BUCKLED
      CHECK((f->data[3] & 0x80u) != 0u);       // driverDoorStatus=CLOSED
      CHECK((f->data[4] & 0x03u) == 0u);       // driverUnbuckled=NONE
      CHECK(awayParkSimulation3a1SeedMatchPure(f->data) == 0x14u);
      CHECK(awayParkSimulation3a1PresentPagePure(f->data));
      CHECK(((f->data[6] >> 4) & 0x0F) == 0x07u);  // 模板 0x62 → 推进到 0x72
    }
  }
  // 超过 3s 后（60100+6000）仍能持续回发；计数器继续递增
  clearTx();
  {
    CanFrame f{};
    f.can_id = 0x3A1; f.can_dlc = 8; f.bus = P4_BODY;
    memcpy(f.data, d3a1absent, 8);
    awayParkSimulationObserveA(f, 66500);
  }
  CHECK(countTxId(0x3A1) == 1);
  {
    const FakeTx *f = findTx(0x3A1);
    if (f) CHECK(((f->data[6] >> 4) & 0x0F) == 0x08u);
  }
  // 原车再发 5 帧离座页 → 只回 5 帧（一帧对一帧，不周期灌帧）
  clearTx();
  for (uint32_t i = 0; i < 5; ++i) {
    CanFrame f{};
    f.can_id = 0x3A1; f.can_dlc = 8; f.bus = P4_BODY;
    memcpy(f.data, d3a1absent, 8);
    awayParkSimulationObserveA(f, 67000 + i * 500);
  }
  CHECK(countTxId(0x3A1) == 5);
  // PARTY 上来的 0x3A1 / 0x102 不注入（避免 CAN3 bus-off）
  clearTx();
  {
    CanFrame f{};
    f.can_id = 0x3A1; f.can_dlc = 8; f.bus = P4_PARTY;
    memcpy(f.data, d3a1absent, 8);
    awayParkSimulationObserveA(f, 69000);
    awayParkSimulationObserveDoor(P4_PARTY, 0x102, 8, d102open, 69000);
  }
  CHECK(g_tx.empty());

  // 4) WAIT_EXIT 里 ready 掉（开门下车实车会如此）不再关闸/不判条件失效；
  //    车门开→全关仍能进 20 秒倒计时（2026-12-18 实车开门挂 P 的关键修复）。
  resetAll();
  g_nowMs = 70000;
  CHECK(awayParkEnabledApply(true));
  startAutoInjection(70000);
  CHECK(awayParkPhase == AWAY_PARK_PHASE_WAIT_EXIT);
  CHECK(awayParkSimulationGateLocked());
  g_nowMs = 70100;
  feedDas(false, false);  // fresh 但 ready=false
  feed293CanBDefault();
  feedSlot(1);
  feedDoorsOpen();
  awayParkTick(70100);
  CHECK(awayParkPhase == AWAY_PARK_PHASE_WAIT_EXIT);
  CHECK(awayParkDoorOpenSeen);
  CHECK(awayParkConditionsLostSinceMs == 0u);
  CHECK(awayParkSimulationGateLocked());
  g_nowMs = 70200;
  feedDas(false, false);
  feed293CanBDefault();
  feedSlot(1);
  feedDoorsClosed();
  awayParkTick(70200);
  CHECK(awayParkPhase == AWAY_PARK_PHASE_WAIT_EXIT);
  g_nowMs = 70700;
  feedDas(false, false);
  feed293CanBDefault();
  feedSlot(1);
  feedDoorsClosed();
  awayParkTick(70700);
  CHECK(awayParkPhase == AWAY_PARK_PHASE_COUNTDOWN);
  CHECK(awayParkSimulationGateLocked());
  CHECK(awayParkConditionsLostSinceMs == 0u);

  // 5) 安全帧测试开着也能走自动流程（不再互相阻塞）
  resetAll();
  g_nowMs = 72000;
  CHECK(awayParkEnabledApply(true));
  CHECK(awayParkSafetyTestSet(true));
  startAutoInjection(72000);
  CHECK(awayParkPhase == AWAY_PARK_PHASE_WAIT_EXIT);
  CHECK(!awayParkSafetyTest);  // 自动流程接管后测试模式退出，DONE 才会真正停写
  CHECK(awayParkSimulationGateLocked());

}

// ── 实车抓包离线回放（2026-12-19）──────────────────────────────────────
// 直接读 capture/*.csv，把 RX 帧按时间喂给和固件同一份 extracted runtime，
// 验证：开门帧必回“关门整帧”、0x3A1 离座页必回“在座页”、0x3C2 必回 ON/ON、
// 每帧原车只回一帧（不周期灌帧）、绝不往 PARTY 发。
// ── 2026-12-26：全关后倒计时秒数可配（3~60 秒，默认 20 秒）──────────────────
static void testAwayParkCountdownConfig20261226() {
  resetAll();
  g_nowMs = 1000;
  CHECK(awayParkCountdownSec == AWAY_PARK_COUNTDOWN_DEFAULT_SEC_PURE);
  {
    const String js = awayParkStatsJson();
    CHECK(js.s.find("\"countdownSec\":20") != std::string::npos);
    CHECK(js.s.find("\"countdownMs\":20000") != std::string::npos);
    CHECK(js.s.find("\"countdownMinSec\":3") != std::string::npos);
    CHECK(js.s.find("\"countdownMaxSec\":60") != std::string::npos);
  }
  // 非法值一律 400，且不改配置、不写 NVS
  const char *bad[] = {"0", "2", "61", "255", "abc", "", "-5", "3.5", "100"};
  for (const char *b : bad) {
    server.clear();
    server.args = {{"countdownSec", b}};
    httpAwayParkUpdate();
    CHECK(server.status == 400);
    CHECK(awayParkCountdownSec == AWAY_PARK_COUNTDOWN_DEFAULT_SEC_PURE);
    CHECK(g_nvsCdSec == AWAY_PARK_COUNTDOWN_DEFAULT_SEC_PURE);
  }
  // 合法下限 3 秒：200 + 落 NVS + stats 字段同步
  server.clear();
  server.args = {{"countdownSec", "3"}};
  httpAwayParkUpdate();
  CHECK(server.status == 200);
  CHECK(awayParkCountdownSec == 3u);
  CHECK(g_nvsCdSec == 3u);
  CHECK(server.body.s.find("\"countdownSec\":3,") != std::string::npos);
  CHECK(server.body.s.find("\"countdownMs\":3000") != std::string::npos);

  // 走完整自动流程：3 秒倒计时，2999ms 仍在倒计时，3000ms 进 BEGIN
  CHECK(awayParkEnabledApply(true));
  startAutoInjection(g_nowMs);
  CHECK(awayParkPhase == AWAY_PARK_PHASE_WAIT_EXIT);
  uint32_t openAt = 0, cdStart = 0;
  openThenCloseDoorAndReachCountdown(openAt, cdStart);
  CHECK(awayParkCountdownDeadlineMs == cdStart + 3000u);
  // 倒计时进行中改秒数：本轮 deadline 不变（下次生效）
  server.clear();
  server.args = {{"countdownSec", "30"}};
  httpAwayParkUpdate();
  CHECK(server.status == 200 && awayParkCountdownSec == 30u && g_nvsCdSec == 30u);
  CHECK(awayParkCountdownDeadlineMs == cdStart + 3000u);

  g_nowMs = cdStart + 2999u;
  keepAlive(g_nowMs);
  feedDoorsClosed();
  awayParkTick(g_nowMs);
  CHECK(awayParkPhase == AWAY_PARK_PHASE_COUNTDOWN);
  g_nowMs = cdStart + 3000u;
  keepAlive(g_nowMs);
  feedDoorsClosed();
  awayParkTick(g_nowMs);
  CHECK(awayParkPhase == AWAY_PARK_PHASE_BEGIN);
  CHECK(awayParkRequest == AWAY_PARK_REQ_BEGIN_PURE);

  // 合法上限 60 秒
  resetAll();
  server.clear();
  server.args = {{"countdownSec", "60"}};
  httpAwayParkUpdate();
  CHECK(server.status == 200 && awayParkCountdownSec == 60u && g_nvsCdSec == 60u);
  CHECK(server.body.s.find("\"countdownMs\":60000") != std::string::npos);
  resetAll();
  CHECK(awayParkCountdownSec == AWAY_PARK_COUNTDOWN_DEFAULT_SEC_PURE);
}

// ── 2026-12-19：party30a 测试开关（0x30A 按上游基线“来一帧回一帧”，允许回 PARTY）──
static void testParty30aToggle() {
  resetAll();
  g_nowMs = 1000;
  // 2026-12-22：新板 CAN3 发送正常 → 默认直发 PARTY，seat30aAlt 默认关
  CHECK(awayParkAllowParty30a);
  CHECK(!awayParkSeat30aAltBus);
  CHECK(awayParkEnabledApply(true));
  CHECK(awayParkSafetyTestSet(true));
  CHECK(awayParkSimulationGateLocked());
  uint8_t stock[8] = {0x00, 0x11, 0x22, 0x33, 0x44, 0x55, 0x00, 0x00};
  stock[7] = awayParkSimulationChecksum30aPure(stock);
  CanFrame f{};
  f.can_id = 0x30A;
  f.can_dlc = 8;
  f.bus = P4_PARTY;
  memcpy(f.data, stock, 8);

  // 1) 默认（party30a 开、seat30aAlt 关）：原车 0x30A 来自 PARTY → 1:1 直接回发 PARTY 改写帧
  clearTx();
  awayParkSimulationObserveA(f, g_nowMs);
  CHECK(awayParkSimulation30aValid);
  CHECK(countTxId(0x30A) == 1);
  CHECK(countTxIdBus(0x30A, P4_PARTY) == 1);
  {
    const FakeTx *t0 = findTx(0x30A);
    CHECK(t0 != nullptr);
    if (t0) {
      CHECK(t0->bus == P4_PARTY);
      CHECK((t0->data[0] & 0x07u) == 1u);
      CHECK((t0->data[0] & 0x18u) == 0x08u);
      CHECK(t0->data[7] == awayParkSimulationChecksum30aPure(t0->data));
    }
  }
  // 原车本来“占位+带扣(0x09)”不改写也不发
  {
    uint8_t ok[8] = {0x09, 0x00, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00};
    ok[7] = awayParkSimulationChecksum30aPure(ok);
    CanFrame fo{};
    fo.can_id = 0x30A;
    fo.can_dlc = 8;
    fo.bus = P4_PARTY;
    memcpy(fo.data, ok, 8);
    clearTx();
    awayParkSimulationObserveA(fo, g_nowMs);
    CHECK(countTxId(0x30A) == 0);
  }

  // 2) HTTP 关 party30a + 开 seat30aAlt：改从 BODY + CHASSIS 各回发一帧
  server.clear();
  server.args = {{"party30a", "0"}, {"seat30aAlt", "1"}};
  httpAwayParkUpdate();
  CHECK(server.status == 200);
  CHECK(!awayParkAllowParty30a && awayParkSeat30aAltBus);
  CHECK(server.body.s.find("\"party30a\":false") != std::string::npos);
  CHECK(server.body.s.find("\"seat30aAlt\":true") != std::string::npos);
  clearTx();
  awayParkSimulationObserveA(f, g_nowMs);
  CHECK(countTxId(0x30A) == 2);
  CHECK(countTxIdBus(0x30A, P4_PARTY) == 0);
  {
    const FakeTx *b0 = findTx(0x30A, 0);
    const FakeTx *b1 = findTx(0x30A, 1);
    CHECK(b0 != nullptr && b1 != nullptr);
    if (b0 && b1) {
      CHECK(b0->bus == P4_BODY && b1->bus == P4_CHASSIS);
      CHECK((b0->data[0] & 0x07u) == 1u);
      CHECK((b0->data[7]) == awayParkSimulationChecksum30aPure(b0->data));
    }
  }

  // 3) 打开 party30a 后直发 PARTY 无附加条件（2026-12-25：白名单与 bus-off 降级都已删除）
  server.clear();
  server.args = {{"party30a", "1"}, {"seat30aAlt", "0"}};
  httpAwayParkUpdate();
  CHECK(server.status == 200 && awayParkAllowParty30a && !awayParkSeat30aAltBus);
  clearTx();
  awayParkSimulationObserveA(f, g_nowMs);
  CHECK(countTxIdBus(0x30A, P4_PARTY) == 1);
  clearTx();
  p4CanBusOffCount[P4_PARTY] = 1;  // 即便 CAN3 busOff 计数变化也不再降级/改路
  awayParkSimulationObserveA(f, g_nowMs);
  CHECK(countTxIdBus(0x30A, P4_PARTY) == 1);
  {
    const String js = awayParkStatsJson();
    CHECK(js.s.find("party30aDegraded") == std::string::npos);
  }
  p4CanBusOffCount[P4_PARTY] = 0;

  // 4) 两个都关则完全不发
  server.clear();
  server.args = {{"party30a", "0"}, {"seat30aAlt", "0"}};
  httpAwayParkUpdate();
  CHECK(server.status == 200 && !awayParkAllowParty30a && !awayParkSeat30aAltBus);
  clearTx();
  awayParkSimulationObserveA(f, g_nowMs);
  CHECK(countTxId(0x30A) == 0);

  // 5) 其它帧仍禁止往 PARTY 发：0x3A1 来自 PARTY 不回；0x102 来自 PARTY 不回
  clearTx();
  {
    uint8_t d[8] = {0, 0, 0, 0, 0x03, 0, 0x12, 0};
    uint16_t s = 0x14;
    for (int i = 0; i < 7; ++i) s += d[i];
    d[7] = (uint8_t)s;
    CanFrame g{};
    g.can_id = 0x3A1;
    g.can_dlc = 8;
    g.bus = P4_PARTY;
    memcpy(g.data, d, 8);
    awayParkSimulationObserveA(g, g_nowMs);
    CHECK(countTxId(0x3A1) == 0);
  }
  clearTx();
  {
    uint8_t d102[8] = {0x12, 0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77};
    awayParkSimulationObserveDoor(P4_PARTY, 0x102, 8, d102, g_nowMs);
    CHECK(countTxId(0x102) == 0);
  }
}

// ── 2026-12-19 深夜：还原/清理计划绝不往 PARTY 发 0x30A（party30a 开着也不发）──
// 实车：party30a 默认开后每次收尾还原都把缓存 0x30A 模板发到 PARTY → CAN3 7 次发送 7 次 bus-off。
static void testRestoreNeverSendsParty30a() {
  resetAll();
  g_nowMs = 300000;
  CHECK(awayParkEnabledApply(true));
  // 进 WAIT_EXIT 会话（restoreDone=false，可排还原）
  startAutoInjection(300000);
  CHECK(awayParkPhase == AWAY_PARK_PHASE_WAIT_EXIT);
  CHECK(!awayParkRestoreDone);
  // 打开 party30a 关掉 seat30aAlt；喂一帧来自 PARTY 的 0x30A（原车已占位 0x09，无需改写，只缓存模板）
  server.clear();
  server.args = {{"party30a", "1"}, {"seat30aAlt", "0"}};
  httpAwayParkUpdate();
  CHECK(server.status == 200 && awayParkAllowParty30a && !awayParkSeat30aAltBus);
  {
    uint8_t d[8] = {0x09, 0x00, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00};
    d[7] = awayParkSimulationChecksum30aPure(d);
    CanFrame f{};
    f.can_id = 0x30A;
    f.can_dlc = 8;
    f.bus = P4_PARTY;
    memcpy(f.data, d, 8);
    clearTx();
    awayParkSimulationObserveA(f, g_nowMs);
    CHECK(awayParkSimulation30aValid);
    CHECK(awayParkSimulation30aBus == P4_PARTY);
    CHECK(countTxId(0x30A) == 0);  // 原车已占位 → 不发
  }
  // 中止 → 排还原 → 逐条执行清理计划；0x30A 模板来自 PARTY，但还原绝不能发 PARTY
  clearTx();
  g_nowMs += 10;
  CHECK(awayParkAbort());
  CHECK(awayParkPhase == AWAY_PARK_PHASE_IDLE);
  drainCleanup();
  CHECK(countTxIdBus(0x30A, P4_PARTY) == 0);
  CHECK(countTxId(0x30A) == 0);  // 来源是 PARTY 的 0x30A 模板直接不还原（只还原 BODY/CHASSIS）
  // 关掉 party30a/seat30aAlt 恢复默认设置，避免影响后续用例
  server.clear();
  server.args = {{"party30a", "0"}, {"seat30aAlt", "1"}};
  httpAwayParkUpdate();
  CHECK(server.status == 200);
  awayParkEnabledApply(false);
}

// ── 2026-12-19：BEGIN/PARKING 阶段不再因 waitBrake / 车门帧抖动取消安全帧注入 ──
// 实车现象：下车后 20s 到点 → 车机进入“等待确认”(waitBrake=1, 大方向盘提示) → 旧逻辑 250ms 内
// 判条件失效停写+还原，把刚起的泊车流程掐断；改为保持注入直到 parked(DONE) 才停并还原。
static void testBeginKeepsInjectionUntilParked() {
  resetAll();
  g_nowMs = 100000;
  CHECK(awayParkEnabledApply(true));
  primeReady(100000);
  feedDoorsClosed();
  feedSlot(1);
  CHECK(awayParkBegin());
  CHECK(awayParkPhase == AWAY_PARK_PHASE_BEGIN);
  CHECK(awayParkSimulationGateLocked());
  clearTx();
  g_nowMs += 100;
  feedDas(false, false, true);  // waitBrake=1, ready=0
  feed293CanBDefault();
  feedDoorsOpen();              // 原始车门帧也变打开
  feedSlot(1);
  awayParkTick(g_nowMs);
  CHECK(awayParkPhase == AWAY_PARK_PHASE_BEGIN);
  CHECK(awayParkSimulationGateLocked());           // 注入保持开启
  CHECK(awayParkRestoreState == AP_RESTORE_NONE);  // 没有触发还原
  CHECK(countTxId(0x102) >= 1);                    // 车门帧仍被改写回发
  for (int i = 0; i < 6; ++i) {                    // 1.5s 后转 PARKING，注入继续
    g_nowMs += 300;
    feedDas(false, false, true);
    feed293CanBDefault();
    feedSlot(1);
    feedDoorsOpen();
    awayParkTick(g_nowMs);
  }
  CHECK(awayParkWaitBrake);
  CHECK(awayParkPhase == AWAY_PARK_PHASE_PARKING);
  CHECK(awayParkSimulationGateLocked());
  clearTx();
  g_nowMs += 100;
  feedDas(true, true, false);  // 车辆回报 parked
  feed293CanBDefault();
  awayParkTick(g_nowMs);
  CHECK(awayParkPhase == AWAY_PARK_PHASE_DONE);
  CHECK(!awayParkSimulationGateLocked());  // 进入 parked 才停注入
  drainCleanup();
  CHECK(awayParkRestoreState != AP_RESTORE_PENDING);
  // 硬失败仍然止损：120s 超时在 waitBrake/车门打开状态下也会自动复位
  resetAll();
  g_nowMs = 200000;
  CHECK(awayParkEnabledApply(true));
  primeReady(200000);
  feedDoorsClosed();
  feedSlot(1);
  CHECK(awayParkBegin());
  CHECK(awayParkPhase == AWAY_PARK_PHASE_BEGIN);
  g_nowMs = 200000 + AWAY_PARK_RUN_TIMEOUT_MS_PURE + 100;
  feedDas(false, false, true);
  feed293CanBDefault();
  awayParkTick(g_nowMs);
  CHECK(awayParkPhase == AWAY_PARK_PHASE_IDLE);
  CHECK(awayParkLastReason == 5u);
  CHECK(!awayParkSimulationGateLocked());
  CHECK(awayParkEnabled);                // 失败自动复位保留总开关授权
  CHECK(awayParkNeedRearm);
  CHECK(!awayParkAutoDisablePersistPending);
  drainCleanup();
}

// ── 2026-12-25：所有自动复位（自动 P 档 + 失败复位）都保留总开关授权；只有手动关开关才关授权 ──
static void testAutoParkResetKeepsAuthorization20261225() {
  resetAll();
  g_nowMs = 400000;
  CHECK(awayParkEnabledApply(true));
  primeReady(400000);
  feedDoorsClosed();
  feedSlot(1);
  CHECK(awayParkBegin());
  CHECK(awayParkPhase == AWAY_PARK_PHASE_BEGIN);
  CHECK(awayParkSimulationGateLocked());
  g_nowMs += 400;
  feedDas(false, false, true);
  feed293CanBDefault();
  feedSlot(1);
  awayParkTick(g_nowMs);
  CHECK(awayParkPhase == AWAY_PARK_PHASE_BEGIN);
  // 车辆自动挂 P（0x118/0x186 新鲜 P 档）→ 自动 P 档复位：清状态 + 停注入 + 还原
  g_stubGearFresh = true;
  g_stubGearRaw = TESLA_GEAR_P;
  const uint32_t apResetBefore = awayParkAutoParkResetCount;
  g_nowMs += 100;
  feedDas(false, false, true);
  feed293CanBDefault();
  feedSlot(1);
  awayParkTick(g_nowMs);
  CHECK(awayParkPhase == AWAY_PARK_PHASE_IDLE);
  CHECK(awayParkLastReason == AWAY_PARK_REASON_AUTO_P);
  CHECK(awayParkAutoParkResetCount == apResetBefore + 1u);
  CHECK(awayParkEnabled);                     // 授权保留（不再自动关）
  CHECK(awayParkSimulationEnabled);
  CHECK(!awayParkAutoDisablePersistPending);  // 不落盘 apEnabled=false
  CHECK(!awayParkSimulationGateLocked());     // 注入已停
  g_stubGearFresh = false;
  g_stubGearRaw = TESLA_GEAR_INVALID;
  drainCleanup();
  // 授权保留后可再次自动触发下一轮（车辆重新就绪 + 选好车位）
  g_nowMs += 1000;
  feedDas(true, false);
  feed293CanBDefault();
  feedSlot(1);
  awayParkTick(g_nowMs);
  CHECK(awayParkPhase == AWAY_PARK_PHASE_WAIT_EXIT);
  // 失败复位（120 秒超时）同样保留授权（不再自动关、不落盘 apEnabled=false）
  resetAll();
  g_nowMs = 410000;
  CHECK(awayParkEnabledApply(true));
  primeReady(410000);
  feedDoorsClosed();
  feedSlot(1);
  CHECK(awayParkBegin());
  g_nowMs = 410000 + AWAY_PARK_RUN_TIMEOUT_MS_PURE + 100;
  feedDas(false, false, true);
  feed293CanBDefault();
  awayParkTick(g_nowMs);
  CHECK(awayParkPhase == AWAY_PARK_PHASE_IDLE);
  CHECK(awayParkLastReason == 5u);
  CHECK(awayParkEnabled);                     // 授权保留
  CHECK(awayParkSimulationEnabled);
  CHECK(awayParkNeedRearm);                   // 等待重新确认/条件释放
  CHECK(!awayParkAutoDisablePersistPending);  // 不落盘 apEnabled=false
  CHECK(!awayParkSimulationGateLocked());     // 注入已停
  drainCleanup();
  // 只有手动关总开关才会关闭授权
  CHECK(awayParkEnabledApply(false));
  CHECK(!awayParkEnabled);
  CHECK(!awayParkSimulationEnabled);
}

// ── 2026-12-19：0x293 重发节拍收敛（1:1 由原车帧触发 + 断流 1s 兜底；B 路新鲜时 A 路副本不回）──
static void test293ResendAndRoutePace() {
  resetAll();
  g_nowMs = 300000;
  CHECK(awayParkEnabledApply(true));
  primeReady(300000);
  feedDoorsClosed();
  feedSlot(1);
  CHECK(awayParkBegin());
  CHECK(awayParkPhase == AWAY_PARK_PHASE_BEGIN);
  clearTx();
  g_nowMs = 300010;
  feed293CanBDefault();  // 原车 0x293(CHASSIS)→ 1:1 回一帧
  CHECK(countTxId(0x293) == 1);
  // B 路新鲜时，BODY(A) 的转发副本不再重复回 0x293
  clearTx();
  {
    uint8_t d[8] = {0x01, 0x02, 0x03, 0x00, 0x05, 0x06, 0x00, 0x00};
    d[7] = teslaAdditiveChecksumPure(0x293, d);
    CanFrame f{};
    f.can_id = 0x293;
    f.can_dlc = 8;
    f.bus = P4_BODY;
    memcpy(f.data, d, 8);
    awayParkObserve293CanA(f);
  }
  CHECK(countTxId(0x293) == 0);
  // 原车 0x293 断流后不再按 100ms 刷屏：距上次发送 <1s 不补发，满 1s 才补一帧
  clearTx();
  for (int i = 0; i < 9; ++i) {
    g_nowMs += 100;
    feedDas(true, false);
    awayParkTick(g_nowMs);
  }
  CHECK(countTxId(0x293) == 0);
  g_nowMs += 100;  // 距上次成功发送满 1000ms（原车 stock 仍新鲜）
  feedDas(true, false);
  awayParkTick(g_nowMs);
  CHECK(countTxId(0x293) == 1);
  CHECK(awayParkEnabledApply(false));
  drainCleanup();
}

// ── 2026-12-19：0x30A / 0x39B 观察日志（GET /api/away-park/seatlog）──
static void testSeatLog() {
  resetAll();
  g_nowMs = 400000;
  AwayParkSeatLogEntry buf[AWAY_PARK_SEATLOG_CAP];
  // 0x30A RX：占位 0 (byte0=0x08) 记一条 kind1；2s 内相同 payload 不重复；变 0x09 再记一条
  uint8_t d08[8] = {0x08, 0x00, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00};
  d08[7] = awayParkSimulationChecksum30aPure(d08);
  CanFrame f{};
  f.can_id = 0x30A;
  f.can_dlc = 8;
  f.bus = P4_PARTY;
  memcpy(f.data, d08, 8);
  awayParkSimulationObserveA(f, g_nowMs);
  uint16_t n = awayParkSeatLogRead(buf, AWAY_PARK_SEATLOG_CAP);
  CHECK(n == 1);
  CHECK(buf[0].kind == 1 && buf[0].bus == P4_PARTY && (buf[0].data[0] & 0x07u) == 0u);
  g_nowMs += 100;
  awayParkSimulationObserveA(f, g_nowMs);
  CHECK(awayParkSeatLogRead(buf, AWAY_PARK_SEATLOG_CAP) == n);
  g_nowMs += 100;
  {
    uint8_t d09[8] = {0x09, 0x00, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00};
    d09[7] = awayParkSimulationChecksum30aPure(d09);
    f.data[0] = 0x09;
    f.data[7] = d09[7];
    awayParkSimulationObserveA(f, g_nowMs);
  }
  n = awayParkSeatLogRead(buf, AWAY_PARK_SEATLOG_CAP);
  CHECK(n == 2);
  CHECK(buf[n - 1].kind == 1 && (buf[n - 1].data[0] & 0x07u) == 1u);
  // 心跳：5s 没变化 → 再记一条（确认占位保持）
  g_nowMs += 4999;
  awayParkSimulationObserveA(f, g_nowMs);
  CHECK(awayParkSeatLogRead(buf, AWAY_PARK_SEATLOG_CAP) == 2);
  g_nowMs += 2;
  awayParkSimulationObserveA(f, g_nowMs);
  n = awayParkSeatLogRead(buf, AWAY_PARK_SEATLOG_CAP);
  CHECK(n == 3);
  // DAS(0x39B) RX：waitBrake=0 → kind4 bus=2；waitBrake=1 → 再一条
  g_nowMs += 100;
  {
    uint8_t d[8] = {0x01, 0x06, 0xDF, 0xE0, 0xB0, 0x48, 0x11, 0x6D};
    awayParkObserveDas399(d, 8, 2u);
    uint16_t k = awayParkSeatLogRead(buf, AWAY_PARK_SEATLOG_CAP);
    CHECK(buf[k - 1].kind == 4 && buf[k - 1].bus == 2u && buf[k - 1].data[3] == 0xE0u);
    d[3] = 0xE4;  // waitBrake bit26=1
    g_nowMs += 100;
    awayParkObserveDas399(d, 8, 2u);
    k = awayParkSeatLogRead(buf, AWAY_PARK_SEATLOG_CAP);
    CHECK(buf[k - 1].kind == 4 && buf[k - 1].bus == 2u && buf[k - 1].data[3] == 0xE4u);
  }
  // 2026-12-19 深夜：不同 DAS 来源互不干扰（原来 3 个来源共用一份比较缓冲，来源交替刷新就每条都记、几秒刷满整环）
  {
    uint8_t dSame[8] = {0x01, 0x06, 0xDF, 0xE0, 0xB0, 0x48, 0x11, 0x6D};
    g_nowMs += 100;
    const uint16_t k0 = awayParkSeatLogRead(buf, AWAY_PARK_SEATLOG_CAP);
    awayParkObserveDas399(dSame, 8, 1u);  // 来源 1（0x399 Party/A）
    uint16_t k1 = awayParkSeatLogRead(buf, AWAY_PARK_SEATLOG_CAP);
    CHECK(k1 == k0 + 1);
    g_nowMs += 100;
    awayParkObserveDas399(dSame, 8, 1u);  // 同来源同值 100ms 后 → 不重复记
    k1 = awayParkSeatLogRead(buf, AWAY_PARK_SEATLOG_CAP);
    CHECK(k1 == k0 + 1);
    g_nowMs += 100;
    awayParkObserveDas399(dSame, 8, 3u);  // 来源 3（0x399 Chassis/B）值变化 → 只记这一条
    k1 = awayParkSeatLogRead(buf, AWAY_PARK_SEATLOG_CAP);
    CHECK(k1 == k0 + 2);
    g_nowMs += 100;
    awayParkObserveDas399(dSame, 8, 1u);  // 来源 1 同值 → 仍不重复记
    k1 = awayParkSeatLogRead(buf, AWAY_PARK_SEATLOG_CAP);
    CHECK(k1 == k0 + 2);
  }
  // 0x30A TX 记录：安全帧测试下原车 0x08 → 显式关 party30a、开 seat30aAlt 改路回发 BODY+CHASSIS → 两条 kind2
  // （2026-12-22：新板默认直发 PARTY，这里显式切到改路模式继续验证双路 TX 日志）
  g_nowMs += 100;
  server.clear();
  server.args = {{"party30a", "0"}, {"seat30aAlt", "1"}};
  httpAwayParkUpdate();
  CHECK(server.status == 200 && !awayParkAllowParty30a && awayParkSeat30aAltBus);
  CHECK(awayParkSafetyTestSet(true));
  f.data[0] = 0x08;
  f.data[7] = awayParkSimulationChecksum30aPure(f.data);
  clearTx();
  awayParkSimulationObserveA(f, g_nowMs);
  CHECK(countTxId(0x30A) == 2);
  {
    uint16_t k = awayParkSeatLogRead(buf, AWAY_PARK_SEATLOG_CAP);
    CHECK(buf[k - 1].kind == 2 && buf[k - 1].bus == P4_CHASSIS && (buf[k - 1].data[0] & 0x07u) == 1u);
    CHECK(buf[k - 2].kind == 2 && buf[k - 2].bus == P4_BODY && (buf[k - 2].data[0] & 0x07u) == 1u);
  }
  // 2026-12-19 深夜：TX 日志限流——原车仍 0x08、100ms 后再次改写发出 2 帧，但前 6 字节没变 → 不重复记
  {
    const uint16_t k0 = awayParkSeatLogRead(buf, AWAY_PARK_SEATLOG_CAP);
    g_nowMs += 100;
    clearTx();
    awayParkSimulationObserveA(f, g_nowMs);
    CHECK(countTxId(0x30A) == 2);
    CHECK(awayParkSeatLogRead(buf, AWAY_PARK_SEATLOG_CAP) == k0);
    // 5s 心跳：到期后 RX 心跳 1 条 + TX 两路各 1 条
    g_nowMs += 5001;
    clearTx();
    awayParkSimulationObserveA(f, g_nowMs);
    CHECK(countTxId(0x30A) == 2);
    const uint16_t k1 = awayParkSeatLogRead(buf, AWAY_PARK_SEATLOG_CAP);
    CHECK(k1 == (uint16_t)(k0 + 3));
    CHECK(buf[k1 - 1].kind == 2 && buf[k1 - 1].bus == P4_CHASSIS);
    CHECK(buf[k1 - 2].kind == 2 && buf[k1 - 2].bus == P4_BODY);
    CHECK(buf[k1 - 3].kind == 1);
  }
  CHECK(awayParkSafetyTestSet(false));
  server.clear();
  httpAwayParkSeatLog();
  CHECK(server.status == 200);
  CHECK(server.body.s.find("\"ok\":true") != std::string::npos);
  CHECK(server.body.s.find("\"entries\":[") != std::string::npos);
  CHECK(server.body.s.find("\"k\":2") != std::string::npos);
}

// ── 2026-12-19 深夜：brakeBypass 实验（waitBrake 时伪造“司机踩下刹车”）──
static void testBrakeBypass() {
  resetAll();
  g_nowMs = 500000;
  CHECK(!awayParkBrakeBypass);
  CHECK(awayParkEnabledApply(true));
  // 未开 brakeBypass：喂 0x145 不改写
  uint8_t f145[8] = {0, 0x4C, 0x00, 0xAF, 0xA4, 0x00, 0x6C, 0x05};
  f145[0] = (uint8_t)(0x01 + 0x45 + f145[1] + f145[2] + f145[3] + f145[4] + f145[5] + f145[6] + f145[7]);
  clearTx();
  awayParkBrakeObserve(P4_CHASSIS, 0x145, 8, f145, g_nowMs);
  CHECK(countTxId(0x145) == 0);
  // 打开 brakeBypass；不在 BEGIN/PARKING/waitBrake 时不发
  CHECK(awayParkBrakeBypassSet(true));
  CHECK(awayParkBrakeBypass);
  clearTx();
  awayParkBrakeObserve(P4_CHASSIS, 0x145, 8, f145, g_nowMs);
  CHECK(countTxId(0x145) == 0);
  // BEGIN + waitBrake=1：2 秒脉冲内改写 0x145/0x39D → driverBrakeApply=2、校验重算
  awayParkPhase = AWAY_PARK_PHASE_BEGIN;
  awayParkWaitBrake = true;
  clearTx();
  awayParkBrakeObserve(P4_CHASSIS, 0x145, 8, f145, g_nowMs);
  CHECK(countTxId(0x145) == 1);
  {
    const FakeTx *t = findTx(0x145);
    CHECK(t != nullptr);
    if (t) {
      uint8_t d[8] = {};
      memcpy(d, t->data, 8);
      CHECK(d[0] == (uint8_t)(0x01 + 0x45 + d[1] + d[2] + d[3] + d[4] + d[5] + d[6] + d[7]));
      CHECK((uint8_t)((d[3] >> 5) & 3u) == 2u);
      CHECK(d[3] == (uint8_t)((f145[3] & ~0x60u) | 0x40u | 0x80u));
    }
  }
  uint8_t f39d[5] = {0, 0x68, 0x2D, 0x3B, 0x00};
  f39d[0] = (uint8_t)(0x03 + 0x9D + f39d[1] + f39d[2] + f39d[3] + f39d[4]);
  clearTx();
  awayParkBrakeObserve(P4_CHASSIS, 0x39D, 5, f39d, g_nowMs);
  CHECK(countTxId(0x39D) == 1);
  {
    const FakeTx *t = findTx(0x39D);
    CHECK(t != nullptr);
    if (t) {
      uint8_t d[5] = {};
      memcpy(d, t->data, 5);
      CHECK((d[2] & 3u) == 2u);
      CHECK(d[0] == (uint8_t)(0x03 + 0x9D + d[1] + d[2] + d[3] + d[4]));
    }
  }
  // 2026-12-20 凌晨：由 2 秒脉冲改为“按住不放” —— waitBrake 仍为 1 时 +2001ms 继续发
  g_nowMs += 2001;
  clearTx();
  awayParkBrakeObserve(P4_CHASSIS, 0x145, 8, f145, g_nowMs);
  CHECK(countTxId(0x145) == 1);
  // waitBrake 回 0 → 立刻停（恢复真实“未踩刹车”），再变 1 继续发
  awayParkWaitBrake = false;
  clearTx();
  awayParkBrakeObserve(P4_CHASSIS, 0x145, 8, f145, g_nowMs);
  CHECK(countTxId(0x145) == 0);
  awayParkWaitBrake = true;
  clearTx();
  awayParkBrakeObserve(P4_CHASSIS, 0x145, 8, f145, g_nowMs);
  CHECK(countTxId(0x145) == 1);
  // PARTY 永不发（即使调用）
  clearTx();
  awayParkBrakeObserve(P4_PARTY, 0x145, 8, f145, g_nowMs);
  CHECK(countTxId(0x145) == 0);
  // 关掉恢复默认
  CHECK(awayParkBrakeBypassSet(false));
  CHECK(!awayParkBrakeBypass);
  awayParkWaitBrake = false;
  awayParkPhase = AWAY_PARK_PHASE_IDLE;
  // HTTP 开关
  server.clear();
  server.args = {{"brakeBypass", "1"}};
  httpAwayParkUpdate();
  CHECK(server.status == 200 && awayParkBrakeBypass);
  CHECK(server.body.s.find("\"brakeBypass\":true") != std::string::npos);
  server.clear();
  server.args = {{"brakeBypass", "0"}};
  httpAwayParkUpdate();
  CHECK(server.status == 200 && !awayParkBrakeBypass);
  awayParkEnabledApply(false);
}

struct ReplayRow {
  int seg;
  long long t;
  int bus;
  uint16_t id;
  uint8_t dlc;
  uint8_t data[8];
};

static std::vector<std::string> replaySplitCsv(const std::string &line) {
  std::vector<std::string> out;
  std::string cur;
  bool inQuote = false;
  for (size_t i = 0; i < line.size(); ++i) {
    const char c = line[i];
    if (inQuote) {
      if (c == '"') {
        if (i + 1 < line.size() && line[i + 1] == '"') { cur.push_back('"'); ++i; }
        else inQuote = false;
      } else cur.push_back(c);
    } else if (c == '"') {
      inQuote = true;
    } else if (c == ',') {
      out.push_back(cur); cur.clear();
    } else if (c != '\r') {
      cur.push_back(c);
    }
  }
  out.push_back(cur);
  return out;
}

static bool replayParseHexBytes(const std::string &raw, uint8_t *out, int &n) {
  n = 0;
  std::string cur;
  for (size_t i = 0; i <= raw.size(); ++i) {
    const char c = (i < raw.size()) ? raw[i] : ' ';
    const bool hex = (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
    if (hex) {
      cur.push_back(c);
    } else if (!cur.empty()) {
      if (cur.size() > 2 || n >= 8) return false;
      out[n++] = (uint8_t)strtoul(cur.c_str(), nullptr, 16);
      cur.clear();
    }
  }
  return n > 0;
}

static bool replayLoadCsv(const char *path, std::map<int, std::vector<ReplayRow>> &segments) {
  std::ifstream in(path);
  if (!in) return false;
  std::string line;
  bool first = true;
  while (std::getline(in, line)) {
    if (line.empty() || line[0] == '#') continue;
    if (first) { first = false; if (line.find("segment_id") == 0) continue; }
    const auto cols = replaySplitCsv(line);
    if (cols.size() < 15) continue;
    if (cols[10] != "RX") continue;
    const std::string &busName = cols[9];
    int bus = -1;
    if (busName == "BODY") bus = P4_BODY;
    else if (busName == "CHASSIS") bus = P4_CHASSIS;
    else if (busName == "PARTY") bus = P4_PARTY;
    if (bus < 0) continue;
    const std::string &idText = cols[12];
    if (idText.size() < 3 || idText[0] != '0' || (idText[1] != 'x' && idText[1] != 'X')) continue;
    const unsigned long idv = strtoul(idText.c_str(), nullptr, 16);
    if (idv == 0 || idv > 0x7FF) continue;
    ReplayRow r{};
    r.seg = atoi(cols[0].c_str());
    r.t = atoll(cols[4].c_str());
    r.bus = bus;
    r.id = (uint16_t)idv;
    r.dlc = (uint8_t)atoi(cols[13].c_str());
    int n = 0;
    if (!replayParseHexBytes(cols[14], r.data, n) || n != (int)r.dlc || r.dlc > 8) continue;
    segments[r.seg].push_back(r);
  }
  return true;
}

static void replayFeedRow(const ReplayRow &r, uint32_t now) {
  if (r.id == 0x102u || r.id == 0x2E1u) {
    awayParkSimulationObserveDoor((uint8_t)r.bus, r.id, r.dlc, r.data, now);
  } else if (r.id == 0x3C2u) {
    awayParkStockObserve3c2((uint8_t)r.bus, r.id, r.dlc, r.data, now);
  } else if (r.id == 0x3A1u) {
    if (r.bus == P4_CHASSIS) {
      twai_message_t f{}; f.identifier = r.id; f.data_length_code = r.dlc;
      memcpy(f.data, r.data, 8);
      awayParkSimulationObserveB(f, now);
    } else {
      CanFrame f{}; f.can_id = r.id; f.can_dlc = r.dlc; f.bus = (uint8_t)r.bus;
      memcpy(f.data, r.data, 8);
      awayParkSimulationObserveA(f, now);
    }
  } else if (r.id == 0x30Au) {
    CanFrame f{}; f.can_id = r.id; f.can_dlc = r.dlc; f.bus = (uint8_t)r.bus;
    memcpy(f.data, r.data, 8);
    awayParkSimulationObserveA(f, now);
  } else if (r.id == 0x293u) {
    if (r.bus == P4_BODY) {
      CanFrame f{}; f.can_id = r.id; f.can_dlc = r.dlc; f.bus = (uint8_t)r.bus;
      memcpy(f.data, r.data, 8);
      awayParkObserve293CanA(f);
    } else if (r.bus == P4_CHASSIS) {
      twai_message_t f{}; f.identifier = r.id; f.data_length_code = r.dlc;
      memcpy(f.data, r.data, 8);
      if (r.dlc >= 8) awayParkObserve293CanB(f);
    }
  } else if (r.id == 0x399u || r.id == 0x39Bu) {
    if (r.dlc >= 4) awayParkObserveDas399(r.data, r.dlc, 0u);
  } else if (r.id == 0x24Eu) {
    awayParkObserveSlot24E((uint8_t)(r.bus + 1), r.id, r.data, r.dlc, now);
  }
}

struct ReplayStats {
  int open102 = 0, spoof102 = 0;
  int open2e1 = 0, spoof2e1 = 0;
  int c3c2 = 0, spoof3c2 = 0;
  int absent3a1 = 0, spoof3a1 = 0, presentChanged3a1 = 0, spoofPresent3a1 = 0;
  int rows = 0, tx = 0, partyTx = 0, extraTx = 0, badPayload = 0;
};

static void replayRunScenario(const std::vector<ReplayRow> &rowsIn, bool safetyGate,
                              const char *label) {
  ReplayStats st{};
  std::vector<ReplayRow> rows = rowsIn;
  std::stable_sort(rows.begin(), rows.end(), [](const ReplayRow &a, const ReplayRow &b) {
    if (a.t != b.t) return a.t < b.t;
    if (a.bus != b.bus) return a.bus < b.bus;
    return a.id < b.id;
  });
  resetAll();
  if (safetyGate) {
    awayParkSafetyTestSet(true);
    awayParkInjectKickPending = false;
  } else {
    awayParkEnabled = true;
    awayParkSimulationEnabled = true;
    awayParkEnabledAtMs = 1000u;
    awayParkPhase = AWAY_PARK_PHASE_WAIT_EXIT;
    awayParkPhaseMs = 1000u;
    awayParkRestoreDone = false;
    awayParkManualSlot = true;
    awayParkSessionStartMs = 1000u;
    awayParkSessionSlot = 0xFFu;
  }
  awayParkSimulationRetryClear();
  g_nowMs = 1000;
  clearTx();
  long long minT = rows.empty() ? 0 : rows.front().t;
  for (const auto &r : rows) if (r.t < minT) minT = r.t;
  bool seenClosed102[P4_CAN_COUNT] = {};
  bool seenPresent3a1[P4_CAN_COUNT] = {};
  for (const auto &r : rows) {
    const uint32_t now = 500000u + (uint32_t)(r.t - minT);
    g_nowMs = now;
    const size_t before = g_tx.size();
    replayFeedRow(r, now);
    const size_t after = g_tx.size();
    st.rows++;
    st.tx += (int)(after - before);
    int expected = 0;
    int matched = 0;
    auto countOut = [&](uint16_t id, int bus) {
      int c = 0;
      for (size_t i = before; i < after; ++i)
        if (g_tx[i].id == id && g_tx[i].bus == bus) ++c;
      return c;
    };
    for (size_t i = before; i < after; ++i) {
      if (!awayParkSimulationTxBusAllowed(g_tx[i].bus)) st.partyTx++;
    }
    if (r.id == 0x102u) {
      const bool closed = awayParkDoor102ClosedPure(r.data, 8u);
      if (!closed && r.bus != P4_PARTY) {
        st.open102++;
        const int c = countOut(0x102u, r.bus);
        st.spoof102 += c;
        expected = 1;
        matched = c;
        for (size_t i = before; i < after; ++i) {
          if (g_tx[i].id == 0x102u && g_tx[i].bus == r.bus &&
              !awayParkDoor102LatchClosedPure(g_tx[i].data, 8u)) st.badPayload++;
        }
      } else if (closed) {
        seenClosed102[r.bus] = true;
        expected = 0;
        matched = (int)(after - before);
      }
    } else if (r.id == 0x2E1u) {
      if (r.bus != P4_PARTY && awayParkDoor2e1Mux0Pure(r.data, r.dlc)) {
        if (!awayParkDoor2e1ClosedPure(r.data, r.dlc)) {
          st.open2e1++;
          const int c = countOut(0x2E1u, r.bus);
          st.spoof2e1 += c;
          expected = 1;
          matched = c;
          for (size_t i = before; i < after; ++i) {
            if (g_tx[i].id == 0x2E1u && (g_tx[i].data[6] & 0x06u) != 0u) st.badPayload++;
          }
        } else {
          expected = 0; matched = (int)(after - before);
        }
      } else {
        expected = 0; matched = (int)(after - before);
      }
    } else if (r.id == 0x3C2u) {
      uint8_t mod[8]; memcpy(mod, r.data, 8);
      const bool mux0 = (r.data[0] & 0x03u) == 0u;
      const bool changed = mux0 && awayParkSimulationApply3c2Pure(mod, 8u, 7u) &&
                           memcmp(mod, r.data, 8) != 0;
      if (changed && r.bus != P4_PARTY) {
        st.c3c2++;
        const int c = countOut(0x3C2u, r.bus);
        st.spoof3c2 += c;
        expected = 1; matched = c;
        for (size_t i = before; i < after; ++i) {
          if (g_tx[i].id == 0x3C2u && (g_tx[i].data[6] & 0x0Fu) != 0x0Au) st.badPayload++;
        }
      } else {
        expected = 0; matched = (int)(after - before);
      }
    } else if (r.id == 0x3A1u) {
      const uint8_t seed = awayParkSimulation3a1SeedMatchPure(r.data);
      if (seed != 0xFFu && r.bus != P4_PARTY) {
        if (awayParkSimulation3a1PresentPagePure(r.data)) {
          seenPresent3a1[r.bus] = true;
          uint8_t probe[8]; memcpy(probe, r.data, 8);
          const bool changed = awayParkSimulationApply3a1Pure(probe, 8u, 7u, false) &&
                               memcmp(probe, r.data, 8) != 0;
          if (changed) {
            st.presentChanged3a1++;
            const int c = countOut(0x3A1u, r.bus);
            st.spoofPresent3a1 += c;
            expected = 1; matched = c;
          } else {
            expected = 0; matched = (int)(after - before);
          }
        } else if (seenPresent3a1[r.bus]) {
          st.absent3a1++;
          const int c = countOut(0x3A1u, r.bus);
          st.spoof3a1 += c;
          expected = 1; matched = c;
        } else {
          expected = 0; matched = (int)(after - before);
        }
        for (size_t i = before; i < after; ++i) {
          if (g_tx[i].id != 0x3A1u) continue;
          const uint8_t *d = g_tx[i].data;
          if ((d[0] & 0x80u) == 0u || (d[3] & 0x40u) == 0u || (d[3] & 0x80u) == 0u ||
              (d[4] & 0x03u) != 0u || awayParkSimulation3a1SeedMatchPure(d) != 0x14u ||
              !awayParkSimulation3a1PresentPagePure(d)) st.badPayload++;
        }
      } else {
        expected = 0; matched = (int)(after - before);
      }
    } else {
      expected = 0; matched = (int)(after - before);
    }
    if (matched != expected) st.extraTx++;
  }
  const int total = st.rows;
  CHECK(total > 0);
  CHECK(st.partyTx == 0);
  CHECK(st.extraTx == 0);
  CHECK(st.badPayload == 0);
  CHECK(st.spoof102 == st.open102);
  CHECK(st.spoof2e1 == st.open2e1);
  CHECK(st.spoof3c2 == st.c3c2);
  CHECK(st.spoof3a1 == st.absent3a1);
  CHECK(st.spoofPresent3a1 == st.presentChanged3a1);
  std::printf("replay[%s]: rows=%d tx=%d open102=%d/%d open2e1=%d/%d c3c2=%d/%d absent3a1=%d/%d present3a1=%d/%d partyTx=%d extraTx=%d badPayload=%d\n",
              label, st.rows, st.tx, st.spoof102, st.open102, st.spoof2e1, st.open2e1,
              st.spoof3c2, st.c3c2, st.spoof3a1, st.absent3a1,
              st.spoofPresent3a1, st.presentChanged3a1, st.partyTx, st.extraTx, st.badPayload);
}

// ── 2026-12-22：车型自动识别 —— 用真实抓包按「物理总线」回放验证分类 ──
// 这里刻意用 physical_bus（CAN 1/2/3）而不是抓包里标注的 bus_role：
// 识别器必须自己从流量里认出每条线是什么角色。
static int replayDetectPhysicalBus(const char *path, VehicleDetectAccum &accum) {
  std::ifstream in(path);
  if (!in) return 0;
  std::string line;
  bool first = true;
  int fed = 0;
  while (std::getline(in, line)) {
    if (line.empty() || line[0] == '#') continue;
    if (first) { first = false; if (line.find("segment_id") == 0) continue; }
    const auto cols = replaySplitCsv(line);
    if (cols.size() < 15) continue;
    if (cols[10] != "RX") continue;
    int bus = -1;
    if (cols[8] == "CAN 1") bus = 0;
    else if (cols[8] == "CAN 2") bus = 1;
    else if (cols[8] == "CAN 3") bus = 2;
    if (bus < 0) continue;
    const std::string &idText = cols[12];
    if (idText.size() < 3 || idText[0] != '0' || (idText[1] != 'x' && idText[1] != 'X')) continue;
    const unsigned long idv = strtoul(idText.c_str(), nullptr, 16);
    if (idv == 0 || idv > 0x7FF) continue;
    vehicleDetectAccumObserve(accum, (uint8_t)bus, (uint16_t)idv);
    fed++;
  }
  return fed;
}

static void testVehicleDetectReplay(const char *path) {
  VehicleDetectAccum accum{};
  const int fed = replayDetectPhysicalBus(path, accum);
  CHECK(fed > 0);
  VehicleDetectScores scores{};
  vehicleDetectAccumScores(accum, scores);
  const VehicleDetectVerdict v = vehicleDetectClassifyPure(scores);
  CHECK(v.role[0] == VEHICLE_DETECT_ROLE_BODY);
  CHECK(v.role[1] == VEHICLE_DETECT_ROLE_CHASSIS);
  CHECK(v.role[2] == VEHICLE_DETECT_ROLE_PARTY);
  CHECK(v.generation == VEHICLE_DETECT_GENERATION_LEGACY);
  CHECK(v.cls == VEHICLE_DETECT_CLASS_STANDARD_LEGACY);
  CHECK(v.wiringStandard == 1);
  CHECK(v.profile == 3);
  CHECK(v.turn == 1);
  CHECK(v.determined == 1);
  CHECK(vehicleDetectAutoEligiblePure(v, accum.totalFrames));
  std::printf("vehicle detect replay %s: frames=%d body=%d/%d/%d chassis=%d/%d/%d "
              "party=%d/%d/%d legacy=%d v13=%d -> %s conf=%d\n",
              path, (int)accum.totalFrames,
              scores.body[0], scores.body[1], scores.body[2],
              scores.chassis[0], scores.chassis[1], scores.chassis[2],
              scores.party[0], scores.party[1], scores.party[2],
              scores.legacy, scores.v13, vehicleDetectClassName(v.cls), v.confidence);
}

static int runReplayFile(const char *path) {
  std::map<int, std::vector<ReplayRow>> segments;
  if (!replayLoadCsv(path, segments) || segments.empty()) {
    std::printf("replay: cannot load %s\n", path);
    return 1;
  }
  for (const auto &kv : segments) {
    const std::string base = std::string(path) + " seg" + std::to_string(kv.first);
    replayRunScenario(kv.second, true, (base + " safetyTest").c_str());
    replayRunScenario(kv.second, false, (base + " autoWaitExit").c_str());
  }
  testVehicleDetectReplay(path);
  std::printf("replay total: checks=%d failures=%d\n", g_checks, g_failures);
  return g_failures == 0 ? 0 : 1;
}

int main(int argc, char **argv) {
  if (argc >= 3 && strcmp(argv[1], "--replay") == 0) {
    return runReplayFile(argv[2]);
  }
  testSafetyBoundaries();
  testDoneRestoreAndSecondRound();
  test3c2Loop();
  testDoors();
  testAbortAndFaultFallback();
  testDasBitsConfig();
  testWebApi();
  testSessionTimeoutNoDoorCycle();
  testConditionsLostAndAbortAutoFlow();
  testNewFixes20261216();
  testSafetyFrameTestMode();
  testManualSlotAndSwc();
  testReliabilityFixes20261219();
  testParty30aToggle();
  testRestoreNeverSendsParty30a();
  testBeginKeepsInjectionUntilParked();
  testAutoParkResetKeepsAuthorization20261225();
  testAwayParkCountdownConfig20261226();
  test293ResendAndRoutePace();
  testSeatLog();
  testBrakeBypass();
  std::printf("runtime checks=%d failures=%d\n", g_checks, g_failures);
  return g_failures == 0 ? 0 : 1;
}
