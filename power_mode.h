#pragma once
#include <Arduino.h>
#include <WiFi.h>
#include <esp32-hal-cpu.h>
#include "nvs_checked.h"
#include "serial_diag.h"

// 弱供电模式（移植自 P4-CAN Universal，按 ESP32-S3 调整）。
// 只降低 Wi-Fi 最大发射功率（8.5 dBm，失败退 11 dBm）；CPU 始终保持 240 MHz。
// Wi-Fi PA 是 USB 5V 侧最主要的瞬时电流来源，削 TX 功率即可压峰值，不动时钟树。
static constexpr uint32_t T2CAN_CPU_NORMAL_MHZ = 240;
static constexpr const char *T2CAN_POWER_NVS_NAMESPACE = "sys";
static constexpr const char *T2CAN_POWER_NVS_KEY = "lowPower";

static bool lowPowerModeEnabled = false;
static uint32_t lowPowerAppliedCpuMhz = T2CAN_CPU_NORMAL_MHZ;
static const char *powerModeLastError = "";

static bool powerModeTryCpu(uint32_t mhz) {
  if (getCpuFrequencyMhz() == mhz) return true;
  if (!setCpuFrequencyMhz(mhz)) return false;
  return getCpuFrequencyMhz() == mhz;
}

static bool powerModeApplyCpu() {
  // 弱供电不降频，只确保 CPU 回到 240 MHz。
  if (powerModeTryCpu(T2CAN_CPU_NORMAL_MHZ)) {
    lowPowerAppliedCpuMhz = getCpuFrequencyMhz();
    powerModeLastError = "";
    return true;
  }
  powerModeLastError = "cpu";
  return false;
}

static bool powerModeApplyWifi() {
  // softAP() 之后才能设置；AP/STA 尚未启动时返回 false，由调用方决定是否容忍。
  const wifi_mode_t mode = WiFi.getMode();
  if (mode == WIFI_OFF) {
    powerModeLastError = "wifi_not_started";
    return false;
  }
  const wifi_power_t target = lowPowerModeEnabled ? WIFI_POWER_8_5dBm : WIFI_POWER_19_5dBm;
  if (WiFi.setTxPower(target)) return true;
  if (lowPowerModeEnabled && WiFi.setTxPower(WIFI_POWER_11dBm)) {
    powerModeLastError = "wifi_11";
    return true;
  }
  powerModeLastError = "wifi";
  return false;
}

static void powerModeLoad() {
  bool enabled = false;
  CheckedPreferences prefs;
  const bool opened = prefs.begin(T2CAN_POWER_NVS_NAMESPACE, true);
  if (opened && prefs.exists()) {
    enabled = prefs.getBool(T2CAN_POWER_NVS_KEY, false);
  }
  lowPowerModeEnabled = enabled;
}

static bool powerModePersist(bool enabled) {
  Preferences p;
  if (!p.begin(T2CAN_POWER_NVS_NAMESPACE, false)) {
    powerModeLastError = "nvs_open";
    return false;
  }
  const bool ok = p.putBool(T2CAN_POWER_NVS_KEY, enabled) > 0;
  p.end();
  if (!ok) {
    powerModeLastError = "nvs_write";
    return false;
  }
  CheckedPreferences check;
  const bool opened = check.begin(T2CAN_POWER_NVS_NAMESPACE, true);
  const bool readback = opened && check.exists() &&
                        check.getBool(T2CAN_POWER_NVS_KEY, !enabled) == enabled &&
                        check.ok();
  if (!readback) {
    powerModeLastError = "nvs_readback";
    return false;
  }
  lowPowerModeEnabled = enabled;
  return true;
}

static bool powerModeSet(bool enabled) {
  powerModeLastError = "";
  const bool previous = lowPowerModeEnabled;
  lowPowerModeEnabled = enabled;
  powerModeApplyCpu();
  const bool wifiOk = powerModeApplyWifi();
  if (!powerModePersist(enabled)) {
    lowPowerModeEnabled = previous;
    powerModeApplyWifi();
    return false;
  }
  if (!wifiOk) {
    T2CAN_SERIAL_PRINTLN("Power: WiFi TX power not applied yet (AP not started)");
  }
  return true;
}
