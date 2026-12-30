<a name="top"></a>
<p align="center">
  <img src="docs/images/p4-can.svg" width="100%" alt="waveshare-P4-EAP-Ultra · Waveshare ESP32-P4 三路 CAN 控制器" />
</p>

<p align="center"><b>简体中文</b>　<a href="README.en.md">English</a> &nbsp; │ &nbsp; <a href="#二支持的硬件">板型</a> &nbsp; · &nbsp; <a href="#五快速开始刷机">刷机</a> &nbsp; · &nbsp; <a href="#三功能清单">功能</a> &nbsp; · &nbsp; <a href="https://github.com/zeenwee/waveshare-P4-EAP-Ultra/releases/download/v2.0-20261230/P4-3CAN-User-Manual-V2.0.pdf">手册</a> &nbsp; · &nbsp; <a href="#九文档索引">文档</a></p>

## P4 三路 CAN · 固件与下载

Waveshare ESP32-P4 的三路 CAN 默认均为 500 kbit/s。固件包内有两种镜像，请按板型和 Flash 容量选择。

| 板型 | 固件镜像 | Flash |
| :--- | :--- | :--- |
| **ETH-M** | `rev3-c5` | 32&nbsp;MB |
| **Wi-Fi C5** | `rev3-c5` | 32&nbsp;MB |
| **Wi-Fi C6** | `rev3` | 16&nbsp;MB |

