#pragma once
// ══════════════════════════════════════════════════════════════════════
// eth_network.h —— ESP32-P4-ETH-M 有线网络层（DHCP + 固定 IP 兜底）
//
// 参考工程 p4_network.h 用 C6 ESP-Hosted 起 Wi-Fi AP（192.168.4.1）。
// 本板是 Waveshare ESP32-P4-ETH-M：没有 C6 协处理器，网络只走板载
// RJ45（IP101 PHY）。Wi-Fi / 蓝牙代码按用户要求整块 #if 0 注释保留，
// 不参与编译；网页服务改挂在以太网上。
//
// 地址逻辑：
//   1) 默认 DHCP 客户端（ETH.begin 后 lwIP 自动拿租约）
//   2) 链路 up 后 15 秒仍没拿到 DHCP 租约（例如网线直连电脑、对端无 DHCP）
//      → 自动落到固定直连地址 192.168.77.1/30，电脑侧手动设 192.168.77.2/30
//      （掩码 255.255.255.252）
//   3) 直连兜底期间拔插一次网线（link down → up）会切回 DHCP 重试一轮；
//      再超时 15 秒会再次落到直连地址
//   4) PHY 初始化失败每 3 秒重试一次
//
// 串口 115200 打印：
//   [ETH] IP101 PHY started (addr=1 MDC=31 MDIO=52 RST=51), DHCP
//   [ETH] link up / link down
//   [ETH] DHCP IP 192.168.x.x gw 192.168.x.1 mask 255.255.255.0
//   [ETH] DHCP timeout 15s -> DIRECT fallback 192.168.77.1/30 (PC: 192.168.77.2/30)
//   [ETH] DIRECT IP 192.168.77.1 mask 255.255.255.252
// ══════════════════════════════════════════════════════════════════════
#include <Arduino.h>
#include <ETH.h>
#include "pin_config.h"

static bool ethPhyStarted = false;
static volatile bool ethLinkUp = false;
static volatile bool ethHasIp = false;
static volatile uint32_t ethLastBeginAttemptMs = 0;
static volatile uint32_t ethLinkUpMs = 0;
static volatile uint32_t ethLostIpCount = 0;
static bool ethStaticFallback = false;

static constexpr uint32_t ETH_DHCP_TIMEOUT_MS = 15000u;
static constexpr uint8_t ETH_FALLBACK_IP0 = 192, ETH_FALLBACK_IP1 = 168,
                         ETH_FALLBACK_IP2 = 77, ETH_FALLBACK_IP3 = 1;
static constexpr uint8_t ETH_FALLBACK_MASK3 = 252;  // /30：主机侧用 192.168.77.2

static const char *ethNetworkPhaseName() {
  if (!ethPhyStarted) return "PHY_INIT_FAILED";
  if (!ethLinkUp) return "LINK_DOWN";
  if (ethStaticFallback) return "DIRECT";
  if (!ethHasIp) return "WAITING_DHCP";
  return "READY";
}

static bool ethNetworkLinkUp() { return ethLinkUp; }
static bool ethNetworkHasIp() { return ethHasIp; }
static bool ethNetworkIsFallback() { return ethStaticFallback; }
static uint32_t ethNetworkLostIpCount() { return ethLostIpCount; }

static bool ethNetworkBegin() {
  ethLastBeginAttemptMs = millis();
  const bool ok = ETH.begin(ETH_PHY_IP101, ETHM_ETH_PHY_ADDR,
                            ETHM_ETH_PHY_MDC, ETHM_ETH_PHY_MDIO,
                            ETHM_ETH_PHY_RESET, EMAC_CLK_EXT_IN);
  if (!ok) {
    Serial.println("[ETH] IP101 PHY begin failed; will retry");
    return false;
  }
  ethPhyStarted = true;
  Serial.printf("[ETH] IP101 PHY started (addr=%d MDC=%d MDIO=%d RST=%d), DHCP\n",
                ETHM_ETH_PHY_ADDR, ETHM_ETH_PHY_MDC, ETHM_ETH_PHY_MDIO,
                ETHM_ETH_PHY_RESET);
  return true;
}

// Called once from setup() before the web task starts (ETH-M board only).
static bool ethNetworkPrepare() {
  if (!p4BoardIsEth()) return false;
  if (!ethPhyStarted) ethNetworkBegin();
  return ethPhyStarted;
}

// Polled from loop(): keeps link/IP flags fresh, retries PHY init,
// and applies the fixed-IP fallback when DHCP times out.
static void ethNetworkPoll() {
  if (!p4BoardIsEth()) return;  // 通用固件：Wi-Fi 板不走以太网
  const uint32_t now = millis();
  if (!ethPhyStarted) {
    if (now - ethLastBeginAttemptMs >= 3000u) ethNetworkBegin();
    return;
  }
  const bool link = ETH.linkUp();
  if (link != ethLinkUp) {
    ethLinkUp = link;
    if (link) {
      Serial.println("[ETH] link up");
      ethLinkUpMs = now ? now : 1u;
      if (ethStaticFallback) {
        // 重新插线：放弃固定 IP 兜底，切回 DHCP 再试一轮（再超时 15 秒才回落）
        ethStaticFallback = false;
        ethHasIp = false;
        const IPAddress zero(0, 0, 0, 0);
        ETH.config(zero, zero, zero);
        Serial.println("[ETH] link re-up -> back to DHCP");
      }
    } else {
      Serial.println("[ETH] link down");
      ethHasIp = false;
      ethLostIpCount++;
    }
  }
  // DHCP 超时 → 固定 IP 兜底 192.168.77.1/30
  // （电脑侧设 192.168.77.2/30，掩码 255.255.255.252）
  if (link && !ethStaticFallback && !ETH.hasIP() && ethLinkUpMs &&
      (uint32_t)(now - ethLinkUpMs) >= ETH_DHCP_TIMEOUT_MS) {
    const IPAddress zero(0, 0, 0, 0);
    const IPAddress directIp(ETH_FALLBACK_IP0, ETH_FALLBACK_IP1, ETH_FALLBACK_IP2, ETH_FALLBACK_IP3);
    const IPAddress directMask(255, 255, 255, ETH_FALLBACK_MASK3);
    if (ETH.config(directIp, zero, directMask, zero)) {
      ethStaticFallback = true;
      Serial.printf("[ETH] DHCP timeout %us -> DIRECT fallback 192.168.77.1/30 "
                    "(PC: 192.168.77.2/30)\n", (unsigned)(ETH_DHCP_TIMEOUT_MS / 1000u));
    } else {
      ethLinkUpMs = now ? now : 1u;
      Serial.printf("[ETH] direct fallback config failed; retry in %us\n",
                    (unsigned)(ETH_DHCP_TIMEOUT_MS / 1000u));
    }
  }
  const IPAddress ip = ETH.localIP();
  const bool hasIp = link && ETH.hasIP() && ip[0] != 0;
  if (hasIp && !ethHasIp) {
    if (ethStaticFallback) {
      Serial.printf("[ETH] DIRECT IP %s mask %s\n",
                    ip.toString().c_str(), ETH.subnetMask().toString().c_str());
    } else {
      Serial.printf("[ETH] DHCP IP %s gw %s mask %s\n",
                    ip.toString().c_str(), ETH.gatewayIP().toString().c_str(),
                    ETH.subnetMask().toString().c_str());
    }
  }
  ethHasIp = hasIp;
}
