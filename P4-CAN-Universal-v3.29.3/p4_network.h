#pragma once
#include "pin_config.h"
#include "hosted_clock_patch.h"

// The board sequence follows the supplied P4_CAN_Hosted sketch. WiFi/Hosted
// are initialized by setup(), then owned by the web task for AP changes/retries.
enum P4NetworkPhase : uint8_t {
  P4_NET_NOT_STARTED, P4_NET_PINS_FAILED, P4_NET_WIFI_FAILED,
  P4_NET_ADDRESS_FAILED, P4_NET_AP_FAILED, P4_NET_READY
};
static bool p4NetworkPinsReady = false;
static bool p4NetworkWifiStarted = false;
static volatile uint32_t p4NetworkWifiStartedAtMs = 0;  // 2026-12-27：Hosted/WiFi 链路建立时刻
static bool p4NetworkApStarted = false;
// 用户在“设备操作”里主动关闭 WiFi 后置位；只影响本次运行，重启后清零。
static volatile bool p4WifiUserOff = false;
static P4NetworkPhase p4NetworkPhase = P4_NET_NOT_STARTED;
static uint32_t p4NetworkHostVersion[3] = {};
static uint32_t p4NetworkSlaveVersion[3] = {};

// 由 p4_uplink.h 实现：中继开着时必须 AP+STA 起，否则 WIFI_AP 会把 STA 顶掉。
static bool p4UplinkWanted();

static const char *p4NetworkPhaseName() {
  switch (p4NetworkPhase) {
    case P4_NET_PINS_FAILED: return "HOSTED_PINS_FAILED";
    case P4_NET_WIFI_FAILED: return "HOSTED_WIFI_FAILED";
    case P4_NET_ADDRESS_FAILED: return "AP_ADDRESS_FAILED";
    case P4_NET_AP_FAILED: return "AP_START_FAILED";
    case P4_NET_READY: return "READY";
    default: return "NOT_STARTED";
  }
}

static bool p4NetworkPrepare() {
  // C5 无专用 BOOT 脚，HOSTED_C6_BOOT 仅作空闲输入占位；SDIO 六线与
  // RESET(EN) 由 Hosted 驱动接管，引脚见 pin_config.h。
  // C5 机型按上游仓库说明“DELETE THIS FOR C5”：完全不碰 GPIO6。
  // 通用固件：C5/C6 差异改为运行时判断（p4BoardType）。
  if (!p4BoardIsC5() && HOSTED_C6_BOOT_PREP) {
    pinMode(HOSTED_C6_BOOT, INPUT);
  }
  p4NetworkPinsReady = hostedSetPins(HOSTED_CLK, HOSTED_CMD, HOSTED_D0,
      HOSTED_D1, HOSTED_D2, HOSTED_D3, HOSTED_RESET);
  if (p4BoardIsC5()) {
    // C5：SDIO 时钟降到 20 MHz（由 src/p4_hosted_clock.c 的 --wrap 在 hostedInit 里生效）
    const bool clkOk = hostedSetSdioClock(P4CAN_SDIO_CLK_KHZ_C5);
    Serial.printf("[P4-CAN WiFi] SDIO clock %lu kHz -> %s (applied inside hostedInit)\n",
        (unsigned long)P4CAN_SDIO_CLK_KHZ_C5, clkOk ? "queued" : "rejected");
  }
  Serial.printf("[P4-CAN WiFi] Slave=%s(%s) SDIO CLK%d CMD%d D0%d D1%d D2%d D3%d RST%d -> %s\n",
      HOSTED_SLAVE_NAME, p4BoardName(), HOSTED_CLK, HOSTED_CMD, HOSTED_D0, HOSTED_D1, HOSTED_D2,
      HOSTED_D3, HOSTED_RESET, p4NetworkPinsReady ? "OK" : "FAILED");
  if (!p4NetworkPinsReady) p4NetworkPhase = P4_NET_PINS_FAILED;
  return p4NetworkPinsReady;
}

