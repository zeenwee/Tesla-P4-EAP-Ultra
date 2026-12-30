#pragma once
// ══════════════════════════════════════════════════════════════════════
// board_detect.h —— 单固件自动识别板型（ETH-M / Wi-Fi C6 / Wi-Fi C5）
//
// 识别顺序（开机 NVS 就绪后、CAN/网络初始化之前调用 p4BoardBegin()）：
//   1) NVS 强制覆盖：p4board/force = 1(ETH-M) / 2(C6) / 3(C5)，0=自动
//   2) NVS 缓存：p4board/type（上次识别成功的板型）→ 直接使用，秒启动
//   3) 自动探测：
//      a) MDIO bit-bang 读 IP101 PHY ID（MDC GPIO31 / MDIO GPIO52 /
//         RST GPIO51；只在 ETH-M 板上有 PHY）→ 命中即 ETH-M
//      b) 否则按 Wi-Fi 板探测 ESP-Hosted：先按 C6（SDIO 默认 40MHz）初始化，
//         失败则改用 C5 的 20MHz 再试一次；成功后读 hosted 协处理器目标名
//         区分 C6 / C5
//      c) 两边都没探到：临时按 Wi-Fi C6 继续（不写缓存；后续 webTask 的
//         重试逻辑与原 Wi-Fi 固件一致，等协处理器就绪后自动恢复并缓存板型）
//   4) 识别结果（3a/3b 成功时）写入 p4board/type 供下次快速启动
//
// 识别完成后：
//   - ETH-M ：调用 ethNetworkPrepare()（ETH.begin + DHCP，15s 无租约固定 IP
//             兜底 192.168.77.1/30）
//   - Wi-Fi ：调用 p4NetworkPrepare()（配置 SDIO 引脚；C5 设置 20MHz 时钟覆盖）
//
// 说明：GPIO31/51/52 在 Wi-Fi 板上未使用；GPIO14–19/54/6 在 ETH-M 板上未使用，
// 两套探测互不干扰。PHY 探测读不到（MDIO 上拉读到 0xFFFF）时不会误判。
// ══════════════════════════════════════════════════════════════════════
#include <Arduino.h>
#include <Preferences.h>
#include <string.h>
#include <ctype.h>
#include "pin_config.h"
#include "board_id.h"
#include "eth_network.h"
#include "p4_network.h"
#include "hosted_clock_patch.h"

#define P4CAN_BOARD_NS "p4board"
#define P4CAN_BOARD_KEY_TYPE "type"
#define P4CAN_BOARD_KEY_FORCE "force"

// ── NVS 读写 ─────────────────────────────────────────────────────────
static uint8_t p4BoardNvsReadU8(const char *key) {
  Preferences p;
  if (!p.begin(P4CAN_BOARD_NS, true)) return 0;
  const uint8_t v = p.getUChar(key, 0);
  p.end();
  return v;
}

static bool p4BoardNvsWriteU8(const char *key, uint8_t v) {
  Preferences p;
  if (!p.begin(P4CAN_BOARD_NS, false)) return false;
  const bool ok = p.putUChar(key, v) > 0;
  p.end();
  return ok;
}

static uint8_t p4BoardForceGet() { return p4BoardNvsReadU8(P4CAN_BOARD_KEY_FORCE); }
static uint8_t p4BoardCachedTypeGet() { return p4BoardNvsReadU8(P4CAN_BOARD_KEY_TYPE); }
static bool p4BoardForceSet(uint8_t force) { return p4BoardNvsWriteU8(P4CAN_BOARD_KEY_FORCE, force); }

// ── MDIO bit-bang（IEEE 802.3 clause 22 读）────────────────────────────
static void p4BoardMdioWriteBit(int mdc, int mdio, int bit) {
  pinMode(mdio, OUTPUT);
  digitalWrite(mdio, bit ? HIGH : LOW);
  delayMicroseconds(2);
  digitalWrite(mdc, HIGH);
  delayMicroseconds(2);
  digitalWrite(mdc, LOW);
  delayMicroseconds(2);
}