**[P4 固件 V2.0 ZIP](https://github.com/zeenwee/waveshare-P4-EAP-Ultra/releases/download/v2.0-20261230/P4-3CAN-ETH-WIFI-V2.0.zip)**　[发布页](https://github.com/zeenwee/waveshare-P4-EAP-Ultra/releases/tag/v2.0-20261230) · [校验](https://github.com/zeenwee/waveshare-P4-EAP-Ultra/releases/download/v2.0-20261230/SHA256SUMS.txt) · [构建信息](release/P4-3CAN-ETH-WIFI-V2.0/build-info.json)

**P4 蓝牙**　[安卓 APK](https://github.com/zeenwee/waveshare-P4-EAP-Ultra/releases/download/v2.0-20261230/P4-3CAN-BLE-Control-Android-v1.0.apk) · [iOS 未签名 IPA](https://github.com/zeenwee/waveshare-P4-EAP-Ultra/releases/download/v2.0-20261230/P4-3CAN-BLE-Control-iOS-v1.0-unsigned.ipa) · [Web](https://github.com/zeenwee/waveshare-P4-EAP-Ultra/releases/download/v2.0-20261230/P4-3CAN-BLE-Control-Web.html)

蓝牙客户端适用于 C5 和 C6，广播名为 `JIANG-P4-3can`。ETH-M 通过以太网访问网页控制台。

## S3 双路 CAN · iPhone 客户端

**[2CAN 蓝牙控制 1.0 (2)](https://github.com/zeenwee/waveshare-P4-EAP-Ultra/releases/tag/t2can-ios-v1.0-2)** 适用于广播名为 `JIANG-2CAN` 的 ESP32-S3 控制器。此版本修复了车型页与设置页的滚动问题，并支持意外断线自动重连。

**[2CAN 未签名 IPA](https://github.com/zeenwee/waveshare-P4-EAP-Ultra/releases/download/t2can-ios-v1.0-2/T2BLEControl-1.0-2-Release-unsigned.ipa)**　[源码 ZIP](https://github.com/zeenwee/waveshare-P4-EAP-Ultra/releases/download/t2can-ios-v1.0-2/T2BLEControl-1.0-2-ios.zip) · [Xcode](ios/T2BLEControl) · [校验](https://github.com/zeenwee/waveshare-P4-EAP-Ultra/releases/download/t2can-ios-v1.0-2/SHA256SUMS.txt)

两款 IPA 均需自行签名，支持 iOS 15.0 及以上的 iPhone。2CAN 已通过[模拟器测试](ios/T2BLEControl/Verification/验收记录.md)，真机蓝牙待验证。

<details>
<summary>查看 2CAN 模拟器截图与滑动测试</summary>

<p align="center">
  <img src="ios/T2BLEControl/Verification/Mock/sim-mock-swipe-setup-end.png" width="26%" alt="车型页滚动到底部" />
  <img src="ios/T2BLEControl/Verification/Mock/sim-mock-home.png" width="26%" alt="2CAN 首页" />
  <img src="ios/T2BLEControl/Verification/Mock/sim-mock-swipe-settings-end.png" width="26%" alt="设置页上滑后" />
</p>

在 iPhone 17 模拟器中使用模拟蓝牙回包。车型页滑到了底部，设置页一次上滑移动 449 CSS 像素。

</details>

> [!WARNING]
> 本项目会改写车辆 CAN 报文。仅限个人学习研究，请在封闭场地、车辆静止且安全条件满足时使用。请勿在公共道路上测试爆闪、自动换挡、离车泊入或召唤解锁。以车辆原厂提示与实际状态为准，风险由使用者承担。

## P4 控制面板

<p align="center"><img src="docs/images/p4-dashboard.png" width="100%" alt="P4 · 首页 / 更多功能 / 离车泊入 / 抓包 / 设置" /></p>

<p align="center"><a href="docs/images/01-home.png">首页</a> &nbsp; · &nbsp; <a href="docs/images/02-more.png">更多功能</a> &nbsp; · &nbsp; <a href="docs/images/03-away-park.png">离车泊入</a> &nbsp; · &nbsp; <a href="docs/images/04-capture.png">抓包</a> &nbsp; · &nbsp; <a href="docs/images/05-settings.png">设置</a><br/><sub>选择页面名称可查看完整截图。画面来自离线预览，使用模拟数据。</sub></p>

<details>
<summary><b>展开 P4 技术目录</b></summary>

- [一、这个固件是什么](#一这个固件是什么)
- [二、支持的硬件](#二支持的硬件)
- [三、功能清单](#三功能清单)
  - [3.1 三路 CAN 与车型适配](#31-三路-can-与车型适配)
  - [3.2 智驾核心](#32-智驾核心)
  - [3.3 NAG 提醒抑制](#33-nag-提醒抑制)
  - [3.4 离车泊入（独立控制页）](#34-离车泊入独立控制页)
  - [3.5 灯光功能](#35-灯光功能)
  - [3.6 自动换挡](#36-自动换挡)
  - [3.7 抓包、诊断与车辆电源管理](#37-抓包诊断与车辆电源管理)
  - [3.8 连接、设置与运维](#38-连接设置与运维)
- [四、架构示意](#四架构示意)
- [五、快速开始（刷机）](#五快速开始刷机)
- [六、客户端 App](#六客户端-app)
- [七、仓库结构](#七仓库结构)
- [八、编译与离线测试](#八编译与离线测试)
- [九、文档索引](#九文档索引)
- [十、已知限制与未验证项](#十已知限制与未验证项)
- [十一、致谢与许可](#十一致谢与许可)
- [十二、仓库数据](#十二仓库数据)

</details>

---

## 一、这个固件是什么

- **一个固件，三块板**：`P4-CAN-Universal-v3.29.3` 这一份源码编译出 `rev3-c5`（ETH‑M 以太网板 / C5 无线板，32 MB Flash）与 `rev3`（C6 无线板，16 MB Flash）两个变体。开机自动识别板型并写入 NVS 缓存，秒启动；也可以 `/api/system/board?force=1|2|3|0` 手动覆盖或重新探测。
  - **探测顺序**：PHY 探测（MDIO bit‑bang 读 IP101 PHY ID）→ 否则 ESP‑Hosted 探测（先 40 MHz 试 C6，再 20 MHz 试 C5，读协处理器目标名区分）。
- **三路 CAN**：车身 BODY（CAN1）/ 底盘 CHASSIS（CAN2）/ 扩展 PARTY（CAN3），默认 500 kbit/s，出厂默认引脚 **TX 2/3/4 · RX 20/21/22**，可在「设置 → 引脚编辑」修改，或一键自动检测。
- **技术栈**：ESP32‑P4（rev3.x）+ 32 MB / 16 MB Flash，Arduino sketch 形态（`.ino` + 118 个头文件）；Web 控制面板内嵌为单文件 HTML；Wi‑Fi / BLE 走 ESP‑Hosted（C5/C6 协处理器）。
- **版本口径**：固件版本串 `P4-3CAN-ETH-V1.1`，发布包名 `P4-3CAN-ETH-WIFI-V2.0`（界面顶栏显示 `P4-3CAN-ETH-WIFI-V2.0`）；构建号形如 `B20261230_100238_814_4c29cc1e6168-rev3-c5`（日期_时间 + 源码摘要 + 变体），`GET /api/system/build` 可查。
- **上游与协议**：源码改造自 [`ldchenzee/P4CAN-PureEdition`](https://github.com/ldchenzee/P4CAN-PureEdition)（v3.29.3，上游 `06066060606060/P4can-universal-unlock`），离车泊入移植自 `P4CAN-AwayPark` 的 B1 自动流程修复版；许可证 **GPL‑3.0**（见 [`LICENSE.txt`](LICENSE.txt)）。
- **仓库沿革**：本仓库由 `zeenwee/waveshare-2plus1can-EAP`（原 ESP32‑S3 双板版 `T2CAN-Universal-v3.30.3-LP_YL.ino`）更名而来；`main` 自 2026‑12‑30 起为 ESP32‑P4 三路 CAN 版本，旧 S3 代码保留在分支 `legacy-s3` 与 tag `legacy-s3-final`，旧发布包 `v3.30.3-ws2ch.12` 与旧 issue 均原样保留。

---

## 二、支持的硬件

| 板型 | 网络 | CAN 默认引脚（车身 / 底盘 / 扩展） | Flash | 备注 |
| --- | --- | --- | --- | --- |
| **ESP32‑P4‑ETH‑M**（`rev3-c5`） | 板载 IP101 以太网（RJ45） | TX 2/3/4 · RX 20/21/22 | 32 MB | DHCP；15 秒无租约自动固定 IP 直连兜底 `192.168.77.1/30`；无 Wi‑Fi / BLE |
| **ESP32‑P4‑WIFI6‑DB（C5）**（`rev3-c5`） | Wi‑Fi AP + Wi‑Fi 中继 + BLE | TX 2/3/4 · RX 20/21/22 | 32 MB | ESP‑Hosted C5，SDIO 20 MHz；热点 / 中继 / 域名过滤 / S3XY 蓝牙 / BLE 控制 |
| **ESP32‑P4‑WIFI6‑DB（C6）**（`rev3`） | Wi‑Fi AP + Wi‑Fi 中继 + BLE | TX 2/3/4 · RX 20/21/22 | 16 MB | ESP‑Hosted C6，SDIO 40 MHz；功能同 C5（分区 `app3M_fat9M_16MB`，含 OTA） |

公共引脚占用：USB/CDC 24、25；ETH‑M 另占 31（MDC）/ 52（MDIO）/ 51（RST）；Wi‑Fi 板另占 14–19（SDIO）、54（RST）、6（C6 BOOT）。界面「引脚编辑」的可选引脚会按识别到的板型自动变化。

---

## 三、功能清单

### 3.1 三路 CAN 与车型适配

- **三路独立 CAN**（BODY / CHASSIS / PARTY）默认 500 kbit/s；每路 RX 计数、最近流量年龄、TX 接受 / 拒绝、bus‑off 计数实时可见。
- **首次配置自动识别车型**：被动收帧判断 **Model Y L（六座 2025+）/ Model Y Juniper（焕新 Y）/ Model Y Legacy（老款 Y）/ Model 3 Highland（焕新 3）/ Model 3 Legacy（老款 3）**；认得出直接预选并 6 秒倒计时自动保存重启，认不出可手选。识别只收不发。
- 车型决定 **CAN 路由、可用功能与默认转向方式**；有 / 无转向拨杆可选。
- **自动检测三路 CAN 引脚**（约 20 秒带进度条；只看引脚电压，不发帧）。
- **首页车辆状态**：车速、挡位、电量、续航、控制器温度、运行时长。
- **电池健康**：当前满电容量 / 初始满电容量 / 健康度（初始容量自动匹配 Tesla 电池包，可手动改）。

### 3.2 智驾核心

| 功能 | 说明 |
| --- | --- |
| 增强辅助 | 启用增强辅助 / 恢复能力（仅被控车可用），自动带上「优化重启」 |
| 辅助变道 | AP 内打转向灯后车辆自动完成变道 |
| 免确认变道 | AP / NOA 建议变道时直接执行，无需驾驶员确认 |
| 取消变道提醒 | 按主驾驶车门按键，取消正在进行的变道 |
| 红绿灯启停 | 路口 / 停止标志前停车等待、绿灯再走；可开「高速禁用」；带接管状态与门控统计 |
| 召唤解锁 | 解除手机召唤 15 米限制（按 0x3DB 来源总线原路回发；需先开增强辅助；危险，仅空旷场地） |
| 关闭驾驶员监控 | 启动 AP/FSD 后 0–30 秒关闭舱内摄像头驾驶员监控 |
| 关闭视觉限速控制 | 不再按路牌识别自动降速 |
| ISA 提醒抑制 | 只在 AP 激活时去掉限速提醒提示音 |
| 隐藏 FSD 界面 / 改写权益等级 | 把界面权益显示成只留 EAP 或 FSD（默认只改等级，不碰其它） |
| FSD 可视化 | 0x3FD 回显改写（LAB，默认关，需先开实验室菜单） |
| 维修模式 | 手动触发，发送一次维修指令 |

### 3.3 NAG 提醒抑制

- **三种 NAG 方式**：扭矩回显 / TSL9 滚轮 / 扭矩 + 滚轮
- **TSL9 滚轮**：滚轮位置（左滚轮·音量 / 右滚轮·速度）、顺序（先 + 后 − / 先 − 后 +）
- **4 种扭矩抑制模式**：
  - **A 最保守**：固定小幅扭矩（默认 +1.80 Nm），原车来一帧 0x370 回一帧改写帧
  - **B 脉冲**：4 档扭矩轮换，`BURST 脉冲` 窗口内发、`PAUSE 间隔` 停（50–10000 ms / 0–10000 ms）
  - **C 扫动**：+1.50 ~ +1.80 Nm 每 200 ms 随机游走，持续发送
  - **H 推荐**：模拟真人手扶方向盘的波形（等待→渐入→保持→渐出→不应期，峰值 1.50 ~ 2.20 Nm）
- **参数**：HANDSON 率 0–100%、停车时暂停（0 km/h 不发）、忽略 AP 状态
- **诊断**：本次 AP 下发 / 最大间隔、最近跳过原因、TX 门控拦截分类计数

### 3.4 离车泊入（独立控制页）

从「更多功能 → 离车泊入」卡片进入的**独立控制页**（纯 CAN 功能，三块板都支持）。

<p align="center"><img src="docs/images/03-away-park.png" width="300" alt="离车泊入独立控制页" /></p>

**6 步流程条**（逐步高亮，右侧显示每步状态）：

| 步骤 | 内容 |
| --- | --- |
| 1 | 打开总开关（授权） |
| 2 | 在车机选好车位 · 等车辆就绪 |
| 3 | 板端注入安全状态帧 |
| 4 | 打开车门 → 下车关好全部车门 |
| 5 | 车门全关 → 倒计时 |
| 6 | 自动开始泊车 → 停止写入并还原 |

**页面要素**：

- **总开关（右上角）**：只做授权，打开不会马上改写任何帧
- **流程控制**：中止 / 复位
- **全关后倒计时**：3–60 秒可调（默认 20 秒），松手即保存，下次进入生效
- **车位确认与安全帧**：已选好车位 / 立即注入 / 安全帧测试（测试不看车位就绪，按原车帧逐帧改写并自动重试）
- **方向盘确认键**：左键 / 右键 / 关，按一下所选按键即「已选好车位」
- **实时遥测**：泊车进度、改写状态、车辆状态、车门状态、本轮已发 / 失败、最近情况（原因码）
- **双引擎**：当前修复版 / 上游基线（可切换对照）

**自动流程**：总开关授权 → 车机上选好车位并等车辆就绪 → 板端按原车帧逐帧回发安全状态帧（0x30A / 0x3A1 / 0x3C2 / 0x102 / 0x2E1，失败自动重试）→ 开门下车并关好所有车门 → 车门全关稳定 500 ms → 倒计时（默认 20 秒）→ 自动发送开始泊车请求 → 泊车完成或「中止」后停止写入并还原原车帧。

**安全边界**：任何阶段失败都会自动复位所有状态（不再锁存卡住），但保留总开关授权；注入 120 秒未完成自动取消并还原；发送计数不代表车辆已确认或已允许离车，请以车辆原厂状态为准，只在封闭场地测试。

### 3.5 灯光功能

| 功能 | 用法 |
| --- | --- |
| 强制远光 | 拨杆推远光开 / 关 |
| 远光爆闪 | 拉 / 按三次远光键开，再拉 / 按一次关；节奏可选（慢 / …） |
| 鸣笛爆闪 | 点一下闪两下，按住一直闪 |
| 近光爆闪 | 远光爆闪时近光灯跟随爆闪 |
| 后雾灯爆闪 | 长按右滚轮 + 左滚轮下滚，后雾灯闪 20 下 |
| 动态刹车灯 | D 档且车速 ≥ 8 km/h 时踩刹车让刹车灯闪，触发强度可选（轻踩 / 深踩） |

### 3.6 自动换挡

- **总开关**（依赖 S3XY 蓝牙设备 / 按钮；ETH‑M 板无蓝牙）
- **安全条件**：要求驾驶员系安全带、允许不持续踩刹车换挡、换挡信号版本（自动识别 / V13·V14 / V12）
- **基础设置**：刹车换挡上限 0–255、换挡车速上限 0–8 km/h、两次换挡间隔 100–5000 ms、灵敏 / 平顺预设一键套用
- **触发方式**：
  - 踩刹车 + 打方向换挡（D↔R 互换角度默认 45°；P 档打方向角度默认 25°）
  - 障碍物信号换挡（V13/V14 在 P 档看 PARTY，V12 看超声波 + 雷达，距离档位可选）
  - 滚轮换挡（左 / 右滚轮上下四方向分别映射 无动作 / D / R / P / 切换 D/R）
- 是否换挡成功只看车辆回报的挡位，不认发出去的请求

### 3.7 抓包、诊断与车辆电源管理

- **抓包**：车身 / 底盘 / 扩展三路任选，环形缓冲 16384 帧，开始 / 停止 / 清空 / 下载 CSV（只读不发）
- **报文发送 · TX**：看每个开关到底发没发出去 —— `已发出 / 被拦下 / 仅配置` + 说明
- **设备事件**：内存黑盒最多 96 条（重启清空，不存原始 CAN 帧），支持刷新 / 导出 CSV
- **车辆电源状态机（2026‑12‑30 新增）**：基于 `0x2E1` mux1 的 7 状态机（UNKNOWN / INITIALIZING / ACTIVE / PREPARING_SLEEP / SLEEPING / WAKING / FAULT）+ **统一发送权限**（仅 ACTIVE 允许发帧，离开 ACTIVE 立即撤销），离开 ACTIVE 时非阻塞清空三路 TX 队列 —— 解决 CAN 常供电模式下 P 挡车机意外重启、休眠后再上车重启、锁车后外设频繁自唤醒三类问题
- **诊断接口**：`/api/system/build`、`/api/system/stats`、`/api/system/board`、`/api/eap-norestart/stats`、`/api/features/status`、`/api/nag/config`、`/api/nag/stats`、`/api/away-park/stats`、`/api/away-park/config`、`/api/power/status`、`/api/summon-range-unlock/config`、`/api/profile/detect`、`/api/wifi/status`、`/api/ble/status` 等

### 3.8 连接、设置与运维

- **外观**：浅色 / 深色主题
- **车辆配置**：查看当前车型与三路路由，更改车型（重新进首次配置页）
- **固件 · OTA 更新**：选择 `.bin` 上传并刷写（只刷程序区）；显示构建号、编译时间、ELF 指纹、界面指纹、最近重启原因
- **以太网（ETH‑M）**：DHCP、15 秒无租约直连兜底 `192.168.77.1`、网络诊断、复制访问地址
- **Wi‑Fi（Wi‑Fi 板）**：热点默认 `JIANG-P4-3can` / 密码 `12345678` / `192.168.4.1`（可切 `100.100.1.1`），Wi‑Fi 中继（AP+STA+NAPT）、中继域名过滤 / 门户、联网检测应答，热点默认常开
- **蓝牙（Wi‑Fi 板）**：S3XY 蓝牙，BLE 控制独立于热点（热点起不来也能 BLE 全量控制），自带 BLE 控制页与 Android APK
- **引脚编辑**：三路 CAN 收发引脚可视化修改 + 自动检测 + 保存校验（收发不能同脚、三路不能重复）
- **弱供电模式**：Wi‑Fi 功率 8.5 / 19.5 dBm 两档
- **设备操作**：重启设备 / 重置设备
- **手机端**：Android APK（原生 BLE 桥接、适配折叠屏）、BLE 控制网页版（详见 [六、客户端 App](#六客户端-app)）

**出厂默认值（2026‑12‑27 起）**：热点常开（自动关 = 0）、蓝牙开、增强辅助开、离车泊入总开关开、方向盘确认键开（上滑）、默认车型 Model Y Legacy（整片刷后不停在选车型页）。

---

## 四、架构示意

```mermaid
flowchart LR
    subgraph CAR["车辆 CAN 总线"]
        B0["BODY 车身 · CAN1"]
        B1["CHASSIS 底盘 · CAN2"]
        B2["PARTY 扩展 · CAN3"]
    end
    subgraph P4["ESP32-P4 · 单固件自动识别板型"]
        TWAI["TWAI 三路收发<br/>默认 TX 2/3/4 · RX 20/21/22"]
        FSM["车辆电源状态机<br/>0x2E1 mux1 · 7 状态"]
        GATE["统一发送权限<br/>仅 ACTIVE 允许发送"]
        CORE["车控核心<br/>EAP · NAG · 离车泊入 · 灯光 · 自动换挡"]
        WEB["Web 控制台<br/>单文件 HTML"]
        BLE["BLE 控制<br/>JSON 行协议"]
    end
    B0 <--> TWAI
    B1 <--> TWAI
    B2 <--> TWAI
    TWAI --> FSM --> GATE --> CORE
    CORE --> GATE
    WEB <--> CORE
    BLE <--> CORE
```

**板型识别**：`PHY 探测（IP101 → ETH-M）` → `ESP-Hosted 探测（40 MHz C6 / 20 MHz C5）` → `NVS 缓存` → `/api/system/board?force=` 可覆盖。

**发送链路**：任何车控帧最终都经过 `p4CanSendFrame / p4CanSendB`（在 `twai_transmit_v2` 之前统一检查电源状态机的发送许可，被拦截返回 `ESP_ERR_INVALID_STATE`）。

---

## 五、快速开始（刷机）

> [!CAUTION]
> 以下步骤只适用于 P4 三路板。整片刷写会清空 NVS 配置，请先核对板型和需要保留的设置。

1. 下载并解压 [`release/P4-3CAN-ETH-WIFI-V2.0.zip`](https://github.com/zeenwee/waveshare-P4-EAP-Ultra/releases/download/v2.0-20261230/P4-3CAN-ETH-WIFI-V2.0.zip)，包内包含：

   | 路径 | 内容 |
   | --- | --- |
   | `firmware/rev3-c5/merged.bin` | C5 无线板 / ETH‑M 板整片镜像（32 MB，bootloader + 分区表 + app） |
   | `firmware/rev3/merged.bin` | C6 无线板整片镜像（16 MB） |
   | `firmware/*/app.bin` | 仅应用区（OTA 用，保留 NVS 配置） |
   | `一键刷机.bat` / `tools/flash_auto.ps1` | 一键刷机脚本（自动找端口，刷前校验构建号 / SHA‑256） |
   | `Android/` | 安卓蓝牙控制 App |
   | `蓝牙控制页.html` | 手机浏览器 BLE 控制页 |
   | `测试说明.txt` / `SHA256SUMS.txt` / `build-info.json` | 测试说明、校验和、构建信息 |

2. Windows 下**双击 `一键刷机.bat`**，按提示选变体（c5 / c6 / eth）与端口即可；或手动：

   ```powershell
   pwsh -File tools\flash_auto.ps1 -Variant c5 -Port COM7 -Firmware firmware\rev3-c5\merged.bin
   # -Variant: c5 / c6 / eth（-Firmware 指向对应 merged.bin；只刷 app.bin 时写 firmware\...\app.bin）
   ```

3. 刷完重启，接入设备：
   - Wi‑Fi 板：连热点 **`JIANG-P4-3can`**（密码 `12345678`），打开 **`http://192.168.4.1/`**
   - ETH‑M 板：网线直连，`http://192.168.77.1/`（DHCP 环境用路由器分配的地址）
4. 首次开机会自动识别车型；认得出 6 秒倒计时自动保存重启，认不出手动选。

> ⚠️ **整片刷（`merged.bin`）会清空 NVS 配置**（车型回到默认 Model Y Legacy，功能开关回到出厂默认）；想保留配置请用 OTA 或只刷 `app.bin`。
>
> 仓库内发布包由 **2026‑12‑30 源码**构建：C5 变体 `B20261230_100238_814_4c29cc1e6168-rev3-c5`、C6 变体 `B20261230_100418_100_4c29cc1e6168-rev3`（均含车辆电源状态机改动）；`build-info.json` 记录构建号与源码摘要，`SHA256SUMS.txt` 为包内逐文件校验和。

---

## 六、客户端 App

以下客户端与开发资料适用于 P4 三路板。S3 双路板请使用 [2CAN iOS 工程](ios/T2BLEControl)。

| 平台 | 用什么 | 说明 |
| --- | --- | --- |
| **Android** | [`P4-3CAN-BLE控制-Android-v1.0.apk`](https://github.com/zeenwee/waveshare-P4-EAP-Ultra/releases/download/v2.0-20261230/P4-3CAN-BLE-Control-Android-v1.0.apk) | 原生 BLE 桥接（WebView 内嵌同一份控制页）；无需连热点，主界面即全部功能；适配折叠屏；Android 8.0+ |
| **Android 源码** | [`android-apk/`](android-apk) | Android Studio 工程（纯 Java：`MainActivity` / `BleManager` / `NativeBridge`），`build_apk.ps1` 一键重打包 |
| **iOS** | [`P4-3CAN-BLE控制-iOS-v1.0-unsigned.ipa`](https://github.com/zeenwee/waveshare-P4-EAP-Ultra/releases/download/v2.0-20261230/P4-3CAN-BLE-Control-iOS-v1.0-unsigned.ipa) | 原生 BLE 桥接（WKWebView 内嵌同一份控制页，`window.P4Native`）；**iPhone · iOS 15.0+**；`P4-3CAN 蓝牙控制` v1.0（Bundle ID `com.p4can.blecontrol`）；**未签名 Release 构建**，需用 AltStore / Sideloadly / 爱思助手「IPA 签名」或 TrollStore 自签安装 |
| **Web 蓝牙控制页** | [`P4-3CAN-BLE控制页.html`](https://github.com/zeenwee/waveshare-P4-EAP-Ultra/releases/download/v2.0-20261230/P4-3CAN-BLE-Control-Web.html) | Web Bluetooth，免安装：桌面 Chrome / Edge；**iPhone 用 Bluefy 浏览器打开**（iOS 的 Safari / WKWebView 不支持 Web Bluetooth） |
| **iOS 开发资料** | [`share/p4-3can-ble-ios/`](share/p4-3can-ble-ios/README-苹果版开发说明.md) | BLE 协议、CoreBluetooth 要点、WKWebView `window.P4Native` 桥接约定、Android 参考源码、截图 |

**P4 蓝牙协议速查**

| 项 | 值 |
| --- | --- |
| 广播名 | `JIANG-P4-3can` |
| 服务 UUID | `6E400001-B5A3-F393-E0A9-E50E24DCCA9E` |
| RX（写，需加密） | `6E400002-B5A3-F393-E0A9-E50E24DCCA9E` |
| TX（Notify） | `6E400003-B5A3-F393-E0A9-E50E24DCCA9E` |
| 请求 / 响应 | 一行 JSON `{"id":1,"method":"GET","path":"/api/..."}` + `\n` → `{"id":1,"ok":true,"status":200,"body":…}` + `\n`（20 字节分片写，通知按行拼接） |
| 限制 | 只允许 `/api/` 路径；OTA 上传 `/update` 不走 BLE（用 USB 或热点网页） |

---

## 七、仓库结构

```
P4-CAN-Universal-v3.29.3/        固件源码（Arduino sketch：.ino + 118 个头文件）
  ├─ vehicle_power_fsm_pure.h    车辆电源状态机（纯逻辑，7 状态）
  ├─ vehicle_power_gate.h        统一发送许可（原子许可 + 被拦截计数）
  ├─ vehicle_power_runtime.h     0x2E1 观察 / 周期推进 / 清 TX 队列 / /api/power/status
  ├─ away_park_pure.h            离车泊入纯逻辑（0x293 / 0x24E / 0x399 解析、相位状态机）
  ├─ away_park_simulation_pure.h 离车泊入安全状态帧改写（0x30A / 0x3A1 / 0x3C2 / 0x102 / 0x2E1）
  ├─ dashboard_source.html       网页控制面板源（构建时烘焙成 index_html.h）
  └─ tools/build_dashboard.py    面板烘焙脚本
build.ps1                        编译脚本（arduino-cli，见第八节）
tools/                           构建标识 / 刷机 / 离线预览 / BLE CLI / 统计图更新 / 宿主离线测试（host_tests/）
docs/                            文档（操作手册 PDF/HTML、离车泊入基线、电源状态机、车型识别、诊断报告）
  ├─ images/                     README 截图、徽章与统计图（stats-zh.svg / stats-en.svg）
  ├─ stats/history.json          访问量与 Star 的逐日历史（统计图数据源）
  └─ DEVLOG-README.md            完整开发日志（原 README，39 节）
.github/workflows/               每日自动刷新统计图（update-stats.yml）
preview/                         离线预览 HTML（ui-preview.html，双击可看）与历史截图
share/                           BLE 控制页 / iOS 开发资料 / 安卓工程副本 / 开发包 zip
ios/T2BLEControl/                S3 双路 2CAN 蓝牙控制（iOS 15+、Xcode 工程、测试与验收记录）
android-apk/                     Android 蓝牙控制 App 工程源码（Kotlin 无需，纯 Java；Android Studio 可开）
capture/                         实车抓包回放数据（CSV）与参考（DBC / 信号表）
release/                         最新发布包（C5 + C6 双变体）、Android APK / iOS IPA、BLE 控制页
```

---

## 八、编译与离线测试

依赖：`arduino-cli 1.6.0` + ESP32 Arduino Core `3.3.12`，放在**仓库同级**的 `toolchain/` 目录（`toolchain/arduino-cli.exe` 与 `toolchain/arduino15/`，见 `build.ps1` 顶部）；另需本机 `python`。

```powershell
# 编译 C5 变体（ETH-M 32MB / Wi-Fi C5 32MB）→ build\local\rev3-c5\
pwsh -File build.ps1 -SiliconRevision rev3 -HostedSlave c5

# 编译 C6 变体（Wi-Fi C6 16MB）→ build\local\rev3\
pwsh -File build.ps1 -SiliconRevision rev3 -HostedSlave c6

# 宿主离线测试（不接板子：纯 C++ 逻辑 + 结构守卫 + JS / 引脚检查）
pwsh -File tools\host_tests\run_host_tests.ps1
```

最近一次验证（2026‑12‑30，实测）：

| 项 | 结果 |
| --- | --- |
| 宿主离线测试 | **9069 checks / 0 失败**（电源 FSM 7387、runtime 916、CAN 结构守卫 117、awaypark 214、blackbox 122、vehicle‑detect 45、fsd 46、replay 159、dashboard 28 状态、Settings 9、Pins 26） |
| C5 构建 | `B20261230_100238_814_4c29cc1e6168-rev3-c5` — app 1,647,680 B，Flash 34%，RAM 100,488 B / 30% |
| C6 构建 | `B20261230_100418_100_4c29cc1e6168-rev3` — app 1,647,664 B，Flash 52%，RAM 100,488 B / 30% |
| 刷板 | C5 变体已整片刷入 ESP32‑P4 rev v3.2 / 32 MB 的 C5 板（COM7），校验通过；**未实车** |

界面改动后可先看离线预览（无需刷板）：

```powershell
python tools\make_offline_preview.py   # 读 dashboard_source.html → preview\ui-preview.html（mock /api/*）
```

---

## 九、文档索引

| 文档 | 内容 |
| --- | --- |
| [`docs/P4-3CAN-ETH-WIFI-V2.0-功能说明书.pdf`](docs/P4-3CAN-ETH-WIFI-V2.0-功能说明书.pdf) / [`.html`](docs/P4-3CAN-ETH-WIFI-V2.0-功能说明书.html) | **操作手册 / 全功能说明书**：每个页面、每个按钮、每个开关、每个输入框逐项说明（15 个功能小节） |
| [`docs/DEVLOG-README.md`](docs/DEVLOG-README.md) | 完整开发日志（39 节：板型识别、网络行为、离车泊入、NAG、灯光、自动换挡、OTA、电源状态机 …） |
| [`docs/away-park-upstream-baseline.md`](docs/away-park-upstream-baseline.md) | 离车泊入双引擎（当前修复版 / 上游基线）逐项对照与抓包核对记录 |
| [`docs/vehicle-power-state-machine-20261230.md`](docs/vehicle-power-state-machine-20261230.md) | 车辆电源状态机：问题分析、文件表、新旧行为对比、时序图、风险与回滚 |
| [`docs/车型自动识别方案.md`](docs/车型自动识别方案.md) | 车型自动识别（被动收帧证据、置信度、自动套用规则） |
| [`docs/canb-busoff-0x331-investigation-20261230.md`](docs/canb-busoff-0x331-investigation-20261230.md) | 0x331 与 CHASSIS 路 bus‑off 排查记录 |
| [`share/p4-3can-ble-ios/README-苹果版开发说明.md`](share/p4-3can-ble-ios/README-苹果版开发说明.md) | 苹果版（iOS）开发资料：BLE 协议、CoreBluetooth 要点、WKWebView 桥接约定 |
| [`preview/ui-preview.html`](preview/ui-preview.html) | 离线预览（内嵌 mock 接口，双击即可看界面） |

---

## 十、已知限制与未验证项

以下限制涉及 P4 固件和客户端。S3 双路版的测试范围见 [2CAN 验收记录](ios/T2BLEControl/Verification/验收记录.md)。

- **车辆电源状态机（2026‑12‑30）**：已通过宿主离线测试（7387 checks）、编译双变体并刷入 C5 板，**未实车验证**；`0x2E1` 字段口径来自工程内公共参考 DBC（`capture/ref/Model3CAN.dbc`），若实车不发 mux1 或值不在值表内，状态机会停留在 UNKNOWN / FAULT（此时**禁止额外发送**）。
- **离车泊入**：已在部分车型（Model Y Legacy）上做过实车流程测试与抓包核对；本车 `0x24E` 车位帧恒零时使用 `0x399 ready` 回退判定。不同车型 / 车机版本表现可能不同，注入安全状态帧的种子与分页规则已做自动识别。
- **`0x331`**：休眠期补发 / 唤醒补发的时序依赖车机版本，需以实车为准；上午报告中的 P0‑1（0x331 无 bus‑off 熔断）尚未修复。
- **ETH‑M 板**：无 Wi‑Fi / 蓝牙，`/api/wifi/*`、`/api/s3xy/*` 返回兼容应答（写操作 409），依赖蓝牙的功能（自动换挡、S3XY）不可用。
- **iOS**：安装包为未签名 Release 构建（未提供 TestFlight 链接），需自签后安装（AltStore / Sideloadly / 爱思助手「IPA 签名」，或视 iOS 版本用 TrollStore）；要求 **iPhone · iOS 15.0+**（未适配 iPad）。不想自签可继续用 Web 蓝牙页 + Bluefy 浏览器。
- **P4 截图**来自仓库内离线预览页面，使用模拟数据。
- 其他功能默认值、接口字段与原因码表见操作手册与开发日志。

---

## 十一、致谢与许可

- 上游工程：[`ldchenzee/P4CAN-PureEdition`](https://github.com/ldchenzee/P4CAN-PureEdition)（v3.29.3）、`06066060606060/P4can-universal-unlock`、`P4CAN-AwayPark`
- 硬件：Waveshare ESP32‑P4‑ETH‑M / ESP32‑P4‑WIFI6‑DB（C5 / C6）
- 许可证：**GNU General Public License v3.0**（[`LICENSE.txt`](LICENSE.txt)）。本仓库为上游衍生作品，同样以 GPL‑3.0 发布；再分发或二次修改请遵守 GPL‑3.0（保留版权声明、附源码、同许可）。
- 本项目仅供个人学习研究，不提供任何明示或暗示的担保；使用造成的任何直接或间接损失由使用者自行承担。

---

## 十二、仓库数据

<p align="center"><img src="docs/images/stats-zh.svg" width="880" alt="仓库数据：近 14 天访问量趋势与 Star 累计趋势" /></p>

<p align="center"><sub>访问量来自 GitHub Traffic API（14 天滚动窗口，历史逐日累计）；Star 数来自 GitHub Stargazers API。<br />
图表由 <code>.github/workflows/update-stats.yml</code> 每日自动生成（脚本 <code>tools/update_stats.py</code>，数据源 <code>docs/stats/history.json</code>）。</sub></p>


<p align="center"><a href="#top">返回顶部 ↑</a></p>