static bool p4NetworkBeginWifi() {
  if (p4WifiUserOff) return false;
  if (!p4NetworkPinsReady) { p4NetworkPhase = P4_NET_PINS_FAILED; return false; }
  if (p4NetworkWifiStarted) return true;
  // Do not disconnect(true)/switch WiFi off: that tears down ESP-Hosted.
  // 开机提速：WiFi 配置只放内存，不往 flash 写。SSID/密码我们自己存在 "wifiap"
  // 命名空间里，这个只影响 esp_wifi 自己的存储，省掉每次开机的一轮写 flash。
  WiFi.persistent(false);
  const wifi_mode_t wantMode = p4UplinkWanted() ? WIFI_AP_STA : WIFI_AP;
  if (!WiFi.mode(wantMode)) { p4NetworkPhase = P4_NET_WIFI_FAILED; return false; }
  p4NetworkWifiStarted = true;
  p4NetworkWifiStartedAtMs = (uint32_t)millis() ? (uint32_t)millis() : 1u;
  hostedGetHostVersion(&p4NetworkHostVersion[0], &p4NetworkHostVersion[1], &p4NetworkHostVersion[2]);
  hostedGetSlaveVersion(&p4NetworkSlaveVersion[0], &p4NetworkSlaveVersion[1], &p4NetworkSlaveVersion[2]);
  {
    const char *tgt = hostedGetSlaveTargetName();
    Serial.printf("[P4-CAN WiFi] host %u.%u.%u / slave %u.%u.%u target=%s (build Slave=%s)\n",
        (unsigned)p4NetworkHostVersion[0], (unsigned)p4NetworkHostVersion[1], (unsigned)p4NetworkHostVersion[2],
        (unsigned)p4NetworkSlaveVersion[0], (unsigned)p4NetworkSlaveVersion[1], (unsigned)p4NetworkSlaveVersion[2],
        tgt ? tgt : "?", HOSTED_SLAVE_NAME);
  }
  return true;
}

static bool p4NetworkStartAp(const char *ssid, const char *password, IPAddress ip) {
  if (!p4NetworkBeginWifi()) return false;
  if (!WiFi.softAPConfig(ip, ip, IPAddress(255,255,255,0))) {
    p4NetworkPhase = P4_NET_ADDRESS_FAILED;
    return false;
  }
  if (!WiFi.softAP(ssid, password)) {
    p4NetworkPhase = P4_NET_AP_FAILED;
    Serial.printf("[P4-CAN WiFi] AP start failed, slave ver %u.%u.%u\n",
        (unsigned)p4NetworkSlaveVersion[0], (unsigned)p4NetworkSlaveVersion[1],
        (unsigned)p4NetworkSlaveVersion[2]);
    return false;
  }
  Serial.printf("[P4-CAN WiFi] AP \"%s\" ready %s, slave ver %u.%u.%u\n", ssid, ip.toString().c_str(),
      (unsigned)p4NetworkSlaveVersion[0], (unsigned)p4NetworkSlaveVersion[1],
      (unsigned)p4NetworkSlaveVersion[2]);
  p4NetworkPhase = P4_NET_READY;
  // This admission gate only opens after the first successful AP start. Runtime
  // SSID changes reuse the active Hosted transport, including an active BLE host.
  __atomic_store_n(&p4NetworkApStarted, true, __ATOMIC_RELEASE);
  return true;
}

static bool p4NetworkAllowsBle() {
  if (__atomic_load_n(&p4NetworkApStarted, __ATOMIC_ACQUIRE)) return true;
  // 2026-12-27：热点没起来（AP 启动失败）也必须允许 BLE，但先给 AP 启动留 8 秒窗口，
  // 避免 BLE 栈初始化与 ESP-Hosted/SoftAP 初始化抢通道；超过窗口仍未就绪即放行 BLE。
  if (!p4NetworkWifiStarted) return false;
  const uint32_t t0 = p4NetworkWifiStartedAtMs;
  if (t0 == 0u) return false;
  return (uint32_t)((uint32_t)millis() - t0) >= 8000u;
}