static int p4BoardMdioReadBit(int mdc, int mdio) {
  pinMode(mdio, INPUT_PULLUP);
  delayMicroseconds(2);
  digitalWrite(mdc, HIGH);
  delayMicroseconds(2);
  const int v = digitalRead(mdio) ? 1 : 0;
  digitalWrite(mdc, LOW);
  delayMicroseconds(2);
  return v;
}

static uint16_t p4BoardMdioRead(uint8_t phyAddr, uint8_t reg) {
  const int mdc = ETHM_ETH_PHY_MDC;
  const int mdio = ETHM_ETH_PHY_MDIO;
  pinMode(mdc, OUTPUT);
  digitalWrite(mdc, LOW);
  // 前导码 32 个 1
  for (int i = 0; i < 32; i++) p4BoardMdioWriteBit(mdc, mdio, 1);
  // START = 01
  p4BoardMdioWriteBit(mdc, mdio, 0);
  p4BoardMdioWriteBit(mdc, mdio, 1);
  // OPCODE = 10（读）
  p4BoardMdioWriteBit(mdc, mdio, 1);
  p4BoardMdioWriteBit(mdc, mdio, 0);
  // PHYAD（5 位，高位先）
  for (int i = 4; i >= 0; i--) p4BoardMdioWriteBit(mdc, mdio, (phyAddr >> i) & 1);
  // REGAD（5 位，高位先）
  for (int i = 4; i >= 0; i--) p4BoardMdioWriteBit(mdc, mdio, (reg >> i) & 1);
  // Turnaround：释放总线 2 个时钟
  pinMode(mdio, INPUT_PULLUP);
  for (int i = 0; i < 2; i++) {
    delayMicroseconds(2);
    digitalWrite(mdc, HIGH);
    delayMicroseconds(2);
    digitalWrite(mdc, LOW);
    delayMicroseconds(2);
  }
  // DATA（16 位，高位先）
  uint16_t v = 0;
  for (int i = 15; i >= 0; i--) v = (uint16_t)((v << 1) | p4BoardMdioReadBit(mdc, mdio));
  return v;
}

// ── ETH-M 板探测：读 IP101 PHY ID（IP101 PHYID1 = 0x0243）───────────────
static bool p4BoardProbeEthPhy() {
  pinMode(ETHM_ETH_PHY_RESET, OUTPUT);
  digitalWrite(ETHM_ETH_PHY_RESET, HIGH);  // PHY 复位低有效：拉高释放
  pinMode(ETHM_ETH_PHY_MDC, OUTPUT);
  digitalWrite(ETHM_ETH_PHY_MDC, LOW);
  pinMode(ETHM_ETH_PHY_MDIO, INPUT_PULLUP);
  delay(20);
  const uint16_t id1a = p4BoardMdioRead(ETHM_ETH_PHY_ADDR, 2);
  const uint16_t id1b = p4BoardMdioRead(ETHM_ETH_PHY_ADDR, 2);
  const uint16_t id2 = p4BoardMdioRead(ETHM_ETH_PHY_ADDR, 3);
  pinMode(ETHM_ETH_PHY_MDC, INPUT);
  pinMode(ETHM_ETH_PHY_MDIO, INPUT);
  pinMode(ETHM_ETH_PHY_RESET, INPUT);
  const bool valid = (id1a == id1b) && (id1a != 0xFFFFu) && (id1a != 0x0000u);
  Serial.printf("[BOARD] PHY probe: PHYID1=0x%04X PHYID2=0x%04X (IP101=%s) -> %s\n",
                (unsigned)id1a, (unsigned)id2, (id1a == 0x0243u) ? "yes" : "no",
                valid ? "ETH-M" : "no PHY");
  return valid;
}

