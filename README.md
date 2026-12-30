<h1 align="center">JIANG-2CAN · S3-2CAN-V1.0</h1>

<p align="center"><b>Waveshare ESP32&#8209;S3&#8209;CAN&#8209;2CH 双路 CAN 通用固件</b><br />
网页面板（内嵌单文件）&nbsp;·&nbsp;BLE 控制（NUS / Android App / iOS 开发资料）</p>

<p align="center">
  <img src="https://img.shields.io/badge/Firmware-S3--2can--V1.0-0a7d32" alt="Firmware S3-2can-V1.0" />
  <img src="https://img.shields.io/badge/Platform-ESP32--S3--CAN--2CH-1f6feb" alt="ESP32-S3-CAN-2CH" />
  <img src="https://img.shields.io/badge/CAN-2×%20500%20kbit%2Fs-b45309" alt="2× CAN 500 kbit/s" />
  <img src="https://img.shields.io/badge/License-GPL--3.0-6e7781" alt="License GPL-3.0" />
</p>

> **分支说明**：本分支 `s3-2can` 是 **ESP32‑S3 双路 CAN（2CAN）** 版本 —— 固件版本串 `S3-2can-V1.0`，发布包 `JIANG-2CAN-S3-2CAN-V1.0`（2026‑12‑27 构建）。
> 本仓库的 `main` 分支是 **ESP32‑P4 三路 CAN** 版本（`P4-3CAN-ETH-WIFI-V2.0`），`legacy-s3` 分支是更早的 **S3 双板（2+1 CAN）** 版本。
> 版本文档与下载都在本分支：`release/`、`android-ble/`、`share/2can-ble-ios/`、`docs/`。

> ⚠️ **免责声明**：本项目涉及车辆 CAN 总线改写与驾驶相关功能，**仅限封闭场地、车辆静止且安全条件满足时个人学习研究使用**。
> 一切以车辆原厂提示与实际状态为准，使用风险自负；请勿在公共道路上测试爆闪、召唤解锁等功能。

---

## 📥 下载

