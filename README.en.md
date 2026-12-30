<a name="top"></a>
<p align="center">
  <img src="docs/images/p4-can.svg" width="100%" alt="waveshare-P4-EAP-Ultra · Waveshare ESP32-P4 triple CAN controller" />
</p>

<p align="center"><a href="README.md">简体中文</a>　<b>English</b> &nbsp; │ &nbsp; <a href="#2-supported-hardware">Boards</a> &nbsp; · &nbsp; <a href="#5-quick-start-flashing">Flashing</a> &nbsp; · &nbsp; <a href="#3-feature-list">Features</a> &nbsp; · &nbsp; <a href="https://github.com/zeenwee/waveshare-P4-EAP-Ultra/releases/download/v2.0-20261230/P4-3CAN-User-Manual-V2.0.pdf">Manual</a> &nbsp; · &nbsp; <a href="#9-documentation">Docs</a></p>

## P4 triple CAN · Firmware and downloads

All three CAN buses on the Waveshare ESP32-P4 default to 500 kbit/s. Choose one of the two firmware images by board and flash size.

| Board | Image | Flash |
| :--- | :--- | :--- |
| **ETH-M** | `rev3-c5` | 32&nbsp;MB |
| **Wi-Fi C5** | `rev3-c5` | 32&nbsp;MB |
| **Wi-Fi C6** | `rev3` | 16&nbsp;MB |

