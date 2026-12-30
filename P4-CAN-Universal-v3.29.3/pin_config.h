#pragma once
// ══════════════════════════════════════════════════════════════════════
// P4CAN 通用版（单固件自动识别板型）
//
// 同一份固件同时兼容两种硬件，开机由 board_detect.h 自动识别（结果缓存在
// NVS p4board/type，可用 /api/system/board 或 NVS 强制覆盖）：
//
//  1) ETH-M 板（Waveshare ESP32-P4-ETH-M）：板载 IP101 以太网 PHY
//       网络   ：RJ45（MDC GPIO31 / MDIO GPIO52 / RST GPIO51，外部 RMII 时钟）
//       CAN    ：车身 2/20、底盘 3/21、扩展 4/22
//  2) 参考 Wi-Fi/BLE 板（ESP32-P4 + C6/C5 协处理器，ESP-Hosted SDIO）
//       网络   ：C6/C5 热点 AP + BLE，SDIO：
//                CLK 18 / CMD 19 / D0 14 / D1 15 / D2 16 / D3 17 / RST 54（C6 另有 BOOT 6）
//       CAN C6 / C5：车身 2/20、底盘 3/21、扩展 4/22（2026-12-27 起与 ETH-M 统一；SDIO 时钟 C5 20 MHz）
//
// 下面的 CAN_BODY_* 宏即三块板共同的出厂默认值（p4_can.h 的静态初值用），
// 实际生效的默认引脚由 can_gpio.h 的 p4CanGpioDefaultsPure() 给出。
// ══════════════════════════════════════════════════════════════════════

// ── ETH-M 板的 CAN 默认引脚 ───────────────────────────────────────────
#define CAN_BODY_TX 2
#define CAN_BODY_RX 20
#define CAN_CHASSIS_TX 3
#define CAN_CHASSIS_RX 21
#define CAN_PARTY_TX 4
#define CAN_PARTY_RX 22

// ── ETH-M 板：以太网（板载 IP101 PHY，PHY 地址 1，外部 RMII 时钟）─────
#define ETHM_ETH_PHY_ADDR 1
#define ETHM_ETH_PHY_MDC 31
#define ETHM_ETH_PHY_MDIO 52
#define ETHM_ETH_PHY_RESET 51

// ── Wi-Fi/BLE 板：ESP-Hosted SDIO 引脚（C6 / C5 相同）────────────────
#define HOSTED_CLK 18
#define HOSTED_CMD 19
#define HOSTED_D0 14
#define HOSTED_D1 15
#define HOSTED_D2 16
#define HOSTED_D3 17
#define HOSTED_RESET 54
#define HOSTED_C6_BOOT 6
#ifndef HOSTED_C6_BOOT_PREP
#define HOSTED_C6_BOOT_PREP 0
#endif
#define HOSTED_SLAVE_NAME "C6"
// C5 板 SDIO 走线余量小，时钟降到 20 MHz（C6 保持默认 40 MHz）
#define P4CAN_SDIO_CLK_KHZ_C5 20000u

// ── 板型枚举与运行时访问器（p4BoardType / p4BoardIsEth() / p4BoardIsWifi() …）
#include "board_id.h"