| 我要… | 文件 / 入口 |
| --- | --- |
| 📦 **固件发布包**（一键刷机包：整片镜像 + app.bin + esptool + Android APK + 使用说明） | [`JIANG-2CAN-S3-2CAN-V1.0.zip`](release/JIANG-2CAN-S3-2CAN-V1.0.zip)（17.1 MB） · [Release 页](https://github.com/zeenwee/waveshare-P4-EAP-Ultra/releases/tag/s3-2can-v1.0) |
| 📱 **Android App**（蓝牙控制，无需热点） | [`JIANG-2CAN-BLE控制-Android-v1.0.apk`](release/JIANG-2CAN-BLE控制-Android-v1.0.apk)（144 KB） |
| 🧩 **Android 工程源码** | [`android-ble/`](android-ble)（Android Studio 可直接打开，纯 Java） |
| 🍎 **iOS 开发资料**（CoreBluetooth + WKWebView 桥接约定 + devkit） | [`share/2can-ble-ios/`](share/2can-ble-ios) · [`JIANG-2CAN-BLE-ios-devkit.zip`](release/JIANG-2CAN-BLE-ios-devkit.zip)（547 KB） |
| 📖 **使用说明 / 刷机说明** | [`使用说明.txt`](release/JIANG-2CAN-S3-2CAN-V1.0/使用说明.txt) · [`docs/BUILD.md`](docs/BUILD.md) · [`docs/WIRING_X179.md`](docs/WIRING_X179.md) |
| 🧾 **校验信息** | [`SHA256SUMS.txt`](release/JIANG-2CAN-S3-2CAN-V1.0/SHA256SUMS.txt) · [`build-info.json`](release/JIANG-2CAN-S3-2CAN-V1.0/build-info.json) · [`release/SHA256SUMS.txt`](release/SHA256SUMS.txt) |

> GitHub Release 附件名用 ASCII（中文文件名会被替换成 `.`）；仓库内保留原文件名。

---

## 一、这是什么

- **一块板，两路 CAN**：Waveshare **ESP32‑S3‑CAN‑2CH / ‑2CH‑U**（ESP32‑S3R8，16 MB Flash + 8 MB OPI PSRAM）。
- **两个 CAN 控制器、两路终端**：

  | 固件槽位 | 控制器 | 板载端子 | 引脚 |
  | --- | --- | --- | --- |
  | **CAN A** | XL2515QF20（MCP2515 兼容，16 MHz，SPI） | `CAN_2` | SCLK 21 · MOSI 41 · MISO 42 · CS 17（INT 18 未用，驱动轮询状态寄存器） |
  | **CAN B** | ESP32‑S3 内置 TWAI | `CAN_1` | TX 15 · RX 16 |

  两路都 500 kbit/s；X179 接法见 [`docs/WIRING_X179.md`](docs/WIRING_X179.md)。
- **第一次启动先选车型**：面板自动进入「配置模式」向导 —— 选车型（Model S/X MCU2 HW3、Model Y L、Model Y Juniper、Model Y 旧款、Model 3 Highland、Model 3 旧款），再选实际接线的 CAN 连接方式（车身 + 底盘 / PARTY + 底盘 / 仅 PARTY；Model Y L、Model S/X 固定 PARTY + VH）。保存后固件**先停 CAN、写 NVS、回包，再重启**生效；配置模式期间 CAN 发送保持关闭。
- **两种连接方式，同一套 API**：
  - **Wi‑Fi 热点**：默认热点 `JIANG-2CAN` / 密码 `12345678`，浏览器打开 `http://192.168.4.1/`；也可连入已有 2.4 GHz 网络（热点 / 路由器 / 手机热点）。
  - **BLE 控制（不需要热点）**：NUS GATT 服务 `6E400001-B5A3-F393-E0A9-E50E24DCCA9E`（RX `…002` 写 / TX `…003` Notify），广播名 `JIANG-2CAN`；一行 JSON 请求/响应，**复用固件里全部 `/api/` 路由**（`/update` 固件上传除外）。
- **技术栈**：Arduino sketch 形态（`.ino` + 头文件）；面板为单文件 HTML（`dashboard_source.html` → 构建成 `index_html.h` gzip 内嵌，主题 CSS 外置 `ui_css.h`）。
- **版本串**：`S3-2can-V1.0`；`GET /api/system/build` 可查构建时间与 SHA‑256。`build-info.json` 里构建时间为 `Dec 27 2026 00:16:48`。
- **上游**：源码基于 [`HalfBilt/t2can-waveshare-2ch`](https://github.com/HalfBilt/t2can-waveshare-2ch)（T2CAN Universal v3.30.3，上游 [`06066060606060/t2can-universal-unlock`](https://github.com/06066060606060/t2can-universal-unlock) v3.30.3）继续开发；0x331 无重启补发思路来自 [`baicyber/t2can-no-reboot`](https://github.com/baicyber/t2can-no-reboot)。

---

## 二、功能清单

- **驾驶辅助 / 智驾**
  - **NAG 提醒抑制**（扭矩回显多模式 + 模式 H 参数）
  - **自动转向灯**（NOA 变道自动开灯）
  - **TLSSC 红绿灯 / 停车标志控制** —— **成对门控**：必须同时打开「封禁车辆（Banned car）」+「恢复 TLSSC（TLSSC Restore）」，才允许打开 TLSSC 开关并注入 `0x3FD` mux0 bit38/39；关掉「恢复 TLSSC」会自动关 TLSSC 并落盘（单独开会引起车机反复重启）
  - **0x331 补发（无感补发 / EAP no-reboot）**：缓存原车 0x331 并在 P 档空闲、非 AP、非召唤、车辆醒着时补发（boot/wake prime + 限速窗口，NVS 持久化）；`/api/eap-norestart/*`
  - **FSD 可视化**（`0x3FD` mux0 bit46）＋ **注入策略**（默认 **AP 优先**，可选常开 / 关闭；含 abort 熔断与疑似锁死判定），**Lane Graph**（`0x3FD` mux1 bit45，默认关）
  - **FSD 权益隐藏**（改写 `0x331` 权益码）、**召唤解锁**、**R79 模式 / R79 AP 控制**、启用自动变道 / 非高速 ALC / 免确认变道、连续 AP（实验性）
- **车身与舒适**：灯光（AP 强制远光、大灯爆闪、后雾灯爆闪、近光跟随、鸣笛爆闪）、电池预热、关闭驾驶员监控、ISA 提醒抑制、视觉限速控制、加速响应、AP 加速 / 能量回收、国家 / 地图、车门按键取消变道
- **设备与运维**：S3XY 蓝牙按键、CAN 研究记录（抓包导出）、诊断 / 恢复、固件更新（OTA，走 Wi‑Fi / USB）、无线连接（AP / STA + Wi‑Fi 在线时长窗口）、外观 / 主题、数据刷新间隔、服务模式、单 CAN 模式（CAN A 缺席语义）
- **控制端**：内嵌网页面板（中文）、**Android App**（原生 BLE 桥）、**iOS 开发资料**（CoreBluetooth + WKWebView 桥）、Web 蓝牙页（Chrome / Edge，iPhone 可用 Bluefy）

---

## 三、刷机（一键）

1. 用**能传数据**的 USB‑C 线把板子插到电脑。
2. 解压 `JIANG-2CAN-S3-2CAN-V1.0.zip`，双击 `一键刷机.bat`：脚本自动枚举串口 → 识别 ESP32‑S3 → 整片写入 `firmware/merged.bin`（地址 `0x0`，**会清空 NVS**，约 30–60 秒）。
3. 刷完重启：手机 / 电脑连热点 `JIANG-2CAN`（`12345678`）→ 打开 `http://192.168.4.1/` → 按向导选车型与 CAN 拓扑 → 保存并重启。

只刷 APP 保留设置（地址 `0x10000`）：

```text
tools\esptool.exe --port COMx --baud 921600 write-flash --flash-mode dio --flash-freq 80m --flash-size 16MB 0x10000 firmware\app.bin
```

分区：16 MB Flash，`app3M_fat9M_16MB`；bootloader `0x0`、partitions `0x8000`、boot_app0 `0xe000`、app0 `0x10000`、NVS `0x9000`（`0x5000`）。

---

## 四、蓝牙控制（Android App / iOS）

- **Android**：安装 `JIANG-2CAN-BLE控制-Android-v1.0.apk`（包名 `com.t2can.blecontrol`，`minSdk 26` / Android 8.0+，`targetSdk 35`）→ 打开后点右下角「连接蓝牙」→ 扫描 `JIANG-2CAN` → 首次在系统弹窗点配对 → 连上后页面自动刷新，功能与热点网页一致。
  - 保存车型 / 重启 / 恢复出厂：固件在 BLE 下**先把 `{"ok":true,"rebooting":true}` 发出去、再重启**；App 断线后自动重连，重连后页面自动刷新，不需要手点「重连」。
  - 蓝牙不支持固件 OTA（`/update` 走 HTTP），升级固件用 USB 或热点网页。
- **BLE 协议**：见 [`share/2can-ble-ios/README-苹果版开发说明.md`](share/2can-ble-ios/README-苹果版开发说明.md) 第 2 节；常用状态接口 `GET /api/ble/status`，清绑定 `POST /api/ble/forget`。
  - 请求：`{"id":1,"method":"GET","path":"/api/system/build"}`（`\n` 结尾；也支持 `GET /api/...` 简写；`body` 传表单串）
  - 响应：`{"id":1,"ok":true,"status":200,"body":{…}}`（大响应按 MTU 分片 Notify，拼到 `\n` 再解析）
  - 写入固定 20 字节分片；RX 写入要求加密（Just Works + LE Secure Connections + Bonding，绑定存 NVS）
- **iOS**：本仓库提供开发资料与页面（`share/2can-ble-ios/`），**没有打包 IPA**；`ble_control.html` 已注入原生桥脚本（`window.T2Native`），Mac 上按 README 实现 CoreBluetooth + WKWebView 即可。临时可用 Web 蓝牙页 `share/2can-ble-ios/web/ble_control_web.html`（桌面 Chrome / Edge；iPhone 用 Bluefy 浏览器）。

---

## 五、编译与构建

- **固件**（Arduino ESP32 core 3.x，esp32s3）：
  `FQBN = esp32:esp32:esp32s3:FlashSize=16M,PartitionScheme=app3M_fat9M_16MB,USBMode=hwcdc,CDCOnBoot=cdc,PSRAM=opi`
  本次构建占用：app **1,993,184 B**（3 MB 分区的 63%），静态 RAM 107,904 B（32%）。
  本地增量脚本：`powershell -File tools/Build-Incremental-Ws2ch.ps1 -Stage <work> -BuildPath <build>`（会顺带跑 `tools/build_dashboard.py` 并刷新 `Final-Build/`）。
- **面板**：改 `dashboard_source.html` 后必须 `python tools/build_dashboard.py` 重新生成 `index_html.h` / `ui_css.h`（内嵌 gzip 硬上限 **100,000 B**，当前 **99,747 B**；超了脚本会直接报错退出）。面板里 `docs/demo`、`web/` 为离线演示，不参与固件构建。
- **Android**：`android-ble/android-src/build_apk.ps1`（Gradle 8.14 + JDK 17 + Android SDK 35，离线可打）。先由 `android-ble/web/_make_ble_android_page.py` 从 `dashboard_source.html` 生成 `app/src/main/assets/ble_control.html`（注入 `t2ble-bridge-android` 脚本与 `t2android-style` 样式）。

---

## 六、目录结构

```text
T2CAN-Universal-v3.30.3-LP_YL.ino   固件入口（Arduino sketch）+ *.h 头文件
lighting/                            灯光功能头文件
dashboard_source.html                面板源码（单文件 HTML，改它 → build_dashboard.py）
index_html.h / ui_css.h              面板编译产物（gzip 内嵌）
dashboard_icon.h / dashboard_pics.h 面板图标/图片
zh-CN/ · fonts/ · assets/            中文演示页、字体、图片素材
web/                                 静态演示站 + Web 蓝牙控制页
docs/                                文档（接线 X179 / 构建 / 设计 / 变更 / 审计）
tools/                               构建与发布脚本（build_dashboard.py、Build-Incremental-Ws2ch.ps1 等）
tests/                               宿主离线测试（C++ / Python / JS）
android-ble/                         Android 工程源码（android-src/）+ 页面生成器（web/）+ release/APK
share/2can-ble-ios/                  iOS 开发资料（README、android-src 对照、web、firmware-ref、devkit zip）
release/                             发布物（zip / APK / iOS devkit / 解包目录 / SHA256SUMS）
release/JIANG-2CAN-S3-2CAN-V1.0/      一键刷机包解包：firmware/、Android/、tools/、使用说明.txt、build-info.json
```

---

## 七、版本与校验（`S3-2can-V1.0` · 2026‑12‑27）

| 文件 | 大小 (B) | SHA‑256 |
| --- | ---: | --- |
| `release/JIANG-2CAN-S3-2CAN-V1.0.zip` | 17,067,930 | `247bd60350ceb4334040520a786854e95c02d84d47e24c3e16478ceb4c885a3b` |
| `firmware/app.bin`（OTA / 0x10000） | 1,993,184 | `961339edb679bbfcf980f6b76c295da2da03fc297377c1e4d344c903770fa9c3` |
| `firmware/merged.bin`（整片 / 0x0） | 16,777,216 | `f3197ddc92a1039218dd0ac056903e2ee343bd534ab3a5495f904dbde28ceccd` |
| `Android/JIANG-2CAN-BLE控制-Android-v1.0.apk` | 147,373 | `b3b75774b0acb737d001585bf66cea60f01c6bc8f06a3bf391683b4cfb69d32c` |
| `JIANG-2CAN-BLE-ios-devkit.zip` | 560,320 | `c90e5c1587fefb7593c8c03493e251354c35c1d64ad93fb35c301351164b564e` |

- 内核：`fwVersion = S3-2can-V1.0`，`compiledAt = Dec 27 2026 00:16:48`，面板 gzip 99,747 B / 主题 CSS gzip 6,319 B。
- 默认热点：`JIANG-2CAN` / `12345678`；ble 广播名 `JIANG-2CAN`。

---

## 八、已知限制与未验证

- **未刷板实测**：本版固件（`S3-2can-V1.0`，2026‑12‑27）仅完成编译 / 打包 / 二进制校验；打这个包时**板子不在电脑旁**，尚未在一块实板上做刷机 + 实车验证。文档里的 BLE 控制、车型保存重启等流程按设计写成，实车表现以实测为准。
- **Android App**：只在一个 Android 15 模拟器（WebView 124）里验证了安装 / 页面加载 / 滚动与脚本语法；**真机 BLE 配对、重连、MTU 分片与长时间轮询未实测**。
- **iOS**：只有开发资料与页面（无 IPA）；需要按 `share/2can-ble-ios/README-苹果版开发说明.md` 在 Mac 上自建，**也未真机验证**。
- **2CAN 硬件只有两路 CAN**：3/Y 的三对总线（Party / Body / Chassis）只能按拓扑选两路（车身 + 底盘 / PARTY + 底盘 / 仅 PARTY；Model Y L、S/X 固定 PARTY + VH）。
- **TLSSC**：必须「封禁车辆 + 恢复 TLSSC」成对打开，不支持单开；否则接口返回 409、固件也不注入。
- **0x331 补发**：时序依赖车机版本，需以实车为准。
- **BLE**：不支持 OTA（`/update` 走 HTTP）；BLE 常驻约多占 30–40 KB 堆，大量并发请求注意节流。
- 截图 / 演示页面数据均为 mock，并非实车数据。

---

## 九、上游与许可

- 上游工程：[`HalfBilt/t2can-waveshare-2ch`](https://github.com/HalfBilt/t2can-waveshare-2ch)（T2CAN Universal v3.30.3）、[`06066060606060/t2can-universal-unlock`](https://github.com/06066060606060/t2can-universal-unlock) v3.30.3、[`baicyber/t2can-no-reboot`](https://github.com/baicyber/t2can-no-reboot)（0x331 无重启补发）
- 硬件：Waveshare ESP32‑S3‑CAN‑2CH / ‑2CH‑U
- 许可证：**GNU General Public License v3.0**（[`LICENSE.txt`](LICENSE.txt)）。本分支为上游衍生作品，同样以 GPL‑3.0 发布；再分发或二次修改请遵守 GPL‑3.0（保留版权声明、附源码、同许可）。
- 仅供个人学习研究，不提供任何明示或暗示的担保；使用造成的任何直接或间接损失由使用者自行承担。