**[P4 firmware V2.0 ZIP](https://github.com/zeenwee/waveshare-P4-EAP-Ultra/releases/download/v2.0-20261230/P4-3CAN-ETH-WIFI-V2.0.zip)** · [Release notes](https://github.com/zeenwee/waveshare-P4-EAP-Ultra/releases/tag/v2.0-20261230) · [Checksums](https://github.com/zeenwee/waveshare-P4-EAP-Ultra/releases/download/v2.0-20261230/SHA256SUMS.txt) · [Build info](release/P4-3CAN-ETH-WIFI-V2.0/build-info.json)

**P4 Bluetooth** · [Android APK](https://github.com/zeenwee/waveshare-P4-EAP-Ultra/releases/download/v2.0-20261230/P4-3CAN-BLE-Control-Android-v1.0.apk) · [Unsigned iOS IPA](https://github.com/zeenwee/waveshare-P4-EAP-Ultra/releases/download/v2.0-20261230/P4-3CAN-BLE-Control-iOS-v1.0-unsigned.ipa) · [Web Bluetooth](https://github.com/zeenwee/waveshare-P4-EAP-Ultra/releases/download/v2.0-20261230/P4-3CAN-BLE-Control-Web.html)

The C5 and C6 boards advertise as `JIANG-P4-3can`. Use the web dashboard over Ethernet on ETH-M.

## S3 dual CAN · iPhone app

**[2CAN Bluetooth Control 1.0 (2)](https://github.com/zeenwee/waveshare-P4-EAP-Ultra/releases/tag/t2can-ios-v1.0-2)** is for ESP32-S3 boards advertising as `JIANG-2CAN`. This build restores scrolling in vehicle setup and settings, and reconnects automatically after an unexpected disconnect.

**[Unsigned 2CAN IPA](https://github.com/zeenwee/waveshare-P4-EAP-Ultra/releases/download/t2can-ios-v1.0-2/T2BLEControl-1.0-2-Release-unsigned.ipa)** · [Source ZIP](https://github.com/zeenwee/waveshare-P4-EAP-Ultra/releases/download/t2can-ios-v1.0-2/T2BLEControl-1.0-2-ios.zip) · [Xcode](ios/T2BLEControl) · [Checksums](https://github.com/zeenwee/waveshare-P4-EAP-Ultra/releases/download/t2can-ios-v1.0-2/SHA256SUMS.txt)

Both IPAs require signing and iOS 15.0 or later on iPhone. The 2CAN app passed [simulator tests](ios/T2BLEControl/Verification/验收记录.md). Physical BLE testing is pending.

<details>
<summary>View 2CAN simulator screenshots and scroll tests</summary>

<p align="center">
  <img src="ios/T2BLEControl/Verification/Mock/sim-mock-swipe-setup-end.png" width="26%" alt="Bottom of vehicle setup" />
  <img src="ios/T2BLEControl/Verification/Mock/sim-mock-home.png" width="26%" alt="2CAN home" />
  <img src="ios/T2BLEControl/Verification/Mock/sim-mock-swipe-settings-end.png" width="26%" alt="Settings after scrolling" />
</p>

On the iPhone 17 simulator with mock BLE responses, vehicle setup scrolled to the bottom and one swipe moved the settings page by 449 CSS pixels.

</details>

> [!WARNING]
> This project rewrites vehicle CAN frames. Use it for personal research only, with the vehicle stationary in a closed area under safe conditions. Do not test strobes, automatic shifting, Away Park or summon unlock on public roads. Follow the vehicle’s own warnings and actual state. Use at your own risk.

## P4 dashboard

<p align="center"><img src="docs/images/p4-dashboard.png" width="100%" alt="P4 · Home / Features / Away Park / Capture / Settings" /></p>

<p align="center"><a href="docs/images/01-home.png">Home</a> &nbsp; · &nbsp; <a href="docs/images/02-more.png">Features</a> &nbsp; · &nbsp; <a href="docs/images/03-away-park.png">Away Park</a> &nbsp; · &nbsp; <a href="docs/images/04-capture.png">Capture</a> &nbsp; · &nbsp; <a href="docs/images/05-settings.png">Settings</a><br/><sub>Select a page name for the full screenshot. The offline preview uses simulated data.</sub></p>

<details>
<summary><b>Browse the P4 technical reference</b></summary>

- [1. What this firmware is](#1-what-this-firmware-is)
- [2. Supported hardware](#2-supported-hardware)
- [3. Feature list](#3-feature-list)
  - [3.1 Triple CAN & vehicle profile](#31-triple-can--vehicle-profile)
  - [3.2 Driver-assist core](#32-driver-assist-core)
  - [3.3 NAG suppression](#33-nag-suppression)
  - [3.4 Away Park (dedicated control page)](#34-away-park-dedicated-control-page)
  - [3.5 Lighting](#35-lighting)
  - [3.6 Auto gear shift](#36-auto-gear-shift)
  - [3.7 Capture, diagnostics & vehicle power management](#37-capture-diagnostics--vehicle-power-management)
  - [3.8 Connectivity, settings & maintenance](#38-connectivity-settings--maintenance)
- [4. Architecture](#4-architecture)
- [5. Quick start (flashing)](#5-quick-start-flashing)
- [6. Client apps](#6-client-apps)
- [7. Repository layout](#7-repository-layout)
- [8. Build & offline tests](#8-build--offline-tests)
- [9. Documentation](#9-documentation)
- [10. Known limitations & unverified items](#10-known-limitations--unverified-items)
- [11. Credits & license](#11-credits--license)
- [12. Repository stats](#12-repository-stats)

</details>

---

## 1. What this firmware is

- **One firmware, three boards**: the single sketch `P4-CAN-Universal-v3.29.3` builds two variants — `rev3-c5` (ESP32-P4-ETH-M Ethernet board / C5 Wi-Fi board, 32 MB flash) and `rev3` (C6 Wi-Fi board, 16 MB flash). The board type is detected at boot and cached in NVS for instant subsequent boots; override or re-probe with `/api/system/board?force=1|2|3|0`.
  - **Probe order**: PHY probe (MDIO bit-bang reading the IP101 PHY ID) → otherwise ESP-Hosted probe (40 MHz for C6 first, 20 MHz for C5 second; the co-processor target name tells C5 from C6).
- **Three CAN buses**: Body (CAN1) / Chassis (CAN2) / Party (CAN3), 500 kbit/s by default, factory-default pins **TX 2/3/4 · RX 20/21/22**; editable in *Settings → Pin editor* or with one-click auto-detection.
- **Stack**: ESP32-P4 (rev3.x) + 32 MB / 16 MB flash; Arduino sketch (`.ino` + 118 headers); the web dashboard is baked into a single HTML header; Wi-Fi / BLE run through ESP-Hosted (C5/C6 co-processor).
- **Version strings**: firmware version `P4-3CAN-ETH-V1.1`, release package name `P4-3CAN-ETH-WIFI-V2.0` (the top bar shows `P4-3CAN-ETH-WIFI-V2.0`); build ID looks like `B20261230_100238_814_4c29cc1e6168-rev3-c5` (date_time + source digest + variant), queryable via `GET /api/system/build`.
- **Upstream & license**: derived from [`ldchenzee/P4CAN-PureEdition`](https://github.com/ldchenzee/P4CAN-PureEdition) (v3.29.3, upstream `06066060606060/P4can-universal-unlock`); Away Park ported from the B1 automatic flow of `P4CAN-AwayPark`; license **GPL-3.0** (see [`LICENSE.txt`](LICENSE.txt)).
- **Repository history**: renamed from `zeenwee/waveshare-2plus1can-EAP` (originally the ESP32-S3 two-board firmware `T2CAN-Universal-v3.30.3-LP_YL.ino`). Since 2026-12-30 `main` carries the ESP32-P4 three-CAN firmware; the old S3 code is kept in branch `legacy-s3` and tag `legacy-s3-final`, and the old release `v3.30.3-ws2ch.12` plus old issues are left untouched.

---

## 2. Supported hardware

| Board | Network | Default CAN pins (Body / Chassis / Party) | Flash | Notes |
| --- | --- | --- | --- | --- |
| **ESP32-P4-ETH-M** (`rev3-c5`) | On-board IP101 Ethernet (RJ45) | TX 2/3/4 · RX 20/21/22 | 32 MB | DHCP; no lease in 15 s → fixed direct link `192.168.77.1/30`; no Wi-Fi / BLE |
| **ESP32-P4-WIFI6-DB (C5)** (`rev3-c5`) | Wi-Fi AP + Wi-Fi repeater + BLE | TX 2/3/4 · RX 20/21/22 | 32 MB | ESP-Hosted C5 at 20 MHz SDIO; hotspot / repeater / domain filter / S3XY BLE / BLE control |
| **ESP32-P4-WIFI6-DB (C6)** (`rev3`) | Wi-Fi AP + Wi-Fi repeater + BLE | TX 2/3/4 · RX 20/21/22 | 16 MB | ESP-Hosted C6 at 40 MHz SDIO; same features as C5 (partition `app3M_fat9M_16MB`, OTA included) |

Shared pin usage: USB/CDC 24, 25; ETH-M also uses 31 (MDC) / 52 (MDIO) / 51 (RST); Wi-Fi boards also use 14–19 (SDIO), 54 (RST), 6 (C6 BOOT). The selectable pins in the *Pin editor* follow the detected board type.

---

## 3. Feature list

### 3.1 Triple CAN & vehicle profile

- **Three independent CAN buses** (Body / Chassis / Party) at 500 kbit/s by default; per-bus RX counters, traffic age, TX accepted / rejected and bus-off counters shown live.
- **Automatic vehicle-profile detection on first setup**: passive frame sniffing distinguishes **Model Y L (6-seat, 2025+) / Model Y Juniper / Model Y Legacy / Model 3 Highland / Model 3 Legacy**. When confident, the profile is pre-selected and auto-saved after a 6-second countdown; otherwise pick it manually. Detection only listens — it never transmits.
- The profile decides **CAN routing, available features and the default turn-stalk mode**; stalk / no-stalk is selectable.
- **Auto-detect CAN pins for all three buses** (~20 s with progress bar; reads pin voltages only, never transmits).
- **Home — vehicle status**: speed, gear, state of charge, range, controller temperature, uptime.
- **Battery health**: current full-pack capacity / initial full-pack capacity / health (initial capacity auto-matches Tesla packs and can be edited).

### 3.2 Driver-assist core

| Feature | Description |
| --- | --- |
| Enhanced Autopilot | Enables Enhanced Autopilot / restores capability (controlled vehicles only); turns on the "optimised restart" companion automatically |
| Auto lane change | Completes the lane change automatically after the turn signal is triggered under AP |
| No-confirm lane change | Executes AP/NOA-suggested lane changes immediately without driver confirmation |
| Cancel lane change reminder | Press the driver-door button to cancel a lane change in progress |
| Traffic-light stop-go | Stops and waits at intersections / stop signs and proceeds on green; optional "disable on highway"; includes takeover state and gating stats |
| Summon unlock | Lifts the 15 m phone-summon limit (replies on the same bus the 0x3DB came from; requires Enhanced Autopilot; risky — open areas only) |
| Disable driver monitor | Turns off the cabin-camera driver monitor 0–30 s after AP/FSD engages |
| Disable vision speed control | Stops automatically slowing down for speed-limit signs |
| ISA alert suppression | Silences the ISA speed-limit chime while AP is active only |
| Hide FSD UI / entitlement rewrite | Shows the vehicle UI entitlement as EAP-only or FSD (rewrites the level only) |
| FSD visualisation | 0x3FD echo rewrite (LAB, off by default, requires the lab menu) |
| Service mode | Manual one-shot service command |

### 3.3 NAG suppression

- **Three NAG methods**: torque echo / TSL9 scroll wheel / torque + scroll wheel.
- **TSL9 wheel**: wheel position (left wheel · volume / right wheel · speed) and pulse order (plus-then-minus / minus-then-plus).
- **Four torque suppression modes**:
  - **A (most conservative)**: fixed small torque (default +1.80 Nm), one rewritten frame per stock 0x370 frame.
  - **B (pulsed)**: four torque steps rotating every 200 ms, sent inside the `BURST` window and paused for `PAUSE` (50–10000 ms / 0–10000 ms).
  - **C (sweep)**: random walk between +1.50 and +1.80 Nm every 200 ms, sent continuously.
  - **H (recommended)**: human-hand-like waveform (wait → ramp-in → hold → ramp-out → refractory, peak 1.50–2.20 Nm).
- **Parameters**: HANDSON rate 0–100 %, pause while stopped (0 km/h), ignore AP state.
- **Diagnostics**: frames sent per AP session / max interval, last skip reason, TX gate block counters.

### 3.4 Away Park (dedicated control page)

Entered from the *More features → Away Park* card; a **dedicated control page** (pure CAN feature, supported on all three boards).

<p align="center"><img src="docs/images/03-away-park.png" width="300" alt="Away Park dedicated control page" /></p>

**6-step progress strip** (current step highlighted, per-step state on the right):

| Step | Content |
| --- | --- |
| 1 | Turn on the master switch (authorisation) |
| 2 | Pick a parking slot on the car screen · wait until the vehicle is ready |
| 3 | The board injects the safety-state frames |
| 4 | Open the door → get out and close all doors |
| 5 | All doors closed → countdown |
| 6 | Parking starts automatically → stop writing and restore the stock frames |

**Page elements**:

- **Master switch (top right)**: authorises only; turning it on never rewrites a frame by itself.
- **Flow control**: Abort / Reset.
- **Countdown after all doors close**: adjustable 3–60 s (default 20 s), saved on release and applied to the next session.
- **Slot confirmation & safety frames**: Slot selected / Inject now / Safety-frame test (ignores slot readiness, rewrites frames one by one following the stock frames and retries automatically).
- **Steering-wheel confirm key**: left key / right key / off — one press equals "slot selected".
- **Live telemetry**: parking progress, rewrite state, vehicle state, door state, frames sent / failed this session, last event (reason code).
- **Dual engines**: current fixed build / upstream baseline (switchable for comparison).

**Automatic flow**: authorise the master switch → select a slot on the car screen and wait until ready → the board replays safety-state frames following the stock frames (0x30A / 0x3A1 / 0x3C2 / 0x102 / 0x2E1, retrying on failure) → open the door, get out, close all doors → all doors closed and stable for 500 ms → countdown (default 20 s) → start-parking request is sent automatically → when parking completes or you press *Abort*, writing stops and the stock frames are restored.

**Safety boundaries**: any stage failure resets all state automatically (nothing stays latched) while keeping the master switch authorised; if injection does not finish within 120 s it cancels and restores; the frame counter does not mean the vehicle confirmed or granted permission — always trust the vehicle's own state, and test only in closed areas.

### 3.5 Lighting

| Feature | How to use |
| --- | --- |
| Force high beam | Push the stalk for high beam on / off |
| High-beam strobe | Pull / press the high-beam key three times to arm, once more to disarm; rhythm selectable (slow / …) |
| Horn strobe | Tap to flash twice, hold to keep flashing |
| Low-beam strobe | Low beams flash along with the high-beam strobe |
| Rear fog strobe | Long-press right wheel + scroll left wheel down; rear fog lamps flash 20 times |
| Dynamic brake lights | In gear D above 8 km/h, brake lights flash when braking; trigger level selectable (light / deep) |

### 3.6 Auto gear shift

- **Master switch** (requires a S3XY BLE device / button; the ETH-M board has no Bluetooth).
- **Safety conditions**: driver seat-belt required, allow shifting without holding the brake, shift-signal version (auto / V13·V14 / V12).
- **Basic settings**: brake-shift limit 0–255, shift speed limit 0–8 km/h, minimum interval 100–5000 ms, one-click *responsive* / *smooth* presets.
- **Triggers**:
  - Brake + steering wheel (D↔R angle default 45°; P-gear angle default 25°)
  - Obstacle signal (V13/V14 looks at Party in P; V12 uses ultrasonic + radar; distance presets selectable)
  - Scroll wheel (left / right wheel, four directions each mapped to none / D / R / P / toggle D/R)
- Success is judged only by the gear the vehicle reports, never by the request we sent.

### 3.7 Capture, diagnostics & vehicle power management

- **Capture**: Body / Chassis / Party selectable, 16384-frame ring buffer, start / stop / clear / download CSV (read-only).
- **Frame TX**: see whether each switch actually transmitted — `sent / blocked / config-only` plus explanation.
- **Device events**: in-RAM black box, up to 96 entries (cleared on reboot, no raw CAN frames), refresh / export CSV.
- **Vehicle power state machine (new 2026-12-30)**: a 7-state machine driven by `0x2E1` mux1 (UNKNOWN / INITIALIZING / ACTIVE / PREPARING_SLEEP / SLEEPING / WAKING / FAULT) plus a **unified TX permit** (only ACTIVE may transmit; the permit is revoked immediately when leaving ACTIVE) and a non-blocking flush of all three TX queues on leaving ACTIVE — addressing three issues of always-powered CAN adapters: infotainment reboots in Park, reboots when returning to the car after sleep, and repeated wake-ups after locking.
- **Diagnostic endpoints**: `/api/system/build`, `/api/system/stats`, `/api/system/board`, `/api/eap-norestart/stats`, `/api/features/status`, `/api/nag/config`, `/api/nag/stats`, `/api/away-park/stats`, `/api/away-park/config`, `/api/power/status`, `/api/summon-range-unlock/config`, `/api/profile/detect`, `/api/wifi/status`, `/api/ble/status`, and more.

### 3.8 Connectivity, settings & maintenance

- **Appearance**: light / dark theme.
- **Vehicle profile**: view current profile and 3-bus routing; change profile (re-enters the first-setup page).
- **Firmware OTA**: upload a `.bin` and flash (application partition only); shows build ID, build time, ELF fingerprint, UI fingerprint, last reset reason.
- **Ethernet (ETH-M)**: DHCP, 15 s fallback to direct `192.168.77.1`, network diagnostics, copy access URL.
- **Wi-Fi (Wi-Fi boards)**: hotspot default `JIANG-P4-3can` / password `12345678` / `192.168.4.1` (switchable to `100.100.1.1`), Wi-Fi repeater (AP+STA+NAPT), repeater domain filter / captive portal, connectivity-check replies, hotspot on by default.
- **Bluetooth (Wi-Fi boards)**: S3XY BLE; BLE control works independently of the hotspot (full control even if the hotspot fails); ships a BLE control page and an Android APK.
- **Pin editor**: visual editing of the three CAN TX/RX pins, auto-detect, save validation (TX≠RX, no pin reused across buses).
- **Low-power mode**: Wi-Fi power 8.5 / 19.5 dBm.
- **Device actions**: reboot / factory reset.
- **Mobile**: Android APK (native BLE bridge, foldable-friendly), BLE control web page (see [6. Client apps](#6-client-apps)).

**Factory defaults (since 2026-12-27)**: hotspot on (auto-off = 0), Bluetooth on, Enhanced Autopilot on, Away Park master switch on, steering-wheel confirm key on (swipe up), default profile Model Y Legacy (so a full flash no longer stops at the profile page).

---

## 4. Architecture

```mermaid
flowchart LR
    subgraph CAR["Vehicle CAN buses"]
        B0["BODY · CAN1"]
        B1["CHASSIS · CAN2"]
        B2["PARTY · CAN3"]
    end
    subgraph P4["ESP32-P4 · one firmware, auto board detect"]
        TWAI["3× TWAI<br/>default TX 2/3/4 · RX 20/21/22"]
        FSM["Vehicle power FSM<br/>0x2E1 mux1 · 7 states"]
        GATE["Unified TX permit<br/>ACTIVE only"]
        CORE["Control core<br/>EAP · NAG · Away Park · lighting · shift"]
        WEB["Web dashboard<br/>single-file HTML"]
        BLE["BLE control<br/>JSON line protocol"]
    end
    B0 <--> TWAI
    B1 <--> TWAI
    B2 <--> TWAI
    TWAI --> FSM --> GATE --> CORE
    CORE --> GATE
    WEB <--> CORE
    BLE <--> CORE
```

**Board detection**: PHY probe (IP101 → ETH-M) → ESP-Hosted probe (40 MHz C6 / 20 MHz C5) → NVS cache → override with `/api/system/board?force=`.

**Transmit path**: every control frame finally goes through `p4CanSendFrame / p4CanSendB`, which checks the power state machine's TX permit right before `twai_transmit_v2` and returns `ESP_ERR_INVALID_STATE` when blocked.

---

## 5. Quick start (flashing)

> [!CAUTION]
> These instructions apply only to P4 boards. Flashing the merged image clears NVS. Check your board variant and settings before flashing.

1. Download and extract [`release/P4-3CAN-ETH-WIFI-V2.0.zip`](https://github.com/zeenwee/waveshare-P4-EAP-Ultra/releases/download/v2.0-20261230/P4-3CAN-ETH-WIFI-V2.0.zip):

   | Path | Content |
   | --- | --- |
   | `firmware/rev3-c5/merged.bin` | Full 32 MB image for C5 Wi-Fi boards / ETH-M boards (bootloader + partition table + app) |
   | `firmware/rev3/merged.bin` | Full 16 MB image for C6 Wi-Fi boards |
   | `firmware/*/app.bin` | App partition only (for OTA, keeps NVS settings) |
   | `一键刷机.bat` / `tools/flash_auto.ps1` | One-click flasher (auto-detects port, verifies build ID / SHA-256 before writing) |
   | `Android/` | Android BLE control app |
   | `蓝牙控制页.html` | Browser-based BLE control page |
   | `测试说明.txt` / `SHA256SUMS.txt` / `build-info.json` | Test notes, checksums, build info |

2. On Windows **double-click `一键刷机.bat`** and pick the variant (c5 / c6 / eth) and port when prompted; or run it manually:

   ```powershell
   pwsh -File tools\flash_auto.ps1 -Variant c5 -Port COM7 -Firmware firmware\rev3-c5\merged.bin
   # -Variant: c5 / c6 / eth (-Firmware points to the matching merged.bin; use firmware\...\app.bin to flash the app only)
   ```

3. After the reboot, connect to the device:
   - Wi-Fi board: join hotspot **`JIANG-P4-3can`** (password `12345678`) and open **`http://192.168.4.1/`**
   - ETH-M board: connect an Ethernet cable and open `http://192.168.77.1/` (use the DHCP address if a router is present)
4. On first boot the vehicle profile is detected automatically; if confident it is saved after a 6 s countdown, otherwise pick it manually.

> ⚠️ **Flashing the full image (`merged.bin`) erases the NVS configuration** (profile falls back to Model Y Legacy, feature switches go back to factory defaults). Use OTA or flash `app.bin` only if you want to keep settings.
>
> The in-repo release package was built from the **2026-12-30 source**: C5 variant `B20261230_100238_814_4c29cc1e6168-rev3-c5`, C6 variant `B20261230_100418_100_4c29cc1e6168-rev3` (both include the vehicle power state machine). `build-info.json` records the build ID and source digest; `SHA256SUMS.txt` lists per-file checksums.

---

## 6. Client apps

The following clients and developer resources target P4 boards. For S3 dual CAN, see the [2CAN iOS project](ios/T2BLEControl).

| Platform | What to use | Notes |
| --- | --- | --- |
| **Android** | [`P4-3CAN-BLE控制-Android-v1.0.apk`](https://github.com/zeenwee/waveshare-P4-EAP-Ultra/releases/download/v2.0-20261230/P4-3CAN-BLE-Control-Android-v1.0.apk) | Native BLE bridge (WebView embedding the same control page); no hotspot needed, full feature set on launch; foldable-friendly; Android 8.0+ |
| **Android source** | [`android-apk/`](android-apk) | Android Studio project (pure Java: `MainActivity` / `BleManager` / `NativeBridge`), `build_apk.ps1` rebuilds in one step |
| **iOS** | [`P4-3CAN-BLE控制-iOS-v1.0-unsigned.ipa`](https://github.com/zeenwee/waveshare-P4-EAP-Ultra/releases/download/v2.0-20261230/P4-3CAN-BLE-Control-iOS-v1.0-unsigned.ipa) | Native BLE bridge (WKWebView embedding the same control page, `window.P4Native`); **iPhone · iOS 15.0+**; `P4-3CAN 蓝牙控制` v1.0 (bundle ID `com.p4can.blecontrol`); **unsigned Release build** — sideload with AltStore / Sideloadly / TrollStore (or 爱思助手 on Windows) |
| **Web BLE control page** | [`P4-3CAN-BLE控制页.html`](https://github.com/zeenwee/waveshare-P4-EAP-Ultra/releases/download/v2.0-20261230/P4-3CAN-BLE-Control-Web.html) | Web Bluetooth, no install: desktop Chrome / Edge; **on iPhone open it in the Bluefy browser** (iOS Safari / WKWebView has no Web Bluetooth) |
| **iOS dev kit** | [`share/p4-3can-ble-ios/`](share/p4-3can-ble-ios/README-苹果版开发说明.md) | BLE protocol, CoreBluetooth notes, WKWebView `window.P4Native` bridge contract, Android reference source, screenshots |

**P4 BLE protocol quick reference**

| Item | Value |
| --- | --- |
| Advertised name | `JIANG-P4-3can` |
| Service UUID | `6E400001-B5A3-F393-E0A9-E50E24DCCA9E` |
| RX (write, encrypted) | `6E400002-B5A3-F393-E0A9-E50E24DCCA9E` |
| TX (Notify) | `6E400003-B5A3-F393-E0A9-E50E24DCCA9E` |
| Request / response | One JSON line `{"id":1,"method":"GET","path":"/api/..."}` + `\n` → `{"id":1,"ok":true,"status":200,"body":…}` + `\n` (20-byte chunks, notifications reassembled per line) |
| Limits | `/api/` paths only; OTA upload `/update` does not go over BLE (use USB or the hotspot web page) |

---

## 7. Repository layout

```
P4-CAN-Universal-v3.29.3/        firmware source (Arduino sketch: .ino + 118 headers)
  ├─ vehicle_power_fsm_pure.h    vehicle power state machine (pure logic, 7 states)
  ├─ vehicle_power_gate.h        unified TX permit (atomic permit + blocked counters)
  ├─ vehicle_power_runtime.h     0x2E1 observation / periodic tick / TX queue flush / /api/power/status
  ├─ away_park_pure.h            Away Park pure logic (0x293 / 0x24E / 0x399 parsing, phase state machine)
  ├─ away_park_simulation_pure.h Away Park safety-frame rewriting (0x30A / 0x3A1 / 0x3C2 / 0x102 / 0x2E1)
  ├─ dashboard_source.html       web dashboard source (baked into index_html.h at build time)
  └─ tools/build_dashboard.py    dashboard baking script
build.ps1                        build script (arduino-cli, see section 8)
tools/                           build identity / flasher / offline preview / BLE CLI / stats updater / host tests (host_tests/)
docs/                            documentation (user manual PDF/HTML, Away Park baseline, power FSM, profile detection, investigations)
  ├─ images/                     README screenshots, badges and stats charts (stats-zh.svg / stats-en.svg)
  ├─ stats/history.json          daily history of views and stars (data source for the charts)
  └─ DEVLOG-README.md            full development log (the original README, 39 sections)
.github/workflows/               daily stats chart refresh (update-stats.yml)
preview/                         offline preview HTML (ui-preview.html, open in a browser) and older screenshots
share/                           BLE control page / iOS dev kit / Android source copy / dev-kit zip
ios/T2BLEControl/                S3 dual CAN iOS app (Xcode project, tests and verification notes)
android-apk/                     Android BLE control app source (pure Java; open in Android Studio)
capture/                         real-vehicle capture data (CSV) and references (DBC / signal tables)
release/                         latest release package (C5 + C6), Android APK / iOS IPA, BLE control page
```

---

## 8. Build & offline tests

Requirements: `arduino-cli 1.6.0` + ESP32 Arduino Core `3.3.12`, placed in a `toolchain/` directory **next to the repository root** (`toolchain/arduino-cli.exe` and `toolchain/arduino15/`, see the top of `build.ps1`); plus a local `python`.

```powershell
# C5 variant (ETH-M 32MB / Wi-Fi C5 32MB) -> build\local\rev3-c5\
pwsh -File build.ps1 -SiliconRevision rev3 -HostedSlave c5

# C6 variant (Wi-Fi C6 16MB) -> build\local\rev3\
pwsh -File build.ps1 -SiliconRevision rev3 -HostedSlave c6

# Host-side offline tests (no board needed: pure C++ logic + structural guards + JS / pin checks)
pwsh -File tools\host_tests\run_host_tests.ps1
```

Last verification (2026-12-30, measured):

| Item | Result |
| --- | --- |
| Host offline tests | **9069 checks / 0 failures** (power FSM 7387, runtime 916, CAN structural guards 117, awaypark 214, blackbox 122, vehicle-detect 45, fsd 46, replay 159, dashboard 28 states, Settings 9, Pins 26) |
| C5 build | `B20261230_100238_814_4c29cc1e6168-rev3-c5` — app 1,647,680 B, flash 34 %, RAM 100,488 B / 30 % |
| C6 build | `B20261230_100418_100_4c29cc1e6168-rev3` — app 1,647,664 B, flash 52 %, RAM 100,488 B / 30 % |
| Flashing | C5 variant was flashed as a full image into an ESP32-P4 rev v3.2 / 32 MB C5 board (COM7), hash verified; **not yet tested in a vehicle** |

After changing the UI you can review it in the offline preview without flashing:

```powershell
python tools\make_offline_preview.py   # dashboard_source.html -> preview\ui-preview.html (mock /api/*)
```

---

## 9. Documentation

Most documents are written in Chinese (the project's working language).

| Document | Content |
| --- | --- |
| [`docs/P4-3CAN-ETH-WIFI-V2.0-功能说明书.pdf`](docs/P4-3CAN-ETH-WIFI-V2.0-功能说明书.pdf) / [`.html`](docs/P4-3CAN-ETH-WIFI-V2.0-功能说明书.html) | **User manual / full feature manual**: every page, button, switch and input explained item by item (15 sections) |
| [`docs/DEVLOG-README.md`](docs/DEVLOG-README.md) | Full development log (39 sections: board detection, networking, Away Park, NAG, lighting, auto shift, OTA, power FSM …) |
| [`docs/away-park-upstream-baseline.md`](docs/away-park-upstream-baseline.md) | Away Park dual engines (current build vs upstream baseline) and capture verification notes |
| [`docs/vehicle-power-state-machine-20261230.md`](docs/vehicle-power-state-machine-20261230.md) | Vehicle power state machine: problem analysis, file table, old vs new behaviour, sequence diagram, risks and rollback |
| [`docs/车型自动识别方案.md`](docs/车型自动识别方案.md) | Automatic vehicle-profile detection (passive evidence, confidence, auto-apply rules) |
| [`docs/canb-busoff-0x331-investigation-20261230.md`](docs/canb-busoff-0x331-investigation-20261230.md) | Investigation of 0x331 and Chassis-bus bus-off |
| [`share/p4-3can-ble-ios/README-苹果版开发说明.md`](share/p4-3can-ble-ios/README-苹果版开发说明.md) | iOS development notes: BLE protocol, CoreBluetooth points, WKWebView bridge contract |
| [`preview/ui-preview.html`](preview/ui-preview.html) | Offline preview (mock endpoints, double-click to open) |

---

## 10. Known limitations & unverified items

These limitations apply to P4 firmware and clients. See the [2CAN verification notes](ios/T2BLEControl/Verification/验收记录.md) for the S3 dual CAN app.

- **Vehicle power state machine (2026-12-30)**: passed host offline tests (7387 checks), built for both variants and flashed into a C5 board, **not yet verified in a vehicle**. The `0x2E1` field layout comes from a public reference DBC in the repo (`capture/ref/Model3CAN.dbc`). If the vehicle does not send mux1 or sends values outside the table, the state machine stays in UNKNOWN / FAULT (which **blocks all extra transmission**).
- **Away Park**: the flow has been tested and capture-verified on some vehicles (Model Y Legacy); when the vehicle's `0x24E` slot frames are all zero, the firmware falls back to the `0x399 ready` bit. Behaviour may differ across models / infotainment versions; the 0x3A1 seed and paging are auto-detected.
- **`0x331`**: sleep / wake replay timing depends on the infotainment version — verify in a vehicle; the P0-1 item (no bus-off fuse for 0x331) is not fixed yet.
- **ETH-M board**: no Wi-Fi / Bluetooth; `/api/wifi/*` and `/api/s3xy/*` reply with compatibility stubs (writes return 409), and Bluetooth-dependent features (auto gear shift, S3XY) are unavailable.
- **iOS**: the IPA is an unsigned Release build (no TestFlight link), so it must be self-signed before installing (AltStore / Sideloadly / TrollStore, or 爱思助手 on Windows); requires **iPhone · iOS 15.0+** (not adapted for iPad). Alternatively keep using the web BLE page in the Bluefy browser.
- **P4 screenshots**: all come from the in-repo offline preview (mock data), not from a live vehicle.
- Defaults, API fields and the reason-code table are documented in the user manual and the development log.

---

## 11. Credits & license

- Upstream projects: [`ldchenzee/P4CAN-PureEdition`](https://github.com/ldchenzee/P4CAN-PureEdition) (v3.29.3), `06066060606060/P4can-universal-unlock`, `P4CAN-AwayPark`.
- Hardware: Waveshare ESP32-P4-ETH-M / ESP32-P4-WIFI6-DB (C5 / C6).
- License: **GNU General Public License v3.0** ([`LICENSE.txt`](LICENSE.txt)). This repository is a derivative work and is released under GPL-3.0 as well; redistribution or modification must comply with GPL-3.0 (keep copyright notices, provide sources, same license).
- This project is for personal study and research only, with no warranty of any kind; any direct or indirect loss from its use is the user's own responsibility.

---

## 12. Repository stats

<p align="center"><img src="docs/images/stats-en.svg" width="880" alt="Repository stats: 14-day view trend and cumulative star trend" /></p>

<p align="center"><sub>Views come from the GitHub Traffic API (rolling 14-day window, accumulated day by day); stars come from the GitHub Stargazers API.<br />
Charts are refreshed daily by <code>.github/workflows/update-stats.yml</code> (script <code>tools/update_stats.py</code>, data in <code>docs/stats/history.json</code>).</sub></p>


<p align="center"><a href="#top">Back to top ↑</a></p>
