#pragma once
// ══════════════════════════════════════════════════════════════════════
// board_id.h —— 运行时板型标识（单固件自动识别用）
//
// 同一份固件同时内含 ETH-M（IP101 以太网）与 Wi-Fi/BLE（C6/C5 ESP-Hosted）
// 两套后端。开机时 board_detect.h 识别板型并写入 p4BoardType；其它模块
// 只读 p4BoardIsEth() / p4BoardIsWifi() / p4BoardIsC5() 等决定走哪条路径。
// ══════════════════════════════════════════════════════════════════════
#include <stdint.h>

enum P4BoardType : uint8_t {
  P4_BOARD_UNKNOWN = 0,
  P4_BOARD_ETHM = 1,     // Waveshare ESP32-P4-ETH-M（IP101 以太网）
  P4_BOARD_WIFI_C6 = 2,  // ESP32-P4 + C6 ESP-Hosted（Wi-Fi AP + BLE）
  P4_BOARD_WIFI_C5 = 3,  // ESP32-P4 + C5 ESP-Hosted（Wi-Fi AP + BLE，SDIO 20MHz）
};

static P4BoardType p4BoardType = P4_BOARD_UNKNOWN;

static inline bool p4BoardIsEth() { return p4BoardType == P4_BOARD_ETHM; }
static inline bool p4BoardIsWifi() {
  return p4BoardType == P4_BOARD_WIFI_C6 || p4BoardType == P4_BOARD_WIFI_C5;
}
static inline bool p4BoardIsC6() { return p4BoardType == P4_BOARD_WIFI_C6; }
static inline bool p4BoardIsC5() { return p4BoardType == P4_BOARD_WIFI_C5; }

static inline const char *p4BoardTypeName(P4BoardType t) {
  switch (t) {
    case P4_BOARD_ETHM: return "ETH-M(IP101)";
    case P4_BOARD_WIFI_C6: return "WIFI-C6";
    case P4_BOARD_WIFI_C5: return "WIFI-C5";
    default: return "UNKNOWN";
  }
}
static inline const char *p4BoardName() { return p4BoardTypeName(p4BoardType); }
