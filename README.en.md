<h1 align="center">JIANG-2CAN · S3-2CAN-V1.0</h1>

<p align="center"><b>Waveshare ESP32&#8209;S3&#8209;CAN&#8209;2CH dual-CAN universal firmware</b><br />
Embedded web dashboard &nbsp;·&nbsp; BLE control (NUS / Android App / iOS dev kit)</p>

> **Branch note**: this branch `s3-2can` is the **ESP32‑S3 dual-CAN (2CAN)** line — firmware string `S3-2can-V1.0`, release package `JIANG-2CAN-S3-2CAN-V1.0` (built 2026‑12‑27).
> `main` is the **ESP32‑P4 triple-CAN** firmware (`P4-3CAN-ETH-WIFI-V2.0`); `legacy-s3` is the older S3 dual-board (2+1 CAN) snapshot.

> ⚠️ **Disclaimer**: this project rewrites vehicle CAN frames and drives ADAS-related features. **For closed-course, stationary-vehicle, personal study only.** You use it at your own risk.

---

## Download

| Want | File / entry |
| --- | --- |
| Firmware package (flash-all image + app.bin + esptool + Android APK + notes) | [`JIANG-2CAN-S3-2CAN-V1.0.zip`](release/JIANG-2CAN-S3-2CAN-V1.0.zip) (17.1 MB) · [Release page](https://github.com/zeenwee/waveshare-P4-EAP-Ultra/releases/tag/s3-2can-v1.0) |
| Android app (BLE control, no hotspot needed) | [`JIANG-2CAN-BLE控制-Android-v1.0.apk`](release/JIANG-2CAN-BLE控制-Android-v1.0.apk) (144 KB) |
| Android source | [`android-ble/`](android-ble) (pure Java, opens in Android Studio) |
| iOS dev kit (CoreBluetooth + WKWebView bridge conventions) | [`share/2can-ble-ios/`](share/2can-ble-ios) · [`JIANG-2CAN-BLE-ios-devkit.zip`](release/JIANG-2CAN-BLE-ios-devkit.zip) (547 KB) |
| Usage / wiring docs | [`使用说明.txt`](release/JIANG-2CAN-S3-2CAN-V1.0/使用说明.txt) · [`docs/BUILD.md`](docs/BUILD.md) · [`docs/WIRING_X179.md`](docs/WIRING_X179.md) |
| Checksums | [`SHA256SUMS.txt`](release/JIANG-2CAN-S3-2CAN-V1.0/SHA256SUMS.txt) · [`build-info.json`](release/JIANG-2CAN-S3-2CAN-V1.0/build-info.json) |

---

## What it is

- **One board, two CAN buses**: Waveshare **ESP32‑S3‑CAN‑2CH / ‑2CH‑U** (ESP32‑S3R8, 16 MB flash + 8 MB OPI PSRAM).
  - **CAN A** = XL2515QF20 (MCP2515-compatible over SPI, `CAN_2`): SCLK 21 · MOSI 41 · MISO 42 · CS 17
  - **CAN B** = ESP32‑S3 built-in TWAI (`CAN_1`): TX 15 · RX 16
  - Both 500 kbit/s; X179 wiring in [`docs/WIRING_X179.md`](docs/WIRING_X179.md).
- **First-boot wizard**: pick the vehicle profile (Model S/X MCU2 HW3, Model Y L, Model Y Juniper, Model Y Legacy, Model 3 Highland, Model 3 Legacy) and the CAN wiring topology (Body + Chassis / Party + Chassis / Party only; Y L and S/X are fixed Party + VH). Saving stops CAN TX, writes NVS, answers, then reboots; CAN TX stays held while in setup mode.
- **Two transports, one API**:
  - **Wi‑Fi AP**: `JIANG-2CAN` / `12345678` → `http://192.168.4.1/` (or join an existing 2.4 GHz network).
  - **BLE (no hotspot)**: Nordic UART Service `6E400001-B5A3-F393-E0A9-E50E24DCCA9E` (RX `…002` write / TX `…003` notify), advertising name `JIANG-2CAN`; one JSON request line maps to the device's own `/api/` routes (except `/update` firmware upload).
- **Version string**: `S3-2can-V1.0`; `GET /api/system/build` reports build time and hashes. `compiledAt = Dec 27 2026 00:16:48`.
- **Upstream**: based on [`HalfBilt/t2can-waveshare-2ch`](https://github.com/HalfBilt/t2can-waveshare-2ch) (T2CAN Universal v3.30.3; upstream [`06066060606060/t2can-universal-unlock`](https://github.com/06066060606060/t2can-universal-unlock)) and [`baicyber/t2can-no-reboot`](https://github.com/baicyber/t2can-no-reboot) for the 0x331 replay idea.

---

## Features

- **Driving / ADAS**: NAG suppression (torque echo modes + mode H), auto turn signals, **TLSSC traffic-light / stop-sign control** (pair gating: `Banned car` + `TLSSC Restore` must both be ON; disabling Restore auto-clears TLSSC), **0x331 replay** (EAP no-reboot: cached frame replayed while parked/idle, not in AP or Summon, vehicle awake), **FSD visualisation** (`0x3FD` mux0 bit46; injection policy default **AP-first**, with abort latch), **Lane Graph** (`0x3FD` mux1 bit45, off by default), FSD entitlement hide (`0x331`), summon unlock, R79 modes / R79 AP control, auto lane change / non-highway ALC / no-confirm lane change / continuous AP (experimental).
- **Body & comfort**: lighting (AP high beam, headlight flash, rear fog flash, low-beam follow, horn flash), battery preheat, driver monitoring off, ISA suppression, vision speed limit control, acceleration response, AP drive profile, country / map, door-button lane-change cancel.
- **Device & ops**: S3XY BLE buttons, CAN research capture, diagnostics / recovery, OTA update (over Wi‑Fi / USB), wireless (AP/STA + Wi‑Fi window), theme, poll interval, service mode, single-CAN mode (CAN A absent semantics).
- **Clients**: embedded Chinese web dashboard, Android app (native BLE bridge), iOS dev kit (CoreBluetooth + WKWebView), Web Bluetooth page (Chrome / Edge; Bluefy on iPhone).

---

## Flashing

1. Connect the board with a **data-capable** USB‑C cable.
2. Unzip `JIANG-2CAN-S3-2CAN-V1.0.zip` and run `一键刷机.bat` — it enumerates serial ports, detects the ESP32‑S3 and writes `firmware/merged.bin` at `0x0` (**erases NVS**).
3. After reboot: join `JIANG-2CAN` (`12345678`) → `http://192.168.4.1/` → pick vehicle + topology → save & reboot.

App-only image (keeps NVS), at `0x10000`:

```text
tools\esptool.exe --port COMx --baud 921600 write-flash --flash-mode dio --flash-freq 80m --flash-size 16MB 0x10000 firmware\app.bin
```

Partition layout: 16 MB flash, `app3M_fat9M_16MB` (bootloader `0x0`, partitions `0x8000`, boot_app0 `0xe000`, app0 `0x10000`, NVS `0x9000` size `0x5000`).

---

## BLE control

- **Android**: install `JIANG-2CAN-BLE控制-Android-v1.0.apk` (package `com.t2can.blecontrol`, Android 8.0+). Tap **连接蓝牙**, pick `JIANG-2CAN`, accept pairing on first use; the page reloads once connected. Rebooting endpoints answer **before** the reboot and the app auto-reconnects / reloads. Firmware OTA is not available over BLE.
- **Protocol**: one JSON line per request (`{"id":1,"method":"GET","path":"/api/system/build"}`), response `{"id":1,"ok":true,"status":200,"body":{…}}`; 20-byte write chunks; RX requires an encrypted link (Just Works + LE SC + bonding). Status `GET /api/ble/status`, clear bonds `POST /api/ble/forget`.
- **iOS**: dev kit only (`share/2can-ble-ios/README-苹果版开发说明.md`), no IPA in this branch. The injected page (`share/2can-ble-ios/web/ble_control.html`) expects a `window.T2Native` bridge.

---

## Build

- Firmware (Arduino ESP32 core 3.x, esp32s3): `FQBN = esp32:esp32:esp32s3:FlashSize=16M,PartitionScheme=app3M_fat9M_16MB,USBMode=hwcdc,CDCOnBoot=cdc,PSRAM=opi`. Size: app **1,993,184 B** (63% of 3 MB), static RAM 107,904 B (32%). Local helper: `tools/Build-Incremental-Ws2ch.ps1`.
- Dashboard: edit `dashboard_source.html` → `python tools/build_dashboard.py` (embedded gzip hard cap **100,000 B**, currently **99,747 B**) → regenerates `index_html.h` / `ui_css.h`.
- Android: `android-ble/android-src/build_apk.ps1` (Gradle 8.14, JDK 17, Android SDK 35). It first runs `android-ble/web/_make_ble_android_page.py` to generate `app/src/main/assets/ble_control.html`.

---

## Checksums (`S3-2can-V1.0`, 2026‑12‑27)

| File | Bytes | SHA‑256 |
| --- | ---: | --- |
| `release/JIANG-2CAN-S3-2CAN-V1.0.zip` | 17,067,930 | `247bd60350ceb4334040520a786854e95c02d84d47e24c3e16478ceb4c885a3b` |
| `firmware/app.bin` | 1,993,184 | `961339edb679bbfcf980f6b76c295da2da03fc297377c1e4d344c903770fa9c3` |
| `firmware/merged.bin` | 16,777,216 | `f3197ddc92a1039218dd0ac056903e2ee343bd534ab3a5495f904dbde28ceccd` |
| `Android/JIANG-2CAN-BLE控制-Android-v1.0.apk` | 147,373 | `b3b75774b0acb737d001585bf66cea60f01c6bc8f06a3bf391683b4cfb69d32c` |
| `JIANG-2CAN-BLE-ios-devkit.zip` | 560,320 | `c90e5c1587fefb7593c8c03493e251354c35c1d64ad93fb35c301351164b564e` |

---

## Known limits / not verified

- **Not flashed on hardware**: this build (2026‑12‑27) was compiled, packaged and hash-checked while the board was not connected; no bench / in-car validation yet.
- **Android app**: only exercised in an Android 15 emulator (WebView 124) for install / page load / scroll and JS syntax; real-device BLE pairing, reconnect, MTU chunks and long polling were not tested.
- **iOS**: dev kit only (no IPA); build on macOS per the README; not tested on device.
- **2CAN hardware**: only two of the three X179 buses can be connected at a time (per chosen topology).
- **TLSSC** requires the pair (Banned car + TLSSC Restore); single-side enable returns 409 and is not injected.
- **BLE**: no OTA over BLE; firmware stays around 30–40 KB higher in heap while the BLE API is active.

---

## License

GNU General Public License v3.0 — see [`LICENSE.txt`](LICENSE.txt). This branch is a derivative work of the upstream projects above and is released under the same license.