// ── Wi-Fi/BLE 板探测：ESP-Hosted 初始化 → 读协处理器目标名区分 C6/C5 ──
static P4BoardType p4BoardHostedTargetToType(const char *tgt) {
  if (!tgt || !*tgt) return P4_BOARD_WIFI_C6;
  char buf[24] = {0};
  for (size_t i = 0; i < sizeof(buf) - 1 && tgt[i]; i++) buf[i] = (char)tolower((unsigned char)tgt[i]);
  if (strstr(buf, "c5") != nullptr) return P4_BOARD_WIFI_C5;
  if (strstr(buf, "c6") != nullptr) return P4_BOARD_WIFI_C6;
  return P4_BOARD_WIFI_C6;
}

static P4BoardType p4BoardProbeHosted() {
  // 第一次按 C6（SDIO 默认 40MHz）尝试
  p4BoardType = P4_BOARD_WIFI_C6;
  p4NetworkPhase = P4_NET_NOT_STARTED;
  p4NetworkWifiStarted = false;
  if (!p4NetworkPrepare()) return P4_BOARD_UNKNOWN;
  bool ok = p4NetworkBeginWifi();
  if (!ok) {
    // 可能是 C5（SDIO 需要 20MHz）或 C6 协处理器第一次启动略慢：改 20MHz 再试一次
    Serial.println("[BOARD] hosted probe @default SDIO clock failed; retry @20MHz");
    hostedSetSdioClock(P4CAN_SDIO_CLK_KHZ_C5);
    p4BoardType = P4_BOARD_WIFI_C5;
    p4NetworkPhase = P4_NET_NOT_STARTED;
    p4NetworkWifiStarted = false;
    ok = p4NetworkBeginWifi();
  }
  if (!ok) {
    Serial.println("[BOARD] hosted probe failed");
    return P4_BOARD_UNKNOWN;
  }
  const char *tgt = hostedGetSlaveTargetName();
  const P4BoardType t = p4BoardHostedTargetToType(tgt);
  Serial.printf("[BOARD] hosted probe OK: target=%s -> %s\n", tgt ? tgt : "?", p4BoardTypeName(t));
  return t;
}

// ── 开机入口：识别板型并启动对应网络底层 ─────────────────────────────
static void p4BoardBegin() {
  const uint8_t force = p4BoardForceGet();
  const uint8_t cached = p4BoardCachedTypeGet();
  P4BoardType t = P4_BOARD_UNKNOWN;
  const char *src = "none";
  bool identified = false;

  if (force >= P4_BOARD_ETHM && force <= P4_BOARD_WIFI_C5) {
    t = (P4BoardType)force;
    src = "nvs-force";
    identified = true;
  } else if (cached >= P4_BOARD_ETHM && cached <= P4_BOARD_WIFI_C5) {
    t = (P4BoardType)cached;
    src = "nvs-cache";
    identified = true;
  } else {
    if (p4BoardProbeEthPhy()) {
      t = P4_BOARD_ETHM;
      src = "phy-probe";
      identified = true;
    } else {
      t = p4BoardProbeHosted();
      if (t != P4_BOARD_UNKNOWN) {
        src = "hosted-probe";
        identified = true;
      } else {
        // 两边都没探到：先按 Wi-Fi C6 继续（不写缓存），后续 webTask 会继续重试 hosted
        t = P4_BOARD_WIFI_C6;
        src = "fallback-wifi-c6";
      }
    }
    if (identified) p4BoardNvsWriteU8(P4CAN_BOARD_KEY_TYPE, (uint8_t)t);
  }

  p4BoardType = t;
  Serial.printf("[BOARD] type=%s (code=%u) via %s (force=%u cached=%u)\n",
                p4BoardName(), (unsigned)p4BoardType, src,
                (unsigned)force, (unsigned)cached);

  if (p4BoardIsEth()) {
    // 以太网：PHY 初始化 + DHCP（等价原 ETH 版的 setup 开头 ethNetworkPrepare()）
    ethNetworkPrepare();
  } else {
    // Wi-Fi：SDIO 引脚 + （C5 时）20MHz 时钟覆盖；探测阶段已 prepare 过的话这里幂等重设
    p4NetworkPrepare();
  }
}
