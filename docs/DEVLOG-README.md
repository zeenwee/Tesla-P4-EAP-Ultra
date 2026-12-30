# P4-3CAN-ETH-V1.1 · 通用固件（单固件自动识别板型）

基于 [`ldchenzee/P4CAN-PureEdition`](https://github.com/ldchenzee/P4CAN-PureEdition)（v3.29.3，上游 `06066060606060/P4can-universal-unlock`）源码改造的**通用固件**：

**一个固件同时支持「Waveshare ESP32-P4-ETH-M 以太网板」与「ESP32-P4 + C6/C5 ESP-Hosted Wi-Fi/BLE 板」**，
开机自动识别板型，两种硬件都能刷、都能用，车控功能与原版一致。

- 固件版本串 / 界面顶部：`P4-3CAN-ETH-V1.1`（`FW_VERSION`）
- 构建编号：`B<日期_时间>_<源码摘要>-<rev3|legacy>`，设置页与 `GET /api/system/build` 可查；ELF/UI 完整 SHA-256 由发布包清单给出
- UI：删掉了「关于」页，底部 4 个 tab（首页 / 更多功能 / 抓包 / 设置）
- 编译产物：`build/local/rev3|legacy/`（`rev3`=postv3 芯片、`legacy`=prev3 芯片，与板型无关，按芯片选）

### 2026-12-18 安全边界说明（当前行为）
- **离车泊入读写已启用**：板端 `awayParkSupported()` 为 true，总开关持久化到 NVS `features/apEnabled`（默认关闭，重启恢复），支持状态读取、配置、手动开始、自动流程、中止、复位、注入改写和还原回发。
- **界面恢复 6 步流程**：总开关授权 → 选好车位/车辆就绪 → 板端注入安全状态帧 → 打开车门/下车关门 → 20 秒倒计时 → 自动开始泊车/停止写入并尝试还原；配套 Hero、环形倒计时、步骤条和本轮发送计数。
- **保留的安全修正**：发送成功不等于车辆回执或离车许可，不再显示“现在可以开门”；提示改为「板端注入中 — 请以车辆提示为准」；还原只显示本机发送数量及 `pending/unconfirmed/failed`；断网/旧数据清空状态；前置条件全量校验；流程结束/中止后需复位或重开总开关重新授权（条件抖动不会自动重启）；中止/还原在 CAN 服务轮末尾每轮最多一项、无阻塞等待/延时。
- **界面轮询修复（2026-12-18 晚）**：修复离车泊入卡片“正常/通信中断”约每 1.5 秒来回切换的问题。原因是「更多功能」页原先每 1 秒并发拉 12 个接口，单线程 WebServer 排队常超过 1.5 秒，而离车泊入前端把请求排队也算作数据过期（1.5 秒阈值 + 1.5 秒请求超时）。现改为：静态面板 3 秒轮询；离车泊入请求超时 3500ms、过期判定 4000ms；数据年龄从收到响应时刻算起，慢请求只要成功返回就接受；渲染异常不再被误判为通信中断；`Object.hasOwn` 改为 `hasOwnProperty.call` 兼容旧浏览器。

---

## 一、支持的板型

| 板型 | 网络 | CAN 默认引脚（车身 / 底盘 / 扩展） | 备注 |
| --- | --- | --- | --- |
| **ETH-M**（Waveshare ESP32-P4-ETH-M） | 板载 IP101 以太网（RJ45） | 2/20、3/21、4/22 | DHCP；15 秒无租约自动固定 IP 兜底 `192.168.77.1/30` |
| **Wi-Fi C6**（ESP32-P4 + C6 ESP-Hosted） | Wi-Fi AP + BLE（S3XY） | 2/20、3/21、4/22（2026-12-27 起与 ETH-M 统一） | 原参考版行为：热点 / 中继 / 域名过滤 / 门户 / 蓝牙 |
| **Wi-Fi C5**（ESP32-P4 + C5 ESP-Hosted） | Wi-Fi AP + BLE（S3XY） | 2/20、3/21、4/22（2026-12-27 起与 ETH-M 统一） | 同上；SDIO 时钟 20 MHz（C6 用默认 40 MHz） |

公共引脚占用：USB/CDC 24、25；ETH-M 另占 31（MDC）/52（MDIO）/51（RST）；Wi-Fi 板另占 14–19（SDIO D0–D3/CLK/CMD）、54（RST）、6（C6 BOOT，C5 不碰）。
界面「引脚编辑」的可选引脚列表会按识别到的板型自动变化（`/api/system/can-gpio` 的 `allowedPins`）。

---

## 二、板型自动识别（`board_detect.h`）

开机 `setup()` 在 NVS 初始化之后、CAN / 网络初始化之前调用 `p4BoardBegin()`：

1. **NVS 强制覆盖**：`p4board/force` = 1 ETH-M / 2 C6 / 3 C5（0 或未设 = 自动）→ 有值就直接用（`nvs-force`）
2. **NVS 缓存**：`p4board/type`（上次识别成功的板型）→ 直接使用（`nvs-cache`），秒启动
3. **自动探测**（仅首次 / 缓存为空 / force=0 时）：
   - **a. ETH-M**：MDIO bit-bang（MCU 驱动 MDC=GPIO31 / MDIO=GPIO52，先释放 IP101 复位 GPIO51）读 PHY 寄存器 2/3，
     读到有效 PHY ID（IP101 = 0x0243）→ **ETH-M**（`phy-probe`，耗时毫秒级）。
     Wi-Fi 板这两个脚悬空，MDIO 上拉读回 0xFFFF，不会误判。
   - **b. Wi-Fi/BLE**：否则按 Wi-Fi 板初始化 ESP-Hosted（SDIO CLK18/CMD19/D0 14/D1 15/D2 16/D3 17/RST54）：
     先按 C6 默认 40 MHz 的 SDIO 时钟初始化；失败则改用 C5 的 **20 MHz** 再试一次；
     成功后读 `hostedGetSlaveTargetName()`（协处理器目标名含 `c5` → **Wi-Fi C5**，否则 **Wi-Fi C6**）（`hosted-probe`）。
   - **c. 都失败**：临时按 Wi-Fi C6 继续（`fallback-wifi-c6`，**不写缓存**）；后续 `webTask` 会按参考版逻辑每 3 秒重试，
     协处理器就绪后自动恢复；识别成功时自动写回缓存。
4. 识别成功后把板型写入 NVS `p4board/type`（下次开机走缓存，不重复探测）。
5. 启动对应网络底层：
   - ETH-M：`ethNetworkPrepare()` → `ETH.begin(ETH_PHY_IP101, 1, 31, 52, 51, EMAC_CLK_EXT_IN)`；
   - Wi-Fi：`p4NetworkPrepare()` → `hostedSetPins(...)`（C5 时 `hostedSetSdioClock(20000)`）。

串口 115200 开机日志示例：

```
[BOARD] PHY probe: PHYID1=0x0243 PHYID2=0x0C54 (IP101=yes) -> ETH-M
[BOARD] type=ETH-M(IP101) (code=1) via phy-probe (force=0 cached=0)
[ETH] IP101 PHY started (addr=1 MDC=31 MDIO=52 RST=51), DHCP
[ETH] link up
[ETH] DHCP IP 192.168.1.50 gw 192.168.1.1 mask 255.255.255.0
```

或 Wi-Fi 板：

```
[BOARD] PHY probe: PHYID1=0xFFFF PHYID2=0xFFFF (IP101=no) -> no PHY
[P4-CAN WiFi] Slave=C6(WIFI-C6) SDIO CLK18 CMD19 D0 14 D1 15 D2 16 D3 17 RST54 -> OK
[BOARD] hosted probe OK: target=esp32c6 -> WIFI-C6
[BOARD] type=WIFI-C6 (code=2) via hosted-probe (force=0 cached=0)
[P4-CAN WiFi] AP "P4-CAN-xxxx" ready 192.168.4.1, slave ver ...
```

**手动覆盖 / 重新探测**（`/api/system/board`）：

| 请求 | 说明 |
| --- | --- |
| `GET /api/system/board` | `{"ok":true,"board":"ETH-M(IP101)","boardCode":1,"cached":1,"force":0}` |
| `POST /api/system/board?force=1` | 强制 ETH-M（写 `p4board/force=1` 并重启） |
| `POST /api/system/board?force=2` / `3` | 强制 Wi-Fi C6 / C5 |
| `POST /api/system/board?force=0` | 回到自动识别：清 `force` 并清掉缓存 `type`，重启后重新探测 |

也可直接改 NVS：命名空间 `p4board`，键 `type`（缓存）/ `force`（覆盖），值 1=ETH-M、2=C6、3=C5。

---

## 三、网络行为

### ETH-M 板（`eth_network.h`，与原 `P4-3CAN-ETH-V1.1` 相同）
1. `ETH.begin(ETH_PHY_IP101, 1, 31, 52, 51, EMAC_CLK_EXT_IN)`，默认 DHCP。
2. 链路 up 后 **15 秒**无租约 → 固定直连 `192.168.77.1/255.255.255.252`（电脑设 `192.168.77.2/255.255.255.252`，访问 `http://192.168.77.1/`）。
3. 兜底期间拔插网线 → 切回 DHCP 再试；PHY 初始化失败每 3 秒重试。
4. 串口日志 `[ETH] DHCP IP ...` / `[ETH] DHCP timeout 15s -> DIRECT fallback ...` / `[ETH] DIRECT IP ...`。

### Wi-Fi / BLE 板（`p4_network.h` / `p4_uplink.h` / `p4_dns_filter.h` / `s3xy_ble.h`，恢复参考版原实现）
- 热点 AP（默认 `192.168.4.1` / 可切 `100.100.1.1`）、Wi-Fi 中继（AP+STA+NAPT）、中继域名过滤 / 门户、联网检测应答
- S3XY 蓝牙（`/api/s3xy/*`）、弱供电模式（Wi-Fi 功率 8.5/19.5 dBm）
- 关闭热点 / 改 SSID / 改中继 / 蓝牙配对等全部与参考版一致

### 接口按板型运行时分发（`web_api.h`）
路由全部注册，处理器按 `p4BoardIsWifi()` 分发：

| 接口 | Wi-Fi 板 | ETH-M 板 |
| --- | --- | --- |
| `GET /api/wifi/status` 等全部 `/api/wifi/*`、`/api/system/wifi-off` | 参考版原实现 | 兼容应答：status 返回 `{"ssid":"以太网","ip":"<ETH IP>","networkState":"READY..."}`；uplink/filter 恒为关闭；其余写操作 409「Wi-Fi 已禁用 · 本固件走以太网」 |
| `GET /api/s3xy/stats` 等全部 `/api/s3xy/*`、`POST /api/features/s3xy` | 参考版原实现 | stats 返回 `bluetoothEnabled:false, btLocked:true`（界面蓝牙开关置灰）；其余 409「蓝牙已禁用 · 本固件不启用蓝牙」 |
| `/api/system/stats` | `networkState`=热点状态，`hostedHostVersion/hostedC6Version`=协处理器版本 | `networkState`=以太网状态（`READY/DIRECT/WAITING_DHCP/LINK_DOWN/PHY_INIT_FAILED`），`hosted*` 为空；两版都带 `boardType`、`ethIp/ethMask/ethGw/ethLinkUp/ethFallback` |
| `/api/snapshot` 的 `s3xy` 段 | 读真实注册表 | 固定关闭、0 台 |
| `/api/system/board` | 两版通用 | 两版通用 |

---

## 三·五、离车泊入（Away Park，移植自 `P4CAN-AwayPark` 的 B1 自动流程修复版）

两个板型都带这个功能（纯 CAN 功能，与网络后端无关）。页面入口：**更多功能 → 离车泊入** 卡片。
- 新增文件：`away_park_pure.h`（纯逻辑：0x293/0x24E/0x399 可配位解析、相位状态机、触发条件、0x102/0x2E1 车门判定、超时/退避）、`away_park_simulation_pure.h`（0x30A/0x3A1/0x3C2/0x102/0x2E1 注入改写）。
- 宿主改动（按来源工程「只搬离车泊入代码块」，未覆盖其它逻辑）：
  - `vehicle_logic.h`：状态变量 + `awayParkObserveDas399` + 离车泊入 runtime 整块（`awayParkBegin/Abort/Reset/Tick/Supported/EnabledApply/DasBitsApply`、仿真注入与还原、0x3C2 回发、车门原始帧快照等）+ `handle921` 里加 `awayParkObserveDas399` + `featureCfgLoad` 读 NVS `apEnabled` 与 `apDasR/apDasP/apDasW`。
  - `can_runtime.h`：三路 CAN 观察点接入（0x293、0x24E、0x399、0x3C2、0x30A/0x3A1、0x102/0x2E1），`awayParkTick(millis())` 在 CAN-A 任务周期里跑。
  - `web_api.h`：新增 7 条路由 —— `GET /api/away-park/stats`、`GET /api/away-park/das`（DAS 只读诊断）、`GET|POST /api/away-park/config`、`POST /api/away-park/begin`、`POST /api/away-park/abort`、`POST /api/away-park/reset`。
  - `p4can_forward.h`：补充 awayPark 全部前向声明。
  - `dashboard_source.html` → 重新烘焙 `index_html.h`：卡片（`apSw` 总开关、倒计时/车辆/车门/改写/进度/请求/诊断/车机状态/最近情况、`apBegin`/`apAbort`/`apResetBtn`）、`renderAwayPark`/`refreshAwayPark`（500ms 独立轮询）、`bindToggle('apSw')` 等。
- 操作流程（B1）：总开关常开仅授权 → 车上扣安全带/挂 D/踩刹车选好车位/轻踩油门解除手刹 → 选好车位且 0x399 ready 后自动开始注入（`wait_exit`）→ 下车先开门再全关门 → 原始 0x102/0x2E1 全关稳定 500ms → **20 秒倒计时** → 自动进入 BEGIN/PARKING；注入后 **120 秒**未完成即取消注入并还原原车帧；泊车完成/中止/复位自动还原原车帧。
- 关键时间参数：0x293 新鲜 **1200ms**（丢 >2s 判 FAULT）、0x399/0x39B 新鲜 **1500ms**、0x24E 车位 **1500ms**、车门原始帧 2000ms、去抖 500ms、倒计时 20s、注入超时 120s、ARMED 等待 30s、开始/泊车超时 120s、发送停滞 1.5s、条件失效宽限 1s、中止保持 1s、DONE/FAULT 回落 8s；0x293 注入补发 **100ms 起、失败退避到 400ms**（计数器相对上次发送单调 +1）。

### 2026-12-16 实车倒车抓包后的 P0/P1 修正（按实车数据核对）
实车 `research capture` 快照抓包（10 个快照点：PRE 5 个 / TRIGGER / POST 4 个）核对出的问题与已做修改：
- **0x3A1 校验种子**：实车 10/10 帧（mux0 5 + mux1 5）与 12-09 历史样本都是 `seed 0x14`，不是旧参考固件的 `0xC0`。改为**自动识别**（`awayParkSimulation3a1SeedMatchPure`：先后试 0x14 / 0xC0，用命中的种子重算），并在模板缓存里记住种子。
- **0x3A1 分页 + 兜底重发**：`(d6 & 15) == 2` 只对应 mux0 在席页（实车倒车阶段 0x3A1 变成别的页），改缓存最后一份合格 mux0 模板，注入期间若 100ms 没发出合格帧就用缓存模板补发（计数器递增）。
- **0x3C2 分 mux 缓存**：只把 `(byte0 & 3) == 0` 的 mux0 座椅开关页当模板（实车倒车阶段变成 mux1 `29 55…`），非 mux0 页不覆盖模板、不触发改写；模板有效期 30s。mux1 不再污染模板。
- **0x2E1 页门**：0x2E1 是 8 页 mux 帧（`mux = byte0 & 7`），只有 mux0 页的 byte6 bit1/2 是 `anyClosureOpen/anyDoorOpen`。非 mux0 页直接忽略（不更新模板/原始车门状态、不改写不发回，`awayParkSimulationApply2e1Pure` 也拒非 mux0）；否则实车门全关时会被别的页误判成"开门"。
- **车门全关判定**：以 **0x102 为主判据**（实车稳定 full-closed），0x2E1 mux0 只在新鲜时作旁证（它说开着才算开着，缺页/过期不阻断）；页面「车门状态」同步不再因 0x2E1 缺页显示"信号未齐"。
- **新鲜度阈值**：实车 0x293 / 0x399(0x39B) / 0x24E 都是约 500ms 一帧（2Hz），原 500/800/1000ms 阈值贴着一个帧周期，改为 1200/1500/1500ms。
- **0x293 注入节奏与计数器**：补发不再 20ms 高频（原为原车 25 倍频），改 100ms 起、失败退避 400ms；同一原车模板连发时计数器相对上次发送单调 +1（不再反复发同一个计数值）。
- **DAS 只看诊断接口**：新增 `GET /api/away-park/das`（只读）——返回 0x399/0x39B 最近原始帧、dlc、来源、age、apState、当前 ready/parked/waitBrake 位号与读数、64 位已置位列表、最近 60s 内翻转过位（用于在实车上标定 ready/parked 位号；默认 24/25/26 在普通倒车抓包里全程为 0）。
- 删除合入后无调用者的 `awayParkGearParkedFresh()`。
- **2026-12-16 第二轮修正（复查后清单）**：
  - 持续条件放宽：WAIT_EXIT/COUNTDOWN 只看 `enabled && !parked && stockFresh && slotFresh && slotType<=3`（`ready` 只用于 IDLE→WAIT_EXIT 触发与 ARMED→BEGIN，避免 ready 抖动把注入打断→还原原车帧→一开门挂 P）；条件丢失宽限 1s → 3.5s（页面同步显示 3.5 秒宽限倒计时）。
  - 引导页“可以开门”门槛：统计 `rewriting && simulationTxOk>0 && simulationLastTxAgeMs<=1000`（`rewriting` 只是闸门；“注入帧还没发出去”时横幅显示蓝色「正在注入… 先别开门」）。
  - 多路模板/回发：`0x3C2`（CAN1/CAN2）、`0x102`（CAN1/2/3）、`0x2E1`（CAN1/CAN2）由单槽改为**按总线各存一份模板**，回发/兜底按路分别发送（原来只回发最后看到的那一路，其它路的原车原值仍会被车机读到）。
  - 手动开始要求合法车位（`AWAY_PARK_TX_ERR_NO_SLOT` → 409「还没在车机上选好车位」；页面按钮在无合法车位时置灰，ARMED 的「退出待命」除外）；`0x24E` 全零页立即清车位状态、其它无效帧持续 300ms 清。
  - 还原帧：`awayParkSimulationRestoreStock` 改为 20ms 超时重试的阻塞发送（原非阻塞忙即丢）+ 按路还原 + 推进计数器并重算校验和（0x30A seed 0x0D、0x3A1 用记录种子），避免接收方当重复旧帧丢弃。
  - 诊断：`/api/away-park/stats` 增加 `simulationLastTxAgeMs`、`simulation3c2Valid/102Valid/2e1Valid`、`simulationTx30a/3a1/3c2/102/2e1`、`simulationRestoreCount`；`/api/away-park/das` 增加 `slotRaw/slotDlc/slotAgeMs/slotValidNow/slotTypeParsed`、`door102Raw/door102AgeMs/door102Closed/door102Fresh`、`door2e1Raw/door2e1AgeMs/door2e1Closed/door2e1Fresh`、`sim*` 同名字段。
- 0x30A 校验种子 0x0D（实车 10/10 通过）、0x102 门位、0x293 校验种子 0x95（30/30 通过）与实车一致，未改。

### 2026-12-19 修复（安全注入可靠性 / 失败自动复位 / 逐步手动测试 / 独立页面 / 离线回放 / 编译提速）
- **安全注入失败重试**：注入/回发不再一帧失败就丢。`canTxBarrierMutex` 忙或 `twai_transmit` 队列满时进入 12 槽重试表（同 ID+总线合并覆盖，最多 8 次 / 500ms，每 6ms 重试）；成功即停，只在失败时重试，不周期灌帧；由 CAN-A / CAN-B 任务轮询服务，非阻塞。
- **0x3A1 离座页也继续改写**：实车开门后原车 0x3A1 从在座页（d6 低 4 位=2）切到离座页（driverPresent=0）。旧逻辑忽略非在座页导致开门即失去“司机在座”伪装。现在每收到一帧原车 0x3A1（无论哪一页）就用缓存“在座页”模板推进计数器+重算校验回发一帧（同频约 2Hz，一帧对一帧，不灌帧），模板保持 300s。
- **0x102 整帧关门指纹**：缓存“关门干净快照”改为校验 `doorClosureStatusFront=2` 且 `frontLatchStatus=2`；开门帧按**该帧自身**状态触发回发整帧关门快照（修掉 A/B 两路跨任务共用全局标志导致偶发漏发）；`Apply102Pure` 兜底同时压回 `frontLatchStatus=2`。
- **不再因 ready 抖动关闸**：WAIT_EXIT/COUNTDOWN 持续条件改为 `授权 + 未 parked + 原车 0x293 新鲜 + 车位确认`（不要求 ready/dasFresh）；条件丢失 3.5s 宽限期内保持注入闸门打开，不再提前关闸导致开门挂 P。
- **失败自动复位回第 1 步**：超时/条件失效/发送停滞/ARMED 超时等失败统一 `FailAndReset`：停注入 → 排还原（非阻塞）→ 清空全部会话状态与锁存 → 关闭总开关授权（NVS 由主循环异步落盘，CAN 任务不写 flash）→ 页面回到第 1 步「打开总开关授权」，不再停在 FAULT/triggerBlocked；DONE 8 秒后自动回 IDLE（needRearm 防手滑循环）。
  （**授权关闭部分已被第二十二节取消**：失败自动复位现同样保留总开关授权，仅手动关总开关才关授权。）
- **一步步手动测试**：新增 `stepMode` + `POST /api/away-park/step`。每次调用只推进一阶段：①打开授权 → ②确认车位 → ③开始注入 → ④进入 20s 倒计时 → ⑤倒计时到点后发送开始泊车 → ⑥完成并还原 / 复位回第一步；逐步模式不自动推进，倒计时未到点拒绝抢跑（409）。网页新增「逐步模式」开关与「一步步测试：下一步」按钮。
- **离车泊入独立页面**：`更多功能` 只留入口卡片，离车泊入拆到独立页 `p-away`（`#away`）；按钮分组：流程控制（手动开始/中止/复位）、车位与安全帧（车位确认/立即注入/安全帧测试）、一步步手动测试、方向盘确认键；`立即注入` 在注入相位或安全帧测试开启时可用。
- **离线抓包回放**：`run_host_tests.ps1` 新增 `runtime_harness --replay <capture.csv>`，直接读 `capture/*.csv`（开门抓包 4 段 + 两份 live 抓包）喂给从固件抽出的同一份 runtime，验证：开门帧 100% 回整帧关门、0x3A1 离座页 100% 回在座页、0x3C2 OFF→ON、逐帧一一对应不多发、绝不往 PARTY 发；两种闸门（安全帧测试 / 自动 WAIT_EXIT）各跑一遍。
- **编译提速**：`build.ps1` 加 `--jobs 0`（16 核并行）；把每次变化的构建号从 `-DP4_BUILD_STAMP`（导致 `build.options.json` 每次变化、core 全量重编）移到独立小文件 `src/build_stamp.c`（`build_identity.py write-stamp` 生成、`source_hash()` 排除），日常改动只重编 sketch/变更文件 + 链接。旧 `build/cache/rev3/build.options.json` 含旧属性，首次会全量重编一次，之后增量秒级/分钟级。

### 2026-12-19 双引擎：上游基线原版流程并存（可一键切换对比）
- 在固件里同时保留两套离车泊入引擎：**当前版（修复）** 与 **上游基线（原版）**；运行时变量 `awayParkEngine` 切换，NVS `features/apEngine` 持久化。
- 上游基线 = `ldchenzee/P4CAN-AwayPark` git HEAD `3c112ed`（2026-12-11 半成品）逐条复刻：7 相位（IDLE/ARMED/BEGIN/PARKING/ABORTING/DONE/FAULT）、仅手动开始、总开关闸门常开 + 2 分钟自动关、0x293 按 20ms 周期重发、0x3A1 只认旧种子 0xC0 且在座页才回、0x3C2 只缓存不回发、不改写 0x102/0x2E1、DONE 不还原、FAULT 不自动回落、未清 lastTx 导致第二轮 FAULT(7)、0x24E 只认合法车位。独立 `apUp*` 状态，`can_runtime.h` 所有钩子按引擎分流。
- 切换：页面顶部「流程版本」按钮（当前版（修复）/ 上游基线（原版），带确认弹窗）；接口 `POST /api/away-park/config?engine=0|1`（需单独提交）。切换先停旧引擎并还原原车帧，切后需重新打开总开关。上游模式下安全帧测试/手动车位/方向盘键/逐步模式/DAS 位号配置一律 409 并隐藏入口，避免串功能。
- 安全适配（仅两处，不改流程结论）：上游引擎的注入/还原**永不往 CAN3(PARTY) 发**（被拦计入 `simulationBlocked`）；还原去掉原版 `delay(2)`。另加仅用于切换/复位的 `apUpReset()`。
- 上游基线模式下 `/api/away-park/stats` 返回 `engine:"upstream"` 及同名字段（`phase`/`txOk`/`enableRemainMs` 等），页面走专用渲染分支（隐藏自动流程 6 步与当前版专属按钮）。
- 详见 `docs/away-park-upstream-baseline.md`；宿主测试新增 `testUpstreamBaselineEngine`（79 项断言，`runtime checks=727 failures=0`）；页面状态模拟新增 8 个上游基线用例。
- **0x30A / `party30a` 测试开关（2026-12-19 晚，默认关）**：本车 0x30A 只在 CAN3(PARTY)，默认被 PARTY 禁发拦下（`simulationTx30a=0`）。新增 `POST /api/away-park/config?party30a=1|0`（NVS `features/apParty30a`，stats 上报 `party30a`）：打开后 0x30A 像上游基线一样“原车来一帧回一帧”，允许回到来源总线（两套引擎都生效），其它帧仍禁往 PARTY 发。实车实测（当前版 + 安全帧测试）：打开约 1 秒发 6 帧 0x30A → CAN3 `TxAccepted=6 / BusOffCount=6 / BusErrors=141 / State=bus-off`，自动恢复 6 次；关掉后 CAN3 回到 running 正常收帧。故默认关闭。
- **BEGIN/PARKING 阶段保持安全帧注入直到 parked（2026-12-19 晚）**：实车两次对比——下车关门 20s 到点失败（车机出现大方向盘提示）、人留车内则能开启。日志显示下车场景 20s 到点进 BEGIN 发 0x293 后 250ms 内 `reason=12` 自动复位：车机收到请求后进入“等待确认”（0x399/0x39B bit26 waitBrake=1），旧逻辑把 BEGIN/PARKING 的 `waitBrake/车门帧/ready 抖动` 当条件失效，立刻停注入+还原原车帧+关授权。现改为 BEGIN/PARKING 不再因这些条件取消注入，**收到 parked（且 DAS 新鲜）→ DONE 才停注入并还原**；硬失败仍只保留 120s 总超时(5)、原车 0x293 断流 >2s(6)、发送停滞 1.5s(7)、平台不支持。
- **下车后“请干预”根因 = 0x30A 座椅占位位没改写（2026-12-19 深夜）**：抓包证实下车后原车 0x30A byte0 由 `0x09`（占位+带扣）变 `0x08`（占位 0、带扣 1），而 0x30A 只在 CAN3(PARTY)、本板往 PARTY 发每帧 bus-off，所以一直没改写 → 车机看到“座位没人”，20s 到点收 0x293 后不进泊车、弹大方向盘“请干预”（0x39B waitBrake=1）。修复：① 新增 `seat30aAlt`（默认开，`config?seat30aAlt=0|1`）——0x30A 来自 PARTY 时改从 **BODY+CHASSIS** 各回发一帧改写帧（占位=1/带扣=1/推进计数器/重算校验），试探网关是否转发给 DAS；② 0x293 节拍收敛：BEGIN/PARKING 只跟原车 0x293 1:1 回发（CHASSIS 新鲜时 BODY 副本不回）+ 断流 1s 兜底（原来 100ms 刷屏：51s 发 666 帧并令 CAN1 bus-off 2 次）。第三路收发器 CTX(GPIO4)/RS 接线仍需检查（每次 TX 无 ACK→bus-off）。
- **0x30A 改为直接经 PARTY 回发 + `seatlog` 观察日志（2026-12-20 凌晨）**：实测 `seat30aAlt` 改路不可靠（抓包里 CAN3 的 0x30A 仍 9/10 为 0x08，仅偶发 0x09；0x39B waitBrake 仍 1，仍弹“请干预”）。按用户要求：`party30a` 默认改**开**——原车 0x30A 来自 PARTY 时改写帧（占位=1/带扣=1/计数器/校验）**1:1 直接回发 PARTY**（两套引擎都走）；`seat30aAlt` 默认改**关**。新增 `GET /api/away-park/seatlog`（RAM 环 160 条）：`k=1` 0x30A RX(变化/2s 心跳)、`k=2/3` 0x30A TX 成功/失败、`k=4` 0x399/0x39B RX(变化/2s 心跳)，`bus` 规则与字段见 `docs/away-park-upstream-baseline.md` 第九节。板端已刷 `B20261219_135435_108_d21bb37b24f1-rev3`，`seatlog` 回读正常，NVS 已置 `party30a=1 / seat30aAlt=0`。
- **「开门就挂 P 档」回归排查 + 修复（2026-12-19 深夜，`B20261219_143004_628_b6a468a4a338-rev3`）**：实车 7 轮流程 `beginCount=0`（5 轮 COUNTDOWN 后 1.25–3.5s `/abort`，2 轮 20s 到点 ready=0 条件失效），8 段开门抓包每次开门后 ≤0.5s 0x399 byte3 `0x81/0xE1→0xE0`（ready 掉）；`0x30A` 全程 `0x09`（占位保持），这轮直发没触发（`simulationTx30a=0`）；**CAN3 `TxAccepted=7 / BusOff=7` 与 7 次收尾还原一一对应**——`awayParkPrepareCleanup` 在 `party30a` 默认开后把缓存 0x30A 模板发到了 PARTY（还原期间 `p4CanAllRunning()=false` 还会连坐挡住 BODY/CHASSIS 注入）。修复：① 还原/清理永不发 PARTY（`awayParkPrepareCleanup`/`apUpRestoreStock` 改用 `awayParkSimulationTxBusAllowed`）；② `party30a` 默认关回、`seat30aAlt` 默认开回；③ 直发加自动降级：往 PARTY 发过 0x30A 后若 CAN3 busOff 计数变化 → `party30aDegraded=true`（stats 新字段），本开机不再发 PARTY，自动回退改路，重新开关可复位；④ `seatlog` 容量 160→240、心跳 2s→5s、0x30A 按总线 / DAS 按来源分别比较（不再互相刷掉，约覆盖 6–7 分钟）；宿主测试 `runtime checks=868/0`，新增 `testRestoreNeverSendsParty30a`。车机为何开门即退 ready 仍未定位（见 docs 第十节与下一轮「安全帧测试」验证建议）。
- **安全帧测试 + 就绪实测与 CAN3 未知发送排查（2026-12-19 深夜二，`B20261219_145224_178_4b6f9708562b-rev3`）**：①只开安全帧测试（无 ready）时 seatlog 全程 0x39B byte3 只有 0x80/E0（ready 从未置 1），开门挂 P 属普通逻辑；②就绪后（seg5 PRE 0x39B=0x81）开门 +0.5s byte3 就变 0x80（ready 掉）；COUNTDOWN 20s 到点 BEGIN(410.85s) 发出 0x293 开始码 → 车机进 waitBrake（0x399/0x39B=`08 06 DF 84`，byte3 bit26=1）=“立即干预”，从 ~411s 持续到 437.1s 车机自清（坐回座位 423.9s 后还挂 13s）；445.4s 中止回 idle。③新发现：BEGIN 后 CAN3 有未知发送→bus-off（第一轮 3 发 3 次；后续一轮 14s 内 109 发 109 次 bus-off，把 CAN3 打挂、连带 `p4CanAllRunning()` 变 false 挡掉 BODY/CHASSIS 注入并令 restore failed，最终 reason=7 自动关授权）——seatlog 无 bus=2 的 0x30A TX、party30a 也关着，away-park 各发送入口都有 TxBusAllowed 检查，找不到这条路径。修复：`p4_can.h::p4CanSendFrame` 在标准拓扑（非 YL）对物理 CAN3 加白名单——只放行 party30a 开启时的 0x30A，其它一律拦下不发并记 `p4CanPartyTxBlockedCount/LastBlockedId/Dlc/Ms`（stats 输出 `partyTxBlocked/partyTxLastId/partyTxLastDlc/partyTxLastMs`）；seatlog 的 0x30A TX 日志改为按总线“前 6 字节变化或 5s 心跳”限流（原 40 条/秒 6 秒刷爆 240 条环）。宿主测试 `runtime checks=876/0`。

> **2026-12-18：板端已恢复离车泊入读写与自动流程；安全提示文案改为「板端注入中 — 请以车辆提示为准」，不再把发送成功当作“可以开门”的确认。** 以下保留为协议记录，具体当前行为以本节上方及界面为准。

- 0x399 位号可配：NVS `apDasR/apDasP/apDasW`（默认 24/25/26），接口 `dasReadyBit/dasParkedBit/dasWaitBrakeBit`；诊断见 `GET /api/away-park/das`。
- 页面引导（2026-12-16 新增，2026-12-18 更新文案与流程）：离车泊入卡片保留 6 步分步引导动效——顶部安全横幅（灰=未授权 / 红=先别开门或已停止 / 蓝=板端注入中（车辆回执未确认，以原厂提示为准） / 橙=条件暂时丢失或倒计时） + 当前步骤大卡（第 N/6 步）+ SVG 环形倒计时（注入会话剩余、20 秒倒计时、泊车剩余、等待就绪 30 秒、条件丢失 3.5 秒宽限）+ 6 步 Stepper（已完成✓ / 当前呼吸光环 / 未开始）+ 6 格遥测脚注；每 500ms 用 `/api/away-park/stats` 刷新、每 250ms 刷新计时环。stats 新增 `armRemainMs`、`conditionsLostMs` 以及本轮发送/还原状态字段。
- 安全提醒：只在封闭场地测试，人站车外可随时点「中止」。

---

## 四、相对参考工程的全部改动

### A. 新增文件
| 文件 | 说明 |
| --- | --- |
| `board_id.h` | 运行时板型枚举 `P4BoardType`（UNKNOWN/ETHM/WIFI_C6/WIFI_C5）与 `p4BoardIsEth()/p4BoardIsWifi()/p4BoardIsC5()/p4BoardName()` |
| `board_detect.h` | 板型自动识别（NVS force/cache → MDIO PHY ID 探测 → ESP-Hosted 探测 C6/C5）、NVS 读写、`p4BoardBegin()` |
| `eth_network.h` | 以太网后端：IP101 初始化、DHCP、15 秒超时固定 IP 兜底（`ethNetworkPoll()` 仅在 ETH-M 板生效） |
| `hosted_clock_patch.h` + `src/p4_hosted_clock.c` | 可选的 ESP-Hosted SDIO 时钟覆盖（C5 用 20 MHz），用链接器 `--wrap=esp_hosted_sdio_set_config` 实现，替代参考工程的 C5 补丁对象 |
| `away_park_pure.h` | 离车泊入纯逻辑（0x293/0x24E/0x399 解析、相位、触发条件、车门判定、超时），移植自 `P4CAN-AwayPark` |
| `away_park_simulation_pure.h` | 离车泊入安全状态注入改写（0x30A/0x3A1/0x3C2/0x102/0x2E1） |

### B. 文件级改动
| 文件 | 改动 |
| --- | --- |
| `pin_config.h` | 同时定义 ETH-M 与 C6/C5 两套引脚/参数；`#include "board_id.h"` |
| `p4_network.h` | 恢复参与编译；`#if HOSTED_SLAVE_IS_C5` 改为运行时 `p4BoardIsC5()`（C5 设 20 MHz/SDIO，C6 不碰 GPIO6） |
| `p4_uplink.h` / `p4_dns_filter.h` / `s3xy_ble.h` / `p4_ble_security.h` / `p4_ble_crypto.h` / `s3xy_notify_pure.h` | 恢复参与编译（原参考实现，Wi-Fi 板运行时启用） |
| `power_mode.h` | 恢复 `<WiFi.h>`；`powerModeApplyWifi()` 按板型：Wi-Fi 板原实现，ETH-M 板空操作 |
| `can_gpio.h` | `p4CanGpioDefaultsPure()` 按板型返回默认 CAN 引脚；`p4CanGpioPinAllowedPure()` 按板型排除占用脚 |
| `P4-CAN-Universal-v3.29.3.ino` | 恢复 WiFi/BLE/hosted/网络头文件；NVS 之后调用 `p4BoardBegin()`；`p4BootNetTask`/`p4UpLoad`/`p4Flt*`/S3XY 任务/`powerModeApplyWifi` 仅 Wi-Fi 板；ETH 板走 `ethNetworkPoll`；`loop()` 按板型分支 |
| `web_api.h` | 去掉所有 `#if 0`，恢复 Wi-Fi/S3XY/门户原实现；新增 `*Compat` 兼容函数与 `*Dispatch` 运行时分发；`systemStatsToJson` 双模式；快照 s3xy 按板型读取；新增 `/api/system/board` |
| `p4can_forward.h` | 恢复 s3xy 原型；补充 compat 原型 |
| `can_core.h` | `bootCapWifiReadyMs` → `bootCapNetReadyMs`（两版通用就绪时间） |
| `vehicle_logic.h` | 合入离车泊入（状态变量、`awayParkObserveDas399`、runtime 整块、`featureCfgLoad` 读 `apEnabled/apDasR/apDasP/apDasW`） |
| `can_runtime.h` | 合入离车泊入观察点（三路 CAN 的 0x293/0x24E/0x399/0x3C2/0x30A/0x3A1/0x102/0x2E1）与 `awayParkTick` |
| `web_api.h` | 另新增离车泊入 7 条路由（含 `GET /api/away-park/das`）与 `awayParkStatsJson` / `awayParkDasDiagJson` / `httpAwayPark*` |
| `dashboard_source.html` / `index_html.h` | 删「关于」页（tab、`p-about`、`renderAbout/refreshAbout`、CSS、路由映射），底部 tabbar 5 列→4 列；顶部品牌与 `<title>` 改 `P4-3CAN-ETH-V1.1`；加入离车泊入卡片与 `renderAwayPark/refreshAwayPark`；已重新烘焙 `index_html.h` |

> 原 `disabled_shim.h` 已删除（蓝牙恢复编译后不再需要空实现）。

### C. 构建侧
- `build.ps1`：编译参数增加 `--build-property "compiler.c.elf.extra_flags=-Wl,--wrap=esp_hosted_sdio_set_config"`。
  反汇编已确认 core `hostedInit()` 的调用落到 `__wrap_esp_hosted_sdio_set_config`（写入 `clock_freq_khz` 覆盖值后跳转真实 `esp_hosted_sdio_set_config`）。
- **这个链接参数必须保留**，否则 C5 的 20 MHz 覆盖不生效（C6 / ETH 不设置覆盖值时行为与默认完全一致）。

---

## 五、编译 / 验证

```powershell
pwsh -ExecutionPolicy Bypass -File .\build.ps1 -SiliconRevision rev3      # postv3 芯片
pwsh -ExecutionPolicy Bypass -File .\build.ps1 -SiliconRevision legacy    # prev3 芯片
pwsh -ExecutionPolicy Bypass -File .\build.ps1 -SiliconRevision both      # 两个都要
python .\tools\make_release.py                                            # 发布包 + 镜像校验
python .\tools\make_offline_preview.py                                    # 离线预览页
```

FQBN：`esp32:esp32:esp32p4:ChipVariant=postv3|prev3,FlashSize=32M,PartitionScheme=app5M_fat24M_32MB,PSRAM=enabled,USBMode=hwcdc,CDCOnBoot=cdc,FlashMode=qio,DebugLevel=none`

> 2026-12-27 起按变体分 Flash（见第三十节）：`rev3-c5`（ETH-M / WIFI6-DB C5，32MB）→ `FlashSize=32M,PartitionScheme=app5M_fat24M_32MB`；`rev3`（C6 无线板，16MB）与 `legacy` → `FlashSize=16M,PartitionScheme=app3M_fat9M_16MB`（3MB APP×2 + 9.9MB FAT，含 OTA）。32MB 版的 C6 固件已废弃。

实测编译结果（构建号 `B20261218_210918_254_fce8cfb7a253`：修复离车泊入轮询闪烁 + 读写流程 + 6 步界面 + 构建追踪 + 板型自适应设置 + 黑匣子事件）：
- rev3（postv3）：`Sketch uses 1587804 bytes (33%)`，`Global variables use 87200 bytes (26%)`（剩余约 240 KB 堆），app.bin 1,588,544 B，ELF SHA-256 `2a8542638306fee7473b7007770501ce021ca9a0743577dc7f3e2d47b4d15a2c`
- legacy（prev3）：`Sketch uses 1586548 bytes (33%)`，`Global variables use 87200 bytes (26%)`，app.bin 1,586,816 B，ELF SHA-256 `dde50ec9b15e77675de35dbd3194967df2c456e8c6e48555a1c69838f7f4484a`
- 双端界面 SHA-256 `1e4e7b30d43b9bba3ee525cbe2d4aeb06d90e5f147feea4aa8609fb544ac144d`（gzip 75,206 B），构建脚本已校验 app/merged/ELF/UI 一致。

ELF 中同时包含两套后端符号：`ethNetworkPoll`、`esp_eth_*`、`esp_eth_phy_new_ip101`（ETH）与 `hostedSetPins`、`hostedGetSlaveTargetName`、`s3xyMapperTask`、`BLEDevice`（Wi-Fi/BLE），以及 `hostedSetSdioClock` / `__wrap_esp_hosted_sdio_set_config`；离车泊入符号 `awayParkTick` / `awayParkBeginLocked` / `awayParkObserveDas399` / `awayParkObserveSlot24E` / `awayParkStockObserve3c2` / `awayParkSimulationObserveDoor` / `awayParkRawDoorSnapshot` / `awayParkStatsJson` / `httpAwayPark{Begin,Abort,Reset,Stats,Update}` 在双端 ELF 中均有。

发布包：`release/P4-3CAN-ETH-V1.1-<构建号>/` 与同名 `.zip`（`firmware/rev3|legacy/app.bin` 即 OTA 包、`merged.bin` 为 32 MB 整片镜像；`tools/esptool.exe`、`tools/flash.py`、`一键刷机.bat`、`固件信息.txt`、`build-info.json`、`SHA256SUMS.txt`）。每次构建号不同，旧发布目录不会被覆盖。

刷写：
- 整片线刷（推荐首次）：`esptool --chip esp32p4 -p COMx -b 460800 write_flash 0x0 firmware/<rev3|legacy>/merged.bin`
- 只更新 app（保留 NVS 配置）：`write_flash 0x10000 .../app.bin`，或网页「系统 → 固件更新」上传 `app.bin`
- 同一个包刷 ETH-M 板或 Wi-Fi 板都可以，板型由固件开机自动识别。

---

## 六、离线预览

`preview/ui-preview.html` 单文件离线预览页（模拟数据），当前模拟 **ETH-M 板** 行为（`/api/wifi/status` 显示「以太网」、蓝牙置灰等）。支持 `#home / #more / #cap / #set`。
离车泊入 mock 支持读写流程与 6 步引导（`/api/away-park/stats` + `/api/away-park/das`，默认总开关关闭；拨开关/手动开始/中止/复位可预览界面状态）。抓包页有「设备事件」黑匣子卡片（`/api/system/events` 与 `/api/system/events.csv`）；设置页按板型切换以太网/Wi-Fi 卡片。
`python tools/make_offline_preview.py` 重新生成（`?board=eth|c6|c5|direct|down|unknown` 可预览不同板型/网络状态）；`preview/ui_*.png` 为截图（浅色主题卡其浅绿底色 `--bg1:#edf1df / --bg2:#dde6c8`）。

---

## 七、注意与限制

- **首次开机探测耗时**：NVS 无缓存时，ETH-M 板仅毫秒级 MDIO 探测；Wi-Fi 板需等 ESP-Hosted 初始化（参考值 0.4~1.2 秒，C5 若 40 MHz 起不来会多一次 20 MHz 重试，耗时更长）；识别成功后写入缓存，之后开机不再探测。
- **NVS 缓存随 NVS 走**：OTA / 只刷 app 会保留 NVS（也会保留板型缓存）。同一块板换板型时用 `POST /api/system/board?force=...` 指定，或 `force=0` 清缓存重新探测；全量线刷不勾擦除 NVS 也是同样道理（工厂全新 NVS 会重新探测）。
- **C5 SDIO 20 MHz**：通过链接器 `--wrap` 改写 `esp_hosted_sdio_set_config` 传入的 `clock_freq_khz` 实现，未修改工具链 / 预编译库；C6 不设置覆盖值（保持默认 40 MHz）。
- **设置页按板型显示**：ETH-M 只显示以太网卡片（访问地址、DHCP/直连、链路速率、MAC、网络诊断、复制地址）并且不请求 `/api/wifi/*`、`/api/s3xy/*`；Wi-Fi C6/C5 才显示热点、中继、域名过滤、蓝牙和弱供电。未识别板型只显示提示卡片。
- **黑匣子事件**：`blackbox_pure.h`/`blackbox.h` 固定 96 条 RAM 环形缓冲（约 2 KB），记录启动/复位原因、板型、网络状态、CAN 上下线与 Bus-Off/恢复、离车泊入阶段、OTA、重启/恢复出厂/板型强制等关键事件；不含原始 CAN 帧、不持久化、重启清空。写入只在 setup/loop/web 低优先级任务发生，CAN 收发任务不调用；`GET /api/system/events`、`GET /api/system/events.csv` 只读导出。
- **CAN 优先调度**：`canA`/`canB` 同为优先级 5、绑核 1，Web 为优先级 1、绑核 0；`awayParkTick` 放在 CAN-B 当轮收发与周期服务之后，收尾还原每轮最多一个非阻塞发送项（250ms 截止），不使用带等待的 TX 互斥锁/延时。Web 等外部请求不会抢占 CAN 核。构建与测试只能核对结构与状态机，**实车总线时延/车机是否重启仍需实车或台架测量**。
- **构建追踪**：`build.ps1` 先烘焙最新 `index_html.h`，生成一次构建号并双端共用；`tools/build_identity.py` 校验 app/merged 一致、ESP app 内嵌 ELF SHA-256 与本地 ELF 一致、界面 SHA-256 与烘焙一致、构建期间源码未变。镜像只读取镜像自带的 ELF 指纹，不在设备上计算整片哈希。`tools/make_release.py` 生成 `release/P4-3CAN-ETH-V1.1-<构建号>/` 与同名 zip、`build-info.json`、`SHA256SUMS.txt`，拒绝覆盖已有发布目录/zip。
- **未实机验证**：本轮只完成宿主测试、双端编译、指纹/发布包校验与离线预览；以下必须上板或台架确认：CAN 两个任务的优先级对实际车机通信时序的影响（含实车/台架 TX 延迟测量）、ETH-M 网卡诊断卡片实机数据、Wi-Fi C6/C5 板型卡片、黑匣子事件真实触发、失败回绕/恢复时序、离车泊入读写流程（前置条件、20 秒倒计时、开始码、中止/还原及车辆端实际反应）。板端发送计数仍不能证明车辆已接受或允许离车，请以车辆原厂提示为准。
- 参考工程上游未声明开源许可证，本工程沿用相同声明：仅供个人学习研究，禁止商用与二次分发。


---

## 八、2026-12-20 追加：CAN3 发送诊断测试接口

- 新增 `POST /api/system/can3-tx-test`（`GET` 查最近结果）：不依赖离车泊入/NAG 回显，直接验证物理 CAN3(PARTY) 发送是否正常。
  参数：`count` 1..10（默认 1）、`id` 0..0x7FF（默认 0x7FE，拒绝 0x370）、`dlc` 0..8（默认 8）、`data` 十六进制 ≤16 字符、`gapMs` 20..200（默认 50）。
  测试窗口内只临时放行该测试 ID（`p4CanPartyTxTestActive/testId`），一旦检测到 CAN3 bus-off 立即停发；返回 `result=OK/BUS_OFF/TX_REJECTED/PARTIAL/ABORTED` 及前后计数。
- 说明：标准拓扑 CAN3（PARTY）TX 白名单为**默认拒绝**——只放行 `party30a=1` 时的 0x30A 与上述测试窗口 ID。当前被拦的实际对象是 NAG 扭矩回显 0x370（`method=TORQUE+SCROLL` 时约 40Hz 尝试），拦截原因：本板往 PARTY 发帧实测必 bus-off；白名单是保护 CAN3 不掉线的安全闸。若测试接口 `result=OK` 再考虑带自动降级保护地放行 0x370。（2026-12-24：CAN3 硬件已修好，已按带 bus-off 自动降级的方式放行，见第十五节。）
- 本轮构建：`B20261220_151340_594_38fde017d105-rev3`（app SHA-256 `4a28f1ff050b6bff5a1b4f4fc66119c21e6da989e0c189758b0444738c2ce332`）。


---

## 九、2026-12-21 追加：ESP32-P4-WIFI6-DB（C5）支持

- 新板 **ESP32-P4-WIFI6-DB**（ESP32-P4 rev3.2 + 32MB Flash + 板载 **ESP32-C5**）已支持，但需用 **C5 专用构建**：
  `build.ps1 -SiliconRevision rev3 -HostedSlave c5` → 产物 `build/local/rev3-c5/`（构建号后缀 `-rev3-c5`）。
- 为什么不能一份固件通吃：核心 3.3.12 的 `libespressif__esp_hosted.a` 写死 C6（chip id 13），接 C5（id 23）启动即 `Identified slave [esp32c5] != Expected [esp32c6]` 断言重启。
  C5 构建用 `tools/patch_c5_hosted.py` 生成 `build/c5_hosted/transport_drv_c5.o` 覆盖 `transport_drv.c.obj`（与上游 `P4can-universal-noreboot-plus-git` 同款），并保留 `--wrap=esp_hosted_sdio_set_config` 的 C5 20MHz时钟支持。
  **C5 构建不适用于 C6 板**；默认 `-HostedSlave c6` 的 rev3/legacy 构建（ETH-M + C6）不变。
- 首次刷 WIFI6-DB 必须整片写 `merged.bin` 到 `0x0`（原厂分区表把 factory 应用放在 0x110000，与本固件 app0@0x10000 不兼容，app-only 不会启动）；C5 协处理器固件在自身 Flash，不受影响。
- WIFI6-DB 的 C5 SDIO 引脚与固件一致（CLK18/CMD19/D0–D3 14–17/RST54）；选好车型后 CAN 默认引脚：BODY 4/5、CHASSIS 2/3、PARTY 26/27。
- 本轮构建 `B20261221_160409_823_957f2d7c7e75-rev3-c5`（app SHA-256 `292411edf13e3d3f9d465ed111f35b646878331a7a2937d389e28b2b682b5b97`）已整片刷入 WIFI6-DB 并验证：`boardType=WIFI-C5`，热点 `P4-CAN-0000` / `192.168.4.1` 可访问。


---

## 十、2026-12-21 追加：P4-3CAN-ETH-WIFI-V2.0 与新版一键刷机

- 固件版本串/界面标题改为 `P4-3CAN-ETH-WIFI-V2.0`；统一固件 `rev3-c5`（构建 `B20261221_170039_187_71601ad81bf0-rev3-c5`）同时支持 ETH-M 有线板与 ESP32-P4-WIFI6-DB（C5）无线板，开机自动识别板型（不支持 C6 无线板）。
- 一键刷机重做：旧 bat 在 cmd 下因 UTF-8 中文 + `chcp 65001` 解析异常（`'c5'`、`'输入'` 被当成命令）。
  新 `一键刷机.bat` 为纯 ASCII 包装器 → `tools\flash_auto.ps1`（UTF-8 BOM，兼容 Windows PowerShell 5.1/7）：
  自动枚举串口（优先 CH343/CH340/CP210）→ `esptool --chip esp32p4 flash-id` 自动探测 ESP32-P4 → 整片刷 `firmware\rev3-c5\merged.bin` 到 0x0（921600 失败降级 460800；支持 `-DetectOnly`）。
- 测试包：`release\P4-3CAN-ETH-WIFI-V2.0\` + `release\P4-3CAN-ETH-WIFI-V2.0.zip`（sha256 `21f2497d2dabe335843c9c3360e4b9321a84939d89ad2559bc91a98d2d922c23`）。
  已用包内脚本在 Windows PowerShell 5.1 实测自动检测与整片刷写 COM7 的 WIFI6-DB，刷后 `fwVersion=P4-3CAN-ETH-WIFI-V2.0`、`boardType=WIFI-C5`。


---

## 十一、2026-12-21 追加：默认热点改名 JIANG-P4-3can + 上电自动关热点 + BLE 接口

- **默认热点**：SSID 默认 `JIANG-P4-3can`（密码默认仍 `12345678`）；面板 Wi-Fi 卡片与「恢复默认」文案同步。NVS 存过自定义 ssid/password 的仍优先。
- **上电自动关 Wi-Fi 热点**：默认上电 **10 分钟** 后自动关闭（NVS `wifiap/autooff`，0 = 不自动关，上限 1440 分钟）。
  接口 `POST /api/wifi/ap/autooff?minutes=N`；`GET /api/wifi/status` 新增 `autoOffMin / autoOffRemainMs / uptimeS`；设置页 Wi-Fi 卡片新增分钟输入/保存/剩余时间。
  到点用 `wifiApShutdown("auto-off")` 只停热点/中继/DNS 并切 `WIFI_STA`，**不关 Wi-Fi 驱动**，ESP-Hosted 与 BLE 保持在线；重启后热点恢复、计时重算。
- **BLE 接口（供后续 App）**：新增 `ble_api.h` + `api_bridge_ws.h`（`P4WebServer : WebServer` 捕获层，BLE 与 HTTP 共用 `p4ApiExecMutex` 串行）。
  - 广播名 `JIANG-P4-3can`；GATT NUS 风格：Service `6E400001-B5A3-F393-E0A9-E50E24DCCA9E`、RX `6E400002-…`（写，需加密）、TX `6E400003-…`（Notify）。
  - 协议：写 RX 一行 JSON `{"id":1,"method":"GET","path":"/api/system/stats"}`（`\n` 结尾，也支持 `POST` 带 `body` 或 `GET /api/...` 极简写法），TX Notify 回 `{"id":1,"ok":true,"status":200,"body":{…}}`（大响应分片，拼到换行）；只允许 `/api/` 路径（403），未知路由 404。
  - 配对：Just Works + LE Secure Connections + Bonding（NVS 持久化），连接即发起 Security Request；`GET /api/ble/status` 查状态，`POST /api/ble/forget` 清绑定。
  - 修复：通知改用 `ble_gatts_notify_custom` 检查 ENOMEM 退避重试 + MTU 相关分片/节流；连接后请求快速连接参数（15~30ms）；与 S3XY BLE 共存不再 `BLEDevice::deinit`。
- **最终构建** `B20261221_213631_011_b1a5a9f90aae-rev3-c5`（app SHA-256 `c559455ab982138cd0628232c23ec91406775d889095c6d7a1c327950a73409c`，merged SHA-256 `46bbb704ccfd718a5384958912518fa9a12b80a293d6d236bc9aa93a5f8a7880`）。
  实测：热点 `JIANG-P4-3can`/`12345678` 可连；`autoOffMin=10`、`minutes=1` 约 3 秒关热点且 BLE 仍可调用接口并改回 10，复位后热点恢复且配置持久化；BLE 8/8 通过（配对、GET/POST、6.5KB stats、403/404）；宿主测试全过；面板页含新控件。
  测试包已用该构建重打：`release\P4-3CAN-ETH-WIFI-V2.0\` 与 `release\P4-3CAN-ETH-WIFI-V2.0.zip`（16,105,559 字节，sha256 `faea9242ba22a6d33e5601bf33c942d0dc72ab435400ab5430e3d5d6b95944b9`）。


---

## 十二、2026-12-22 追加：P0 防车机重启 / P1 离车泊入 / P2 召唤解锁 / P3 Wi‑Fi·BLE

- **P0 防车机重启**：`can_core.h` 新增 `vehicleSleepSeq / vehicleWakeSeq`；`canSupervisorTask` 在车机休眠/唤醒时更新并触发 `eapNrOnVehicleWake()`——
  唤醒即清 P 档窗口并重新 10 帧/20 ms 补发缓存 0x331（过 TLSSC 门禁与 TX 屏障）；`/api/eap-norestart/stats` 新增 `wakePrimeCount/wakePrimeOk/wakePrimeFail`，`/api/system/stats` 新增两个序号。
- **P1 离车泊入**：
  - 删除上游基线流程 / 逐步手动测试 / 手动开始（`/api/away-park/step`、`/api/away-park/begin` 与页面相关控件全部移除，只保留内部测试入口）；
  - 自动 P 档复位：检测到新鲜 gear==P（begin/parking 或本会话非 P 后回 P）立即停注入+还原+清状态+关授权（原因码 13，`stats` 新增 `autoParkResetCount / simFailStreak`；**授权关闭部分已被第二十一/二十二节取消**，自动 P 与失败复位均保留授权）；`WAIT_EXIT/COUNTDOWN` 条件短时丢失只暂停，不再误复位；连续注入失败 ≥5 次触发失败复位；
  - `party30a` 默认开（直发 PARTY）、`seat30aAlt` 默认关，旧 NVS 一次性迁移 `apParty30aFixV1`；保留 CAN3 bus-off 自动降级改路。
- **P2 召唤解锁**：`summonRangeUnlock` 改为三路观察 0x309/0x3DB/0x3DC 并按来源总线原路回发（0x3DB 实测在 BODY/CAN1），`vehicleWakeSeq` 变化清旧坐标；
  `/api/summon-range-unlock/config` 新增 `stockBus / gpsBus / goalBus / stockRx / goalRx`。
- **P3 Wi‑Fi / BLE**：热点随车辆休眠自动关闭、唤醒自动恢复并重新计时（手动关不恢复），`/api/wifi/status` 新增 `sleeping/userOff/apActive/activeSinceMs/wakeRestoreCount/sleepShutdownCount/lastWakeRestoreMs/lastShutdownKind`；
  BLE 新增栈初始化 20 s 超时、未加密 10 s 重试/终止、广播 5 s 看门狗、配对观测计数，`/api/ble/status` 新增对应字段。
- **构建**：`B20261222_101012_852_8cbc2da0d1fc-rev3-c5`（app SHA-256 `0f2bf9491c97b88d825ca0683173b9a0948d1656821871ed113c6ba70141f277`，merged SHA-256 `6de683716982304e5d88e856a97950ca9e107b8bbcf05ce4b42b59ebaa7fa2f4`）。
  宿主测试全过（runtime 829/0、awaypark 195/0、blackbox 122/0、replay 126/0、面板仿真 25 状态 0 失败）。
- **测试包**：已用该构建重打 `release\P4-3CAN-ETH-WIFI-V2.0\` 与 `release\P4-3CAN-ETH-WIFI-V2.0.zip`（16,095,097 字节，sha256 `9693103bf1fcb49d40e3187a953e3986ecb352b2848de1637f0b9ccd1f0af6a4`）。
- **待办**：该构建尚未刷板实测（交付时板子未连接、无 COM 口）；接上板子后按说明文档第十八节清单做板端验证。

- **P4 车型自动识别（一期 · 纯被动）**：首配页新增「自动识别车型」卡片；固件只收帧记指纹，**不向车发任何诊断请求**（已确认暂不做 UDS 读 VIN）。
  - 新增 `vehicle_detect_pure.h`（纯逻辑：角色/代际标记表 + 判定 + 置信度，可离线回放）与 `vehicle_detect.h`（板上观察器 + NVS 标记）；
  - 指纹表来自 2026-12-18 三份实车抓包逐总线统计：CAN1(BODY) 独占 251 个 ID、CAN2(CHASSIS) 70 个、CAN3(PARTY) 44 个；三路共有的 18 个（0x118/0x129/0x102/0x293/0x20E/0x7FF…）不作判据；
  - 只判「行为类」，不猜车型名字：标准拓扑+老平台 → 老款 3/Y（profile 3，转向=有拨杆）；标准拓扑+新平台 → 焕新 3/Y（profile 4，转向=无拨杆）。固件里 Juniper≡Highland、Y Legacy≡3 Legacy，行为本就等价；**Model Y L 暂无实测指纹表，保持手动选择**；
  - 保守门槛：单条线角色 ≥3 种标记且比次强多 ≥2、平台代际 ≥2 种标记且老/新证据不冲突、采样 ≥200 帧、置信度 ≥70 才自动套用；证据冲突或不足一律不判定（宁可让人选，绝不猜错路由）；
  - 接入点：`can_runtime.h` 三路 RX（CAN A 预取循环 / CAN B 收帧 / 第三路 drain），**独立于 profile，setup mode 下也在跑**（换挡引擎在 setup mode 整个挂起，不能指望它）；
  - 接口：新增 `GET /api/profile/detect`、`POST /api/profile/detect/start`；`GET /api/profile/status` 新增 `autoDetectState / autoClass / autoClassLabel / autoConfidence / autoGeneration / autoRecommendedProfile / autoRecommendedTurn / autoEligible / autoSaved`；`POST /api/profile/select?source=auto` 只接受与识别结论一致的车型（不一致 409）；
  - 首配页：识别成功 → 自动预选车型 + 6 秒倒计时「自动保存并重启」（点「改用手选」或手动点任何车型/转向即取消）；识别不出 → 完全维持原来的手动流程不变；
  - 宿主测试：新增 `test_vehicle_detect_pure.cpp`（45 项 / 0 失败），三份真实抓包接进回放（按 **physical_bus** 喂入，让识别器自己认角色）：认成 BODY/CHASSIS/PARTY → `STANDARD_LEGACY`，置信度 100。
- **构建（最新）**：`B20261222_192048_026_69aebfa89063-rev3-c5`（app SHA-256 `dfb5cbc02a444d7dfc9203fb24127dc2a9783bcbacfa6e8f24e5b8076562ea42`，merged SHA-256 `ecb46389b24c36396ba65aa355c47fe8dc45d49ca6519351209b5d682275a9e3`，ui SHA-256 `abdef1381487e767b856c82bb5e8861e93004a27dd03358094ae9fa1cf096545`）。
  宿主测试全过（runtime 829/0、awaypark 195/0、blackbox 122/0、vehicle-detect 45/0、replay 159/0、面板仿真 25 状态 0 失败）。
- **测试包**：已用本构建重打 `release\P4-3CAN-ETH-WIFI-V2.0\` 与 `release\P4-3CAN-ETH-WIFI-V2.0.zip`（16,108,153 字节，sha256 `fbaaff85fc6117194d8626701e8cd9bcc8c6e603d7e7995506746350a381297e`；包内「测试说明.txt」与「双引擎-上游基线流程说明.md」已含 P4 章节）。
- **待办（板端）**：`B20261222_192048_026_69aebfa89063-rev3-c5` 尚未刷板（交付时本机无 COM 口）。接上板子后按说明文档第十八/十九节清单做板端验证，
  其中新增：`GET /api/profile/detect` 在实车上认出 `STANDARD_LEGACY`（老款 3/Y，本车）且 `autoEligible=true`；首配页自动预选并倒计时保存可用；手动改选后不再自动覆盖。

---

## 十三、2026-12-24 追加：0x331 休眠期补发门控（锁车后再上车车机连续重启）

- **排查结论：不是 0x339**。全仓 0x339 只有一个**手动**发送点（`service_settings.h` 的 `serviceModeTransmitOn`，入口仅
  `POST /api/service-mode/enter`，RAM 状态、不落 NVS、12 s 过期、最多 24 帧）；休眠/唤醒/上电路径都不发 0x339。
  休眠→唤醒自动补发的是 **0x331**（`eapNrOnVehicleWake()`，`can_runtime.h:1440-1461`）。
- **修掉的缺陷**：车锁车休眠后 `gateParked` 会在 5 s 后回落到「假设 P 档」（`summonV26CompatTickPure` 的兼容兜底），
  原车 0x331 断流 >2 s 时 `eapNrTick()` 会重新开窗，往睡着的车总线灌最多 40 帧 0x331（约 116 s），板子常电时可能把车机反复拉起。
  现在 `eapNrTick()` 前置 `if (recoverySleeping || !eapNrVehicleAwake(now))`（任一路 1.5 s 内收到过帧才算醒着），休眠/静默期间一帧不发；
  唤醒仍由 `eapNrOnVehicleWake()` 10 帧 / 20 ms 补发。`GET /api/eap-norestart/stats` 新增 `sleeping / busAwake`。
- **结构守卫**：`tools/host_tests/check_can_priority.py` 增加 2 条源码检查（门控存在、门控在 `canTxTwaiTransmit` 之前）。
- **构建（最新）**：`B20261224_113322_019_9c825e602af7-rev3-c5`（app 1,629,632 B，app SHA-256 `a285bcb53ddfc79c28479d4e06b302ddccff7a098df86945ec20a119d40677fa`，
  merged SHA-256 `5e8d9660e2d3396f5d4bd76efb26be773120f95a3ef59dde4a31dc15a427d436`，elf SHA-256 `6fc845b939efef22ff0833f00a52783c0f4ba4c40880e0b12e536f1268876dc2`，
  ui SHA-256 `abdef1381487e767b856c82bb5e8861e93004a27dd03358094ae9fa1cf096545`）。
  宿主测试全过（CAN guards 17/0、awaypark 195/0、blackbox 122/0、vehicle-detect 45/0、runtime 829/0、replay 159/0、面板仿真 25 状态 0 失败、设置页 9 项 0 失败）。
- **测试包**：已用本构建重打 `release\P4-3CAN-ETH-WIFI-V2.0\` 与 `release\P4-3CAN-ETH-WIFI-V2.0.zip`（16,110,208 字节，sha256 `3236a007a00757c9d9c504cdfa61d446c588a1bbdfccf99889ae36214db6c92e`）。
- **待办（板端）**：尚未刷板。锁车休眠后 `/api/eap-norestart/stats` 应为 `sleeping=true / busAwake=false` 且 `replayOk` 不涨；
  唤醒瞬间 `wakePrimeCount` +1、`wakePrimeOk` +10；另核对 `/api/service-mode/stats` 的 `txB0/1/2` 恒为 0。
  `docs/` 里 15 页说明书仍标 12-22 构建号，如需对齐再重出 PDF。

---

## 十四、2026-12-24 追加：0x331 极限加固（RX 入帧即唤醒 + 60 s 10 Hz 快铺 + 驻车逐帧改写 + 等级跟随）

用户选择「直接做极限加固」，在第十三节休眠门控之上再加 4 道：

1. **RX 入帧即唤醒监督**：`can_runtime.h` 新增 `canWakeNotifySupervisor()`，三处 CAN RX 入帧（原生 A 路、TWAI、第三路 `p4CanDrainExtra`）
   在 `recoverySleeping` 时 `xTaskNotifyGive(canSupervisorHandle)`；监督任务结尾 `vTaskDelay(100)` 改为 `ulTaskNotifyTake(pdTRUE, 100)`。
   唤醒响应从「最多等 100 ms」变为「收到第一帧立刻处理」。
2. **唤醒 / 上电后 60 s 10 Hz 快铺**：`eap_norestart.h` 新增 `EAP_NR_FAST_WINDOW_MS 60000 / EAP_NR_FAST_PERIOD_MS 100 / EAP_NR_FAST_MAX_FRAMES 600`，
   `eapNrBootPrime()` 与 `eapNrOnVehicleWake()` 补发成功时开快铺窗口；`eapNrTick()` 在 stockFresh 让位之后、慢窗口之前走 100 ms 分支；
   发送动作抽成 `eapNrReplayOnce(now)`（TX 屏障忙返回 false 且不推进时间戳）。`GET /api/eap-norestart/stats` 新增 `fastSent / fastLeftMs`。
3. **驻车逐帧改写不再限流**：`vehicle_logic.h` 的 `doInjectTlsscRestore` 删掉 0.5 s 限流分支与 `TLssc_PARK_STOCK_GAP_MS / TLssc_PARK_MIN_PERIOD_MS`，
   原车 0x331 每来一帧就立刻补发一帧。
4. **缓存补发等级跟随配置**：`eapNrObserve331` 改写 0x331 时高 2 位保留、低 6 位取 `grade331 = fsdHideGradeFor331()`（不再写死原值），
   与 `fsd_hide` 设置里的隐藏等级保持一致。

- **结构守卫**：`tools/host_tests/check_can_priority.py` 再增 3 条（10 Hz 快铺常量与分支、`xTaskNotifyGive(canSupervisorHandle)` + `ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(100))`、
  `canWakeNotifySupervisor();` 调用点 ≥3），守卫总数 20，全过。
- **构建（最新）**：`B20261224_115630_563_c2a4aaa2e3c7-rev3-c5`（app 1,630,032 B，app SHA-256 `c36d2d7061c15e46a2ce05b9eed425b50171105ca834ab54346defca4af0d2f4`，
  merged SHA-256 `e6c94056cc5963d4bae7269264e397a943dbe5b105ad9f278e2531c758b33ba7`，elf SHA-256 `eff220828003751e375943f0869c43352e39b8fd2a3b60540010c7b73fb89e6d`，
  ui SHA-256 `abdef1381487e767b856c82bb5e8861e93004a27dd03358094ae9fa1cf096545`，source SHA-256 `c2a4aaa2e3c700b6a7053e76ff9cc1bdd2e1e6b3fb593a3a9e9e7663212b2a8d`）。
  宿主测试全过（CAN guards 20/0、awaypark 195/0、blackbox 122/0、vehicle-detect 45/0、runtime 829/0、replay 159/0、面板仿真 25 状态 0 失败、设置页 9 项 0 失败）。
- **测试包**：已用本构建重打 `release\P4-3CAN-ETH-WIFI-V2.0\` 与 `release\P4-3CAN-ETH-WIFI-V2.0.zip`（16,111,826 字节，sha256 `7406be413e8a6da6226b3ae1a308e1a890f1f60dcc4507aac44e4b37ccd3b9e6`）；包内「测试说明.txt」已加 `【2026-12-24 更新（0x331 极限加固）】` 段。
- **说明**：本轮与上一轮（门控版）都**尚未刷板**。加固只能把窗口压到极限，不能改变「车机只在自身启动时读一次 0x331」这一物理事实；
  若本车车机软件 ≥2026.14（上游已标注该版本对 0x331 改写封堵），则这条链本身失效，重启另有原因。
- **待办（板端）**：接上 P4 3CAN 板（COM7 或整片 merged）后，锁车休眠 → 上车，观察 `/api/eap-norestart/stats` 的
  `sleeping / busAwake / fastSent / fastLeftMs / wakePrimeCount / wakePrimeOk / replayOk`，并核对 `/api/service-mode/stats` 的 `txB0/1/2` 恒 0。


---

## 十五、2026-12-24 追加：NAG 扭矩回显 0x370 放行（CAN3 硬件修复）+ bus-off 自动降级（已被第十六节完全放开取代）

用户确认 CAN3 发送硬件已修好，要求把「转矩免打扰」（NAG 提醒抑制的扭矩通道）改成真的发出去。本轮改动：

1. **白名单纯逻辑**：`can_party_tx_whitelist_pure.h` 的 `p4CanPartyTxAllowedPure(isYl, allow30a, allowNag370, testActive, testId, stdId)`
   标准拓扑新增 `allowNag370 && stdId == 0x370u` 放行（`p4_can.h` 传参）。
2. **放行开关 + 降级**：`p4_can.h` 新增 `p4CanPartyTxAllowNag370 / p4CanPartyTxNag370Degraded / ProbeMark / ProbeArmed` 与
   `p4CanPartyTxNag370CheckDegrade() / ProbeArm()`；`p4CanSendFrame()` 对 PARTY 的 0x370 先查降级再判白名单（`allow && !degraded`），
   放行后记 busOff 基线；下一帧发现 CAN3 busOff 计数增长 → 本开机内降级停发（此前历史：40 Hz 回显帧不允许把 CAN3 持续打挂）。
3. **配置同步**：`can_core.h` 新增 `nagParty370AllowSync(const NagConfig&)`（`enabled && 方式用到扭矩 && 车型支持扭矩`），
   在 `nagCfgCommit()`、`nagCfgLoadSafeDefaults()`、`nagCfgLoad()` 的退出点调用；关闭/切纯 TSL9 时清掉降级，下次再开扭矩重新探测一次。
4. **统计字段**：`/api/nag/stats` 新增 `torquePartyAllowed / torquePartyDegraded`；`/api/system/can3-tx-test`（GET 状态）新增
   `whitelistAllowNag370 / whitelistNag370Degraded`。
5. **面板**：NAG 面板扭矩区新增「CAN3 扭矩帧 0x370」一行：`已放行 · 0x370` / `已降级（CAN3 掉线保护）` / `未启用`。
6. **测试**：`runtime_harness.cpp` 的 `testPartyTxWhitelistPure()` 改为 6 参数并新增 NAG 放行 3 条（只放 0x370、不借道 0x30A）；
   `check_can_priority.py` 新增 5 条结构守卫（白名单 0x370、传参含降级、CheckDegrade 在判定前、ProbeArm 在放行后、配置同步），守卫总数 25。

- **宿主测试全过**：CAN guards 25/0、awaypark 195/0、blackbox 122/0、vehicle-detect 45/0、runtime 832/0、replay 159/0、面板仿真 25 状态 0 失败、设置页 9 项 0 失败。
- **构建（最新）**：`B20261224_175834_526_4e08732f4c30-rev3-c5`（app 1,630,608 B，app SHA-256 `f59eb9d5bd3db4437c0f726b06e17121d947a0ef398d63555f5f7e5ea16bb603`，merged SHA-256 `805dfadb5c84f1f8e5c7716136cc94d302526db577424ce630ae52cb699ffc85`，
  elf SHA-256 `d66f8854319752c3eba3d26a86649b1f64e2ccddff4688542a3dd575d67d9e3c`，ui SHA-256 `dd85e4d9ac06f111415acd92d86fa271b52d109b6ac24fa54122e1e54200dab1`，source SHA-256 `4e08732f4c3039ecc387b1b3420375c65aef74c25beac1076527241421a4efe4`）。
- **测试包**：已用本构建重打 `release\P4-3CAN-ETH-WIFI-V2.0\` 与 `release\P4-3CAN-ETH-WIFI-V2.0.zip`（16,117,582 字节，sha256 `d869d588286639edfbfdd934e69c93df15867d303bedd657cc6deb1d3e642a48`）；
  包内「测试说明.txt」新增 `【2026-12-24 更新（NAG 扭矩回显 0x370 放行 · CAN3 硬件已修复）】` 段并更新旧的白名单说明。
- **待办（板端）**：本构建尚未刷板。接上板子后验证：打开 NAG 选「扭矩回显」或「扭矩+滚轮」，AP 激活且手扶状态 ho<=1 时
  `/api/nag/stats` 的 `txOk` 增长（此前只来自 `tsl9TxOk`）、`sendError` 不涨、`lastTxBlock` 不再长期 `SEND_ERROR`；
  `/api/away-park/stats` 的 `partyTxBlocked` 不涨、`partyTxLastId` 不再是 0x370；`/api/system/stats` 的 CAN3 `TxAccepted` 增长且 `BusOffCount` 不涨；
  面板 NAG 页显示「已放行 · 0x370」。若反而出现 `torquePartyDegraded=true`，说明 0x370 发送仍把 CAN3 打出 bus-off，需回查第三路收发器 TX 通路。


---

## 十六、2026-12-24 追加：扭矩回显 0x370 白名单完全放开（取代第十五节的按状态放行）

按用户要求「完全放开扭矩的白名单限制」：0x370 在标准拓扑的 CAN3 白名单里无条件放行，不再看 NAG 开关/方式，也不做 bus-off 降级。

- `can_party_tx_whitelist_pure.h`：标准拓扑直接 `if (stdId == 0x370u) return true;`（去掉 `allowNag370` 参数）；YL 仍整体放行；0x30A/测试窗口规则不变。
- `p4_can.h`：删除第十五节加的 `p4CanPartyTxAllowNag370 / p4CanPartyTxNag370Degraded / ProbeMark / ProbeArmed` 与 `CheckDegrade()/ProbeArm()`，白名单判定恢复为 5 参数调用。
- `can_core.h`：删除 `nagParty370AllowSync()` 及其 4 处调用。
- `web_api.h` / `dashboard_source.html`：删除第十五节加的 `torquePartyAllowed/torquePartyDegraded`、`whitelistAllowNag370/whitelistNag370Degraded` 与面板「CAN3 扭矩帧 0x370」行。
- 测试：`runtime_harness.cpp` 白名单用例改回 5 参数并断言 0x370 在标准拓扑永远放行（0x371 等其它 ID 仍拦）；`check_can_priority.py` 改为 3 条守卫（0x370 无条件放行、p4_can 不再有状态门控、can_core 不再有同步函数），总数 23。
- 宿主测试全过：guards 23/0、awaypark 195/0、blackbox 122/0、vehicle-detect 45/0、runtime 830/0、replay 159/0、面板仿真 25 状态 0 失败、设置页 9 项 0 失败。
- 构建：`B20261224_180715_150_3ecc7923fecf-rev3-c5`（app 1,630,032 B，app SHA-256 `f2657da98e647eb254351007db464f5c2c4cf676975669e3e66ffcd9a0e65628`，merged SHA-256 `c63de53c66218320902e88132f11537b616e37ffd0e844ddbd816b908a453e3d`，elf SHA-256 `1cce1570c9c1232ee72344eb21edcc3c9516e2bd8ccf76c4570557fd9fd31df4`，ui SHA-256 `abdef1381487e767b856c82bb5e8861e93004a27dd03358094ae9fa1cf096545`，source SHA-256 `3ecc7923fecf2ce8be167c3c0e9ba3314a460a8d7e120070b087067941effbd4`）。
- 测试包：`release\P4-3CAN-ETH-WIFI-V2.0.zip`（16,118,776 字节，sha256 `1ca01c4aacb74c3dd75d3b541cc51fba8926cf84b646134124d55d711f68b815`）；包内「测试说明.txt」的白名单/更新说明已同步为完全放开版。
- 注意：放行白名单 ≠ 一定发得出去，见下方闸门清单；另外去掉降级后，若 0x370 发送再次导致 CAN3 bus-off 不会自动停发（会持续失败并走 CAN 恢复流程）。
- **白名单之后的其它闸门（0x370 走 NAG 扭矩通道时，仍会挡住发送）**：
  - NAG 侧（发送前判定，`can_core.h:1824-2010`）：`canUsbPassive()` 时 `p4CanDrainExtra` 根本不调 NAG
    （`can_runtime.h:426`）；`nagCfg.enabled` 必须开；`method` 必须是 0（扭矩回显）或 2（扭矩+滚轮），
    method=1（TSL9）不走扭矩；`targetId` 必须等于 0x370（改了 targetId 新 ID 不在白名单）；开机后 15 s 内不发
    （`NAG_INJECTION_DELAY_MS`）；`p4CanRxCount[P4_PARTY]` 必须 > 1000（Party 预热）；原车 0x370 的 `ho=(d4>>6)&3`
    必须 ≤1（已检测到手扶则跳过）；AP 门控（`dasAutopilotStateValid && gateAPActive`，除非 `ignoreApState=true`）；
    自回声启发（ho==1 且扭矩等于配置表 / Mode H 20 ms 内与上次 TX 完全一致 → 跳过）；`pauseAtZeroSpeed` 开启且车速=0
    时跳过；Mode B 的 PAUSE 阶段 `nagDecideInjection` 返回 false；Mode H 事件引擎返回不发送（WAIT/REFRACTORY）时退化
    为只推计数器/校验的 stop-carrier（扭矩仍为原值）或不发，车速 stale 也不发；原车 0x370 的 dlc 需 ≥8（Mode A/B/C）。
  - TX 链路（`canTxNativeASend` → `p4_can.h::p4CanSendFrame`）：`canTxAdministrativeHold`（维护模式 / 维修模式 /
    USB 日志被动或切换期间）直接拒；`canTxBarrierMutex` 抢不到（0 超时）；`nativeAReady`（CAN A=BODY 控制器就绪）
    为假 → `NATIVE_A_NOT_READY`（0x370 虽然发 PARTY，但准入走 CAN A 这一路）；epoch 与调用前不一致；`freshMask != 0x03`
    （A、B 两路都要在恢复纪元内被标记新鲜）；`p4CanAllRunning()` 要求三路 `p4CanOnline[0..2]` 且第三路 `p4CanExtraFresh`
    （第三路装好/恢复后必须收到过帧），否则 `p4CanSendFrame` 返回 INVALID_STATE；最后 `twai_transmit_v2(CAN3, 0)`：
    CAN3 掉线/bus-off、发送队列满或总线上没有对端 ACK（车睡着）都会失败并计入 `TxRejected`。
  - 另外两个白名单条目：`0x30A` 还受 `party30a` 开关与 `awayParkParty30aDegraded` 降级约束；诊断测试窗口 ID 受
    `/api/system/can3-tx-test` 的前置检查（维护/USB 被动/三路未 running 返回 409）与只放行该 testId 约束。

- 待办（板端）：本构建尚未刷板。刷入后看 `/api/nag/stats` 的 `txOk/sendError/lastTxBlock`、`/api/away-park/stats` 的 `partyTxBlocked/partyTxLastId`、`/api/system/stats` 的 CAN3 `TxAccepted/BusOffCount` 即可确认到底走到哪一道闸门。

---

## 十七、2026-12-24 追加：发送限制全量清查（调查，不改固件；其中 CAN3 白名单部分已被第十八节取消）

### 0. 一句话结论

除已放开的 0x370 外，「不许发送」的限制分三层：**全局闸门（所有功能共用，10 道）**、**物理 CAN3(PARTY) 白名单（除 0x370 只剩 0x30A 与测试 ID）**、**各功能自己的前置条件**（模板新鲜、AP 状态、车型支持、档位/车速、队列与重试上限）。
本次为调查，未改任何固件、未重新编译、未刷板；行号对应构建 `B20261224_180715_150_3ecc7923fecf-rev3-c5` 的源码。

### 1. 全局闸门（谁都会被拦）

| # | 闸门 | 判定位置 | 什么时候不许发 | 现象 / 计数 |
|---|------|----------|----------------|-------------|
| 1 | USB 监听模式（被动） | `can_usb_logger.h:18-41`、`can_runtime.h:1112/1349`、`.ino:393` | `canUsbPassive()` 为真时三路控制器以 `TWAI_MODE_LISTEN_ONLY` 安装，硬件不能发；切换瞬间 `canUsbTransitionHeld` 也拦。默认：NVS `usblog/passive` 无键→ACTIVE，NVS 打不开→PASSIVE 兜底；串口 `LOGGER START PASSIVE` 永久切被动，`LOGGER START ACTIVE` 切回 | **全功能零发送**；`/api/system/stats` 里控制器模式显示 LISTEN_ONLY |
| 2 | 内部维护闸门 `canMaintenanceActive()` | `can_core.h:350`、`can_runtime.h:1131` | OTA、保存车型/GPIO、恢复出厂、清 NVS、重置固件设置、切 Wi-Fi AP 地址、重启整机、启动失败兜底、BLE 写入等走 `prepareCanForMaintenance()`；**粘滞到重启** | **全功能零发送**，只能重启恢复 |
| 3 | 行政保持 `canTxAdministrativeHold` | `can_core.h:361-372` | = 上两项之一 或 `canUsbTxHeld()`；另外保存/切换 NAG、R79、封禁车辆等配置时临时拉闸，结束释放 | `ESP_ERR_INVALID_STATE`，保存期间发送被拒 |
| 4 | 屏障互斥 | `can_core.h:382/427/470/488/508/538/582` | 0 超时抢 `canTxBarrierMutex` 失败 | `ESP_ERR_TIMEOUT`，不排队，本 tick 丢 |
| 5 | 纪元 epoch | `p4can_core_state.h:40-45` | 调用前后 barrier epoch 不一致（恢复、切配置、控制器重装后） | `NATIVE_A_TX_EPOCH_MISMATCH` |
| 6 | 新鲜度 freshMask | `p4can_core_state.h:11-13`、`can_runtime.h:594/798` | 所需要的那一位自恢复纪元起没被置位（该路没收到过帧）：CAN A 原生路径要 `BOTH(0x03)`；CAN B 多数要 BOTH，个别只要 `VH(0x02)`；PARTY 只要 `PARTY(0x01)` | 车休眠 / 该路没帧 → 发不出；`NATIVE_A_TX_FRESH_MASK` |
| 7 | 控制器就绪 | `p4_can.h:63-65/187/219` | `nativeAReady`/`twaiReady` 为假，或 `p4CanAllRunning()` 假（三路 online + 第三路收到过帧 `p4CanExtraFresh`） | 返回 `ESP_ERR_INVALID_STATE`；**发 PARTY 也要三路全就绪** |
| 8 | 召唤优先级队列上限 | `vehicle_logic.h:2210`（19 个 CAN B 发送点都先查它） | NORMAL 不限；真 P 档 PARK_STANDBY 队列 ≥14 拒；READY/ACTIVE ≥6 拒（队列长 16）；twai 状态读不到也拒 | `twaiNonSummonShed/twaiParkSoftShed/twaiReadyShed/twaiActiveShed` |
| 9 | 驱动层发送失败 | `p4_can.h:211/220` | `twai_transmit_v2` 失败：bus-off、发送队列满、总线上没对端 ACK（车睡着） | `p4CanTxRejected++`、`TxRejected` |
| 10 | 帧 / 车型合法性 | `p4_can.h:185-208` | dlc>8、ID 类型/位宽非法、总线号非法、车型不支持该功能（`activeProfile*Supported` / `vehicleProfileTopologyValid`） | `ESP_ERR_INVALID_ARG`，不发 |

### 2. 物理 CAN3(PARTY) 白名单（除 0x370 只剩两条例外）

判定 `can_party_tx_whitelist_pure.h:10-17`，执行 `p4_can.h:194-203`：
- 标准拓扑（非 YL）：只放 **0x370**（无条件）、`p4CanPartyTxAllow30a` 为真时的 **0x30A**、诊断测试窗口里的 **testId**；其它一律拦下并记数。
- YL 拓扑（A=PARTY）不走白名单，原样放行。
- ⇒ 标准拓扑下**任何其它功能想往 CAN3 发帧都发不出去**，只会体现为 `p4CanPartyTxBlockedCount` 增长（`/api/away-park/stats` 的 `partyTxBlocked/partyTxLastId`、`/api/system/can3-tx-test` 状态也报）。

### 3. 各功能自己的发送限制

| 功能 / 帧 | 代码位置 | 会被什么拦住 | 可观测 |
|-----------|----------|--------------|--------|
| NAG 扭矩 0x370（已放开白名单） | `can_core.h:1824-2108` | 白名单已无条件放行；仍剩 NAG 侧（enabled、method 0/2、targetId、开机 15 s、Party 预热 1000 帧、ho≤1、AP 门控、自回声、零速暂停、Mode B PAUSE / Mode H WAIT、车速 stale、dlc≥8）与 TX 链路 10 道闸门，明细见第十六节 | `/api/nag/stats` skip*/lastTxBlock |
| TSL9 手扶 / ISA 改写 0x399 / 0x39B | `can_core.h:1753-1820` | 车型支持对应路由；`config.enabled` 且 method 用到 TSL9；dlc≥8；纯逻辑判定 `modified` 才发；ISA 单独路由还查 `twaiNonSummonAdmissionOpen()`；原生 A 走 `nativeAReady`（Guarded 还查 `twaiReady`）；ISA 代号一致 | `nagTsl9Modified/txOk/txFail` |
| EAP 防重启 0x331 | `eap_norestart.h:122-357` | 开关开 + 封禁车辆 + 召唤泊车恢复都开 + CAN B 走 CHASSIS + `twaiReady`/非 hold/非被动/缓存帧有效；开机补发只一次 10 帧×20 ms；唤醒边缘补发同条件；周期 tick 只在「非休眠 + 1.5 s 内任一路有帧 + P 档空闲 + 原车 0x331 2 s 内没有」时动作；先 60 s 10 Hz 快铺（≤600 帧），再 2 分钟窗口 ≤40 帧（5×200 ms、20×2 s、15×5 s）；走 `canTxTwaiTransmit` 要 BOTH 新鲜 | `eapNrJson`：replayOk/Fail/Busy/Skip、fastLeftMs、windowLeftMs、lastErrName |
| FSD 隐藏 0x7FF mux2 | `fsd_hide.h:141-248` | 开关开；必须经典帧 dlc==8；250 ms 节流；`gateSummoning\|\|gateAPActive` 硬停并挂 30 s 冷却；必须 P 档 + 车速有效新鲜 <2000 ms 且 raw 500..508（≈0 km/h）；`twaiNonSummonAdmissionOpen()`；data[0]==0x02 | `fsdHideSkipThrottle/SkipSummon/SkipContext/SkipQueue`、TxA/B/Fail |
| TLSSC 恢复 0x331（被动改帧重发） | `vehicle_logic.h:6581-6602` | 车型支持 + 封禁车辆 + 召唤泊车恢复；改写前后相同不发；admission | 计数 |
| TLSSC 0x3FD mux0 | `vehicle_logic.h:6619-6694` | `desiredActive = 屏蔽开启 && AP 激活 && !高速门控命中 && !(blockNoa&&NOA)`；关闭时只发清位；admission；屏障要 BOTH；GPS/地图确认（新鲜 2000 ms + 迟滞） | 计数 |
| R79 0x3FD | `vehicle_logic.h:6841/7113-7255` | `r79TxDecisionPure`：AP 激活或召唤确认才常发；手动 D/R 且手动抑制生效时 `allowManualDriving=false` 不发（挂 P 等）；模板新鲜；apGate 允许；静默守卫 340 ms；重试 5/15/30 ms 最多 3 次；Mode2 单发不重试 | `r79QuietGuardSkip`、重试计数 |
| DMS 抑制 0x3FD | `vehicle_logic.h:7278-7290` | `driverMonitoringDisableEnabled` + AP 延迟 delaySec + cabin camera 位为 0；与 R79 互斥（R79 认领时不发） | `r79DmsOnlyBlockedByR79` 等 |
| ULC 0x3F8 / 0x3FD mux1 snooze | `vehicle_logic.h:6408-6564` | `labMenuEnabled`；五个选项至少选一个；纯逻辑 `changed` 为真；AP=Autosteer 门控；NOA 门控（snooze）；模板新鲜 3000 ms；admission | `ulcSnoozeTxFail` 等 |
| Vision speed 0x3FD | `vehicle_logic.h:6238/7324-7365` | 车型/总线支持、configured 匹配、AP 状态 3..6、AP 新鲜 3000 ms、模板新鲜 3000 ms、源帧 bit48；被 R79/DMS 认领时跳过；改写后无变化不发 | `visionControlSkip*` |
| FSD 可视化 / Lane Graph 0x3FD（mux0 bit46 · mux2 · mux1 bit45） | `vehicle_logic.h:6640-6985`（`fsdLab*`）、`can_runtime.h:898-901` | 双门控：`labMenuEnabled` + `fsdLabSupported()`（= `activeCanBIsChassis()`，CAN B 须为底盘）；`fsdVisual`/`fsdLaneGraph` 开关开启；`fsdLabApBlocked()`（`pauseOnAp && AP 激活`）；注入策略 `fsdApPolicyAllowsPure`（AP 优先：接管稳定 1 s；最小注入：接管后 500 ms；abort 锁 / 疑似注入诱发 abort 锁）；admission；mux0 走 `tlsscTransmitWithFsd`（屏障 BOTH + 非 hold + twaiReady + epoch）；mux2 单独 `canTxTwaiTransmitValidated`（BOTH）；Lane Graph 仅 mux1 且同条件 | `/api/lab/fsd/stats`：enableRx/TxOk/TxFail、profileRx/TxOk/TxFail、laneGraphRx/TxOk/TxFail、policyAllows、abortLatched、injectionSuspected |
| 自动转向灯 / 变道 0x249·0x3C2·0x293 | `vehicle_logic.h:2792-2969/3324-3435/3730-3828` | 无模板（0x249 需见过真实帧）；`blinkAEnabled`、NOA 门控、请求新鲜 2000 ms、延迟、ALC 状态/0x238 新鲜 2000 ms、STALKLESS 变体发不出、20 ms 节流；变道需 `labMenuEnabled && enabled && dasAutopilotStateValid && state4`；admission | `blinkATx*`、`uiAutoLaneChangeGateBlockedA/B` |
| 离车泊入 0x293·0x30A·0x3A1·0x3C2·0x102·0x2E1·0x145·0x39D | `vehicle_logic.h:4059-5478` | enabled/simEnabled/相位；原车模板新鲜（0x293 1200 ms、0x3C2 30000 ms、0x102/0x2E1 3000 ms）；总线只能 BODY/CHASSIS（PARTY 仅 0x30A 降级分支）；**0x331 硬拦**；重试 6 ms / TTL 500 ms / ≤8 次；0x30A 走 PARTY 要 party30a 且 bus-off 即永久降级 | `/api/away-park/stats` |
| 召唤解锁 0x3DB | `vehicle_logic.h:1611-1695` | 开关 + 车型支持；`twaiReady && p4CanAllRunning`；非 hold、epoch 有效；线路健康（RUNNING 且 TEC<32，失败退避 250 ms）；车坐标 3000 ms（唤醒缓存 30000 ms）+ 手机坐标 5000 ms；周期 ≥100 ms | `summonRangeUnlockTxSkipped/TxStale/TxInhibit/TxFail` |
| Pedal map 0x334 / AP 驾驶配置 | `vehicle_logic.h:2190-2558` | 车型支持；原车 0x334 模板新鲜 1500 ms；AP 状态 3/4/5；召唤 READY/ACTIVE 时 shedding；非 YL 只走 BODY；YL 需 admission | `pedalMapBlocked` 等 |
| 面板「维修模式」按钮 0x339 | `service_settings.h:89-192` | 仅手动触发；非 hold、非被动、`p4CanAllRunning`、epoch 匹配、BODY 需 admission；≤24 帧、12 s 过期；盲发 120 ms 间隔，有模板时 1.2 s 后扇出 250 ms；收到 0x284 确认即停 | `serviceModeTxOk/Fail` |
| 灯光 0x249·0x3E9·0x273·0x3FD | `lighting/lighting_runtime.h:467-799` | `transport` 不满足（hold / 被动 / 未全 running / epoch / B 为 BODY 时 admission）直接清状态不发；分帧还要 AP、车速新鲜 500 ms、档位新鲜 500 ms、刹车 300 ms、模板新鲜（0x249 ≤800/≤200 ms、0x3E9 ≤1500 ms 且 20 ms 间隔）；tick 5 ms | `lightingTxOk/Fail/Skip` |
| 自动换挡 | `automatic_shift/gear_shift_runtime.h:231-235/480-565` + `gear_shift_pure.h:2017-2167` | 暂停：`canSubsystemBusy`/hold/USB 被动/切换/三路未 ready/setup 模式/NVS 错 + 开机 10 s 保护；纯逻辑 BlockReason：Disabled、Suspended、TopologyUnsupported、BrakeNotPressed、GearMissingOrStale、GearInvalid、NoTemplate、ApActive、SpeedGateClosed、SeatbeltNotFastened、AlreadyInTargetGear、CooldownActive、ShiftLimitInBrake、ObstaclePaused、SteeringDirectionMismatch、TxSendFailed、ConfirmTimeout；发送前还要 RX 静默 + `pendingTxStillSafe` | 自动换挡状态页 |
| 连续 AP | `continuous_ap_runtime.h:38-42`、`can_input_arbitration.h` | `transportAllowed = 非 hold && 非 usbTxHeld && nativeAReady && twaiReady`；`ownershipAllowed = NAG 调度空闲`；模板新鲜；回声歧义 `continuousApEchoAmbiguous`；与 NAG 争同一 0x3C2 路由的互斥 | 计数 |
| 国家/地区覆盖 0x238/0x7FF | `vehicle_logic.h:6020-6166` | mode/map 非 STOCK；路线允许；R79 状态必须 ACTIVE；admission；guardGeneration 一致 | 计数 |
| 车窗实验 0x3C2 | `vehicle_logic.h:664-716` | 有 pending 请求 + 1000 ms TTL + lab 开关 + YL Party/VH 拓扑 + 档位新鲜 | 计数 |
| CAN3 诊断测试 `POST /api/system/can3-tx-test` | `web_api.h:8014-8130` | busy→409 `test-busy`；维护/行政保持→409 `can-admin-hold`；USB 被动→409 `can-usb-passive`；三路未 ready→409 `can-not-ready`；count/id/dlc/gapMs/data 越界→400；**id=0x370 → 400 `id-reserved`**；循环内每次复查闸门；出现 bus-off 立即中止 | 返回 attempted/accepted/rejected/result |

说明：BLE 通道（`s3xy_ble.h` / `ble_api.h`）通过车端 BLE 接口操作，不直接往 CAN 发帧，不在本表内。

（2026-12-26 补：新增 FSD 可视化 / Lane Graph 0x3FD 行，对应第二十九节。）

### 4. 卡在哪一层怎么查

- `/api/nag/stats`：`skip*` 定位 NAG 侧；`lastTxBlock/txFail` 定位 TX 链路（拒绝原因枚举 `NATIVE_A_TX_*` 见 `runtime_gate_pure.h:100-108`：INVALID_MSG / MUTEX_BUSY / NATIVE_A_NOT_READY / EPOCH_MISMATCH / FRESH_MASK / SEND_ERROR）。
- `/api/away-park/stats`：`partyTxBlocked` / `partyTxLastId` 看 CAN3 白名单。
- `/api/system/stats`：三路 online、TxAccepted/TxRejected/BusOffCount、控制器 LISTEN_ONLY/NORMAL。
- `/api/eap-norestart` 与各功能状态接口的 replay/skip/block 计数。

---

## 十八、2026-12-25 追加：CAN3(PARTY) 发送白名单整体删除（不加附加条件）

用户要求「这个不拦 硬件已修好 不要增加附加条件」：把标准拓扑 CAN3(PARTY) 的发送白名单整体删除，且不保留、不新增任何自动降级之类的附加条件。

### 代码改动

1. **删除白名单本体**
   - 删除 `can_party_tx_whitelist_pure.h`。
   - `p4_can.h`：删除 `#include "can_party_tx_whitelist_pure.h"`、7 个白名单状态变量（`p4CanPartyTxAllow30a / p4CanPartyTxBlockedCount / p4CanPartyTxLastBlockedId / LastBlockedDlc / LastBlockedMs / p4CanPartyTxTestActive / p4CanPartyTxTestId`）与 `p4CanSendFrame()` 里的 CAN3 白名单分支（原 `bus == P4_PARTY && !p4CanPartyTxAllowedPure(...)` → 计数并返回 `ESP_ERR_INVALID_STATE`）。现在任何拓扑、任何 ID 往 CAN3 发帧都原样交给 `twai_transmit_v2`；帧合法性、`p4CanAllRunning()`、`canTxAdministrativeHold`、epoch/freshMask 等其它闸门保持不变。
2. **删除 0x30A 的附加条件**（`vehicle_logic.h`）
   - 删除 CAN3 bus-off 探测/自动降级：`awayParkParty30aProbeArmed / awayParkParty30aProbeMark / awayParkParty30aDegraded`、`awayParkParty30aProbeBlocked() / awayParkParty30aProbeArm()`、`awayParkParty30aAllowed()` 里的 `!probeBlocked()` 条件、`awayParkSimulationSend30a()` 的 `|| awayParkParty30aDegraded` 分支与 probeArm 调用、`awayParkParty30aSet()` 与 `featureCfgLoad()` 对 `p4CanPartyTxAllow30a` 的写入。
   - `party30a` 只保留「0x30A 是否直发回来源总线（PARTY）」这一个功能开关本身（`awayParkAllowParty30a`，NVS `features/apParty30a`，接口 `POST /api/away-park/config?party30a=1|0`）；`seat30aAlt` 改路不变；`awayParkSimulationTxBusAllowed`（离车泊入的注入/还原不发 PARTY，0x30A 例外）是离车泊入自身逻辑，未改。
3. **接口与统计字段**（`web_api.h`）
   - `/api/away-park/stats` 删除 `party30aDegraded / partyTxBlocked / partyTxLastId / partyTxLastDlc / partyTxLastMs`（保留 `party30a`）。
   - `/api/system/can3-tx-test`：状态删除 `testActive / testId / whitelistAllow30a / partyTxBlocked / partyTxLastId / partyTxLastDlc`，结果删除 `partyBlockedBefore / partyBlockedAfter`；删除「拒绝 id=0x370 → 400 `id-reserved`」分支（白名单已删除，测试窗口不再需要临时放行 ID）。仍保留 409 前置检查（busy / 维护保持 / USB 被动 / 三路未 ready）、参数范围检查与发帧途中 bus-off 立即中止。
4. **测试**
   - `runtime_harness.cpp`：删除白名单纯函数用例 `testPartyTxWhitelistPure()`（10 条断言）；party30a 降级用例改为断言「CAN3 busOff 计数变化也不再降级/改路、stats 里没有 party30aDegraded」。
   - `check_can_priority.py`：原 3 条白名单守卫替换为「`can_party_tx_whitelist_pure.h` 不存在且 `p4_can.h` 无白名单符号 / `p4CanSendFrame` 无 CAN3 分支 / `vehicle_logic.h` 无 party30a 探测或降级」，守卫总数仍 23。

### 验证与构建

- **宿主测试全过**：CAN guards 23/0、awaypark 195/0、blackbox 122/0、vehicle-detect 45/0、runtime 812/0、replay 83+29+47=159/0、面板仿真 25 状态 0 失败、设置页 9 项 0 失败（日志 `build\_host_tests_no_whitelist.log`；runtime 较上一版 830 少 18 = 删除的 10 条白名单断言 + 8 条降级断言）。
- **构建**：`B20261225_091126_366_88940a95ff30-rev3-c5`（app 1,629,136 B，app SHA-256 `b9d4e6497ac82d083dd12e9ff9dc08b0f85b738320c8d574cc4785b62061039e`，merged SHA-256 `2f75fa9cf5af8bef027c26827de642062150d633f2acce5f4f9b01a351fd8e08`，elf SHA-256 `318d5c253185dc8623fbbdae33f0b066ae50213ed243fe456c269bd0095351ef`，ui SHA-256 `abdef1381487e767b856c82bb5e8861e93004a27dd03358094ae9fa1cf096545`，source SHA-256 `88940a95ff30fbe7c01142dd33256af46022bcc3d4ce2043e65da071e760d269`，dashboardBytes 79618；日志 `build\_no_whitelist_build.log`）。
- **测试包**：`release\P4-3CAN-ETH-WIFI-V2.0\` 与 `release\P4-3CAN-ETH-WIFI-V2.0.zip`（16,124,905 字节，sha256 `01de78fdc9c54ca7bdbee222e7c90677da160d01568212440ef9f149432b331d`）；`build/make_v2_pkg.ps1` 的测试说明已同步改写（删除白名单说明，新增「2026-12-25 CAN3 白名单整体删除」段）。
- **未刷板**：板子不在线，本构建尚未做板端实测。

### 风险与对照

- 去掉白名单后，任何误发的 CAN3 帧都会真的上线；不再有 `partyTxBlocked / partyTxLastId` 计数。若再次出现 CAN3 异常，改看 `/api/system/stats` 的 CAN3 `TxAccepted / TxRejected / BusOffCount / BusErrors` 与各功能自身计数。
- 保持不变的相关项：YL 拓扑原先就不白名单；NAG 扭矩 0x370 本来就是无条件放行（第十六节）；其余发送限制（全局 10 道闸门、各功能自身门控）见第十七节，本轮未动。

---

## 十九、2026-12-25 追加：新增 C6 无线板固件变体 rev3（ETH-M / C5 / C6 三块板兼容）

用户接上一块 **C6 芯片的无线板** 后核对结论：此前 V2.0 包只带 `firmware\rev3-c5`（ETH-M + WIFI6-DB 的 C5 板），
**`rev3-c5` 不能用于 C6 板**，需要另编默认 `-HostedSlave c6` 的 `rev3` 变体。

### 兼容性表

| 板型 | `firmware\rev3-c5`（`B20261225_091126_366_88940a95ff30-rev3-c5`） | `firmware\rev3`（`B20261225_100712_193_88940a95ff30-rev3`） |
| --- | --- | --- |
| ESP32-P4-ETH-M（IP101 以太网） | ✔（PHY 探测命中即走以太网，不初始化 hosted） | ✔ 同左 |
| ESP32-P4-WIFI6-DB（ESP32-C5 无线板） | ✔（`transport_drv_c5.o` 期望 C5 / id 23） | ✘ 断言重启 `Identified slave [esp32c5] != Expected [esp32c6]` |
| ESP32-P4 无线板（ESP32-C6） | ✘ 断言重启 `Identified slave [esp32c6] != Expected [esp32c5]` | ✔（原厂 esp_hosted 期望 C6 / id 13） |

为什么分两份：核心 3.3.12 的 `libespressif__esp_hosted.a` 在 `process_priv_communication()` 里只接受一种协处理器
（原厂期望 C6，id 13）；C5 变体用 `tools/patch_c5_hosted.py` 把 13↔23 与 `esp32c6`↔`esp32c5` 交换成期望 C5。
链接期二选一，单份 `app.bin` 无法同时兼容 C5 与 C6。`board_detect.h` 的运行时探测（C6 40MHz → 失败改 C5 20MHz → 读目标名）
只在固件期望芯片匹配时才走得到成功分支。

### 本次改动

- **编译 C6 变体**：`build.ps1 -SiliconRevision rev3`（默认 `-HostedSlave c6`）→ `build\local\rev3\`，
  构建号 `B20261225_100712_193_88940a95ff30-rev3`（app 1,629,136 B 级别，app SHA-256 `5994f3b8126a81e75dfe0bddbbbe551eb55f349eca29f70595e47d0c919520cd`，
  merged SHA-256 `838afda74b8b73c379decb3a78636e7a321d29cd9d850d3b0e8e3e9e1563e492`，source SHA-256 `88940a95ff30fbe7c01142dd33256af46022bcc3d4ce2043e65da071e760d269`，fwVersion `P4-3CAN-ETH-WIFI-V2.0`）。
  与 `rev3-c5` 同一份源码（source SHA-256 `88940a95ff30fbe7c01142dd33256af46022bcc3d4ce2043e65da071e760d269`），0x331 / NAG 0x370 / CAN3 白名单删除等改动行为一致。
- **打包**（`build/make_v2_pkg.ps1`）：包内并列 `firmware\rev3-c5\`（不变）与新 `firmware\rev3\`（app / merged / bootloader / partitions + build-info.json）；
  `$note`（测试说明）适用硬件、固件特性、一键刷机命令、选型说明、新增「2026-12-25 新增 C6 无线板固件 rev3」段与未实测提示同步更新；
  打包脚本校验两份 build-info（`-rev3-c5` / `-rev3`、fwVersion 均为 `P4-3CAN-ETH-WIFI-V2.0`）。
- **一键刷机**（`tools/flash_auto.ps1`，UTF-8 BOM + CRLF 保持）：新增 `-Variant c5|c6`（默认 `c5`，行为向后兼容），
  `c6` 时刷 `firmware\rev3\merged.bin`；刷机提示按变体显示 C5 / C6；顺手把刷完提示的热点名改为现默认 `JIANG-P4-3can`。
  用法：`一键刷机.bat`（默认 C5）或 `一键刷机.bat -Variant c6`（C6）；
  `flash.py --variant rev3`（C6 / ETH-M，包内目录名即 `rev3`）。
- **测试包**：`release\P4-3CAN-ETH-WIFI-V2.0\` 与 `release\P4-3CAN-ETH-WIFI-V2.0.zip`
  （18,130,387 字节，sha256 `f5987b1454065cab4d6477df9a2e40c374f9a1b2899bde0769fb91d842588e50`）；包内 `SHA256SUMS.txt` 由脚本重新生成覆盖两份固件。

### 验证与未验证

- 宿主测试：两份固件同源（source SHA-256 未变），沿用 2026-12-25 CAN3 白名单删除后的全量宿主测试结果
  （`build\_host_tests_no_whitelist.log`：runtime 812/0、CAN guards 23/0、awaypark 195/0、blackbox 122/0、vehicle-detect 45/0、replay 159/0、面板/设置 0 失败）。
- **C6 无线板尚未上板实测**（电脑当前未见 ESP32 串口设备）；首次刷 `firmware\rev3\merged.bin` 后请核对：
  串口日志 `[BOARD] hosted probe OK: target=esp32c6 -> WIFI-C6`、`GET /api/system/board` 的 `board=WIFI-C6`、热点与 HTTP 正常。
- 若 C6 板误刷 `rev3-c5`：启动会在 hosted 校验处断言重启（Wi-Fi 起不来），整片刷回 `rev3` 即可。

---

## 二十、2026-12-25 追加：离车泊入转为正式功能（去掉「实验」标注）

用户要求「离车泊入功能不再是试验，请改为正式的」：只去掉面板与文档里的「实验」字样，
功能本身（总开关授权、B1 自动流程、注入/还原、安全提醒、HTTP 接口、NVS 键、默认值）全部不变。

### 文案改动

1. **面板** `P4-CAN-Universal-v3.29.3\dashboard_source.html`（保持 CRLF 无 BOM）
   - 功能入口卡片标题：`离车泊入（实验）` → `离车泊入`（副标题「已拆成独立控制页 · 按钮分组重新布局」保留）。
   - 独立控制页标题：`离车泊入（实验）` → `离车泊入`；副标题改为「独立控制页 · 自动泊车流程」。
   - 授权开关无障碍标签：`aria-label="实验授权"` → `aria-label="离车泊入授权"`。
   - 事件/状态提示：`frame:'离车泊入（实验）'` → `frame:'离车泊入'`。
   - 页面里的「安全提醒：…只在封闭场地测试，人站车外…」原文保留不动。
2. **文档**：本文件第三节·五「页面入口：**更多功能 → 离车泊入（实验）** 卡片」改为「…**离车泊入** 卡片」。
3. **打包说明**：`build\make_v2_pkg.ps1` 的 `$note` 新增「2026-12-25 离车泊入转为正式功能」段。
4. **不涉及改动**：离车泊入代码逻辑、HTTP 接口（`/api/away-park/*`）、NVS 键、出厂默认值、安全门控
   （离车泊入原本就没有 lab 门控，只靠总开关授权）。

### 验证与构建

- **宿主测试全过**（日志 `build\_host_tests_away_formal.log`）：CAN guards 23/0、awaypark 195/0、blackbox 122/0、
  vehicle-detect 45/0、runtime 812/0、replay 83+29+47=159/0、面板仿真 25 状态 0 失败、设置页 9 项 0 失败，
  `ALL HOST TESTS PASSED`；dashboard 源 311,795 B → gzip 79,600 B。
- **双变体同源重编**（source SHA-256 `24991d545eb3e40e1bc2b4e4493b9d4c8e0954d737b1737c4b9ac61f88acfdc8`，两份一致）：
  - `firmware\rev3-c5`：`B20261225_160025_657_24991d545eb3-rev3-c5`（app 1,629,120 B，app SHA-256 `3c7ec1cab4e6ebd69d81577fa484b69b14542c8411865ef5ba817c0d51ab0510`，
    merged SHA-256 `7ad1369bddd5d667e197e85cba3f6710550d54a01217f301e7e1c21238a51299`，elf SHA-256 `b8b4a15fba010e5d325dc749727219a1498e0be604ac69d928691e31900989e1`，
    ui SHA-256 `da8c94e33fa8a539845991793db4bd842c429082245013c208389bac4813ed6a`，dashboardBytes 79600；日志 `build\_away_formal_build_c5.log`）。
  - `firmware\rev3`：`B20261225_160233_275_24991d545eb3-rev3`（app 1,629,088 B，app SHA-256 `b210c8179dd3c4a114f93b9b4ccba5d74a7bf40929d07c0db45253a61dd00aa6`，
    merged SHA-256 `486680ad0cdbfdf6d2bbf41c93cb796d4d718feca21f787d13777f926353e4ae`，elf SHA-256 `2d2a14e622c0d27d797a7504c8ecc7806159d6ee2d42671d9daed4e0bd0ac0d1`，
    ui SHA-256 `da8c94e33fa8a539845991793db4bd842c429082245013c208389bac4813ed6a`，dashboardBytes 79600；日志 `build\_away_formal_build_c6.log`）。
- **测试包**：`release\P4-3CAN-ETH-WIFI-V2.0\` 与 `release\P4-3CAN-ETH-WIFI-V2.0.zip`
  （18,131,325 字节，sha256 `1c517f338cf0984417ce8733e8aff2e6bfd5992e5d1c37add730507c7d1ecef5`）；包内 `SHA256SUMS.txt` 由脚本重新生成覆盖两份固件。
- **未刷板**：本轮只改文案并重编，新固件尚未刷入板子（C5 3CAN 板在 COM7，当前跑的还是上一版 rev3-c5 `B20261225_091126_366_88940a95ff30-rev3-c5`）。

---

## 二十一、2026-12-25 追加：离车泊入完成后不再自动取消授权（自动 P 档复位保留总开关）

用户追认「改成保留授权」：泊入完成 / 车辆自动挂 P 档触发的「自动 P 档复位」只清状态、停注入并还原原车帧，
**不再关闭总开关授权，也不再写 NVS `apEnabled=false`**；失败复位仍关闭授权。

### 代码改动

- `vehicle_logic.h::awayParkVehicleParkedResetLocked()`（保持 CRLF）：
  `awayParkClearToIdleLocked(now, true)` → `awayParkClearToIdleLocked(now)`。
  - 仍然执行：`awayParkLastReason = AWAY_PARK_REASON_AUTO_P (13)`、`awayParkAutoResetCount++`、`awayParkAutoParkResetCount++`、停注入、排还原（`awayParkRequestCleanupLocked`）、清空会话状态、`awayParkTriggerBlocked=false`；
  - 变化：不再走 `disableAuthorize` 分支（不置 `awayParkEnabled=false`、不置 `awayParkAutoDisablePersistPending`、不写 NVS）；
    `clearToIdle` 置 `awayParkNeedRearm=true`（条件未释放前不会立即重复触发；期间 `awayParkRestoreState == AP_RESTORE_PENDING` 时 `awayParkStartBlockLocked()` 返回 BUSY，还原完成前不会重入）；
  - 不变：`awayParkFailAndResetLocked()`（120 秒超时 5、原车 0x293 断流 6、发送停滞 7、车位/就绪失效 12、ARMED 超时等）以及 WAIT_EXIT/COUNTDOWN 连续注入失败 ≥5 次的失败自动复位仍关闭授权并落盘。
- `tools/host_tests/runtime_harness.cpp`：`resetAll()` 补清 `awayParkAutoDisablePersistPending`；新增回归用例
  `testAutoParkResetKeepsAuthorization20261225()`（挂进 `main()`）：断言自动 P 复位后 `phase=idle / reason=13 / autoParkResetCount+1 / enabled 仍为 true / 未置落盘待处理 / 注入已停`，
  条件重新满足可再次自动进入 `WAIT_EXIT`；失败复位（120 秒超时）仍 `!awayParkEnabled` 并置落盘待处理。
- **面板无需改动**：`autoResetCount > 0 && !enabled` 才显示「流程失败已自动复位 — 请重新打开总开关授权」；
  保留授权后自动 P 复位落在 `phase=idle + needRearm`，页面显示「流程已自动复位 — 请重新确认车位」。
- `build\make_v2_pkg.ps1` 的 `$note` 新增「离车泊入完成后不再自动取消授权」段。

### 验证与构建

- **宿主测试全过**（日志 `build\_host_tests_away_keep_auth.log`）：CAN guards 23/0、awaypark 195/0、blackbox 122/0、
  vehicle-detect 45/0、runtime **837**/0（上一版 812 + 新增 25 条断言）、replay 83+29+47=159/0、面板仿真 25 状态 0 失败、
  设置页 9 项 0 失败，`ALL HOST TESTS PASSED`。
- **双变体同源重编**（source SHA-256 `d87e533bc59aaa70afb0a308f07da66423aa7a7c505ecfd709662455b243922f`，两份一致）：
  - `firmware\rev3-c5`：`B20261225_161657_525_d87e533bc59a-rev3-c5`（app 1,629,120 B，app SHA-256 `a629e1478ed8e110d6f86c4dc153cb5a92294bdd848dd2e6a64df6aaa1e706a5`，
    merged SHA-256 `64348bc8dee23ffa7225e8e72003a758fb360825d42564ced807fcb3494378c9`，elf SHA-256 `cdd0f1fda29ada8faced68e26375c8222f043aac7f13a8730b4cbc333dadb028`，ui SHA-256 `da8c94e33fa8a539845991793db4bd842c429082245013c208389bac4813ed6a`，dashboardBytes 79600；日志 `build\_away_keep_auth_build_c5.log`）。
  - `firmware\rev3`：`B20261225_161925_538_d87e533bc59a-rev3`（app 1,629,088 B，app SHA-256 `a383e8d5da40a6c95aac5cfa5431efed2b04cffc33519e7d37efe708f6ec6443`，
    merged SHA-256 `268dbc89e1ef51e6a485dee7ac28a769f4ae19ece6969000489625f947e0186e`，elf SHA-256 `20e4cea0ce99042ca47515611f976b268bce07919fd9343430bd80768b2b49a6`，ui SHA-256 `da8c94e33fa8a539845991793db4bd842c429082245013c208389bac4813ed6a`，dashboardBytes 79600；日志 `build\_away_keep_auth_build_c6.log`）。
- **测试包**：`release\P4-3CAN-ETH-WIFI-V2.0\` 与 `release\P4-3CAN-ETH-WIFI-V2.0.zip`
  （18,132,586 字节，sha256 `6275f2dae36c70979ea506a8d6f7c6ce0ff10da8a24aca4975e35b137187089f`）；包内 `SHA256SUMS.txt` 由脚本重新生成覆盖两份固件。
- **未刷板**：本轮新固件尚未刷入板子；C5 3CAN 板（COM7）上跑的仍是旧构建。

---

## 二十二、2026-12-25 追加：离车泊入失败自动复位不再关闭授权（所有自动复位保留授权）· 一键刷机 C5/C6/ETH 三选一 · 引脚保存校验

用户要求「修复离车泊入失败自动复位不再关授权」，并「打包一份完整的 C5 及 C6 固件，用一键刷机 BAT 去兼容是刷 C5 还是 C6 还是 ETH」。

### 1. 离车泊入：所有自动复位保留总开关授权

- `vehicle_logic.h`（保持 CRLF）：
  - `awayParkClearToIdleLocked(uint32_t now)` 去掉 `disableAuthorize` 参数与整个「关授权」分支；所有自动复位统一置 `awayParkNeedRearm = true`（等条件释放或用户重新确认车位/开始后再允许再次自动触发）。
  - `awayParkFailAndResetLocked()`：`awayParkClearToIdleLocked(now, true)` → `awayParkClearToIdleLocked(now)`；失败时仍立即停注入、排还原、清空会话状态并回 IDLE（原因码 5/6/7/12 等保持不变），但**不再关闭总开关授权、不再向 NVS 写 `apEnabled=false`**（`awayParkAutoDisablePersistPending` 恒为 false，`awayParkPersistAutoDisableTick()` 保留为兼容 no-op）。
  - 自动 P 档复位（原因码 13）与 `parked → DONE` 8 秒复位行为不变（本来就保留授权）。
  - 唯一的授权关闭入口：用户手动关「离车泊入」总开关（`awayParkEnabledApply(false)`，`features/apEnabled=false`）。
- `dashboard_source.html`（保持 CRLF）：
  - 自动流程说明第 6 条改为「任何阶段失败都会自动复位所有状态（不再锁存卡住），但保留总开关授权；条件释放或点「已选好车位」重新确认车位后即可再来（只有手动关总开关才会关闭授权）」。
  - 去掉「流程失败已自动复位 — 请重新打开总开关授权」「已自动复位回第 1 步 — 请重新打开总开关 / 已复位 · 需重新授权」门禁横幅与 Hero 分支；`!enabled` 现在只表示用户手动未开/关掉总开关，统一显示「先打开「离车泊入」总开关」。
  - `needRearm` 门禁横幅/Hero 补充「授权保持打开」。
- `tools/host_tests/runtime_harness.cpp`：同步修改 6 处失败复位断言（发送停滞 7、会话超时 5、条件失效 12、ARMED 30 s 超时、BEGIN 120 s 超时、`testAutoParkResetKeepsAuthorization20261225` 失败段）：
  失败复位后断言 `awayParkEnabled && awayParkSimulationEnabled`、`awayParkNeedRearm`、`!awayParkAutoDisablePersistPending`、注入闸门关闭；
  重新确认车位（`awayParkManualSlotSet(true)`）或手动开始可再次进入 `WAIT_EXIT` / `BEGIN`；只有 `awayParkEnabledApply(false)` 才关闭授权。
- `tools/_sim_ui.py`：`{enabled:false, autoResetCount:2}` 现在应显示「先打开「离车泊入」总开关」（不再显示已复位）；新增 `{needRearm:true, autoResetCount:1, reason:5}` 显示「流程已自动复位」用例。

### 2. 一键刷机 BAT 兼容 C5 / C6 / ETH 三选一

- `tools/flash_auto.ps1`（UTF-8 BOM + CRLF）：
  - 双击「一键刷机.bat」后显示菜单：`1) C5 无线板 → firmware\rev3-c5`、`2) C6 无线板 → firmware\rev3`、`3) ETH-M 有线板 → firmware\rev3`（空回车默认 1=C5）。
  - 支持命令行跳过菜单：`一键刷机.bat c5|c6|eth`（位置参数绑定 `-Variant`）、`-Variant c6`、`-Port COM7`；`-Variant` 兼容别名 `rev3-c5`→c5、`rev3`→c6、`ethm/eth-m`→eth；未知板型直接报错退出。
  - ETH-M 有线板与 C5/C6 固件通用（开机按 PHY 自动识别板型，无协处理器校验冲突），菜单固定用 rev3（原厂 ESP-Hosted 版）；C5/C6 无线板必须各刷对应变体（刷错会报 Identified slave != Expected 并重启）。
- `tools/flash.py`：`--variant` 新增 `eth`（映射 rev3）；交互提示改为板型选择；刷后提示热点名改为 `JIANG-P4-3can`。
- `build/make_v2_pkg.ps1`：`$note`「一键刷机」段改菜单说明与参数（c5/c6/eth），新增本轮三段更新说明；「已知 / 未验证」更新为本轮统计与验证点。

### 3. 引脚保存校验（面板实时提示 + 固件分项报错）

- `dashboard_source.html`：引脚编辑新增重复引脚实时红字提示（点名重复的两路 TX/RX，`updatePinCheck`/`pinDuplicateMessage`），保存前拦截不提交；允许引脚范围按 `allowedPins` 动态显示（`pinAllowedText`）；「恢复默认」不再硬编码 C6 默认值。
- `web_api.h`（保持 CRLF）：`httpCanGpioSet()` 把原先合并的「0–54 之间六个不重复引脚」拆分为「引脚重复：A 与 B 都是 GPIO N（TX 与 RX 不能同脚，三路也不能复用）」/「本板型不可用（已被 USB / 以太网 / SDIO 占用）」/「超出范围（只能用 0–54）」，并带路名。
- `tools/host_tests/check_pins.cjs`（新增 26 项，接入 `run_host_tests.ps1`）。

### 验证与构建

- **宿主测试全过**（日志 `build\_host_tests_away_fail_keep_auth.log`）：CAN guards 23/0、awaypark 195/0、blackbox 122/0、
  vehicle-detect 45/0、runtime **851**/0（上一版 837 + 14 条断言）、replay 83+29+47=159/0、面板仿真 **26** 状态 0 失败、
  设置页 9 项 0 失败、引脚 **26** 项 0 失败，`ALL HOST TESTS PASSED`；dashboard 源 313,578 B → gzip 80,165 B。
- **一键刷机脚本自检**：`flash_auto.ps1` / `make_v2_pkg.ps1` PowerShell 语法解析 0 错误；菜单 1/2/3、默认空回车（cmd 空行）、
  位置参数 `c6`/`eth`/`rev3-c5`、`-Variant c5` 映射均实测正确；未知板型 `-Variant bogus` 报错退出（exit 1）；`flash.py` py_compile 通过。
- **双变体同源重编**（source SHA-256 `0ff4c0c13d48f34a9813998a8e1a0506c30963e98c18bd3877116db8bd3e78bb`，两份一致；ui SHA-256 `3c11d019f14ae36d8c6f4df2a8e20be890dcef4648894e603408f358731e8751`）：
  - `firmware\rev3-c5`：`B20261225_231416_992_0ff4c0c13d48-rev3-c5`（app 1,630,336 B，app SHA-256 `0b2c4df2b736a3992f00f1dcf6a4c560599dd013f627ccfb2f7f0d5fefc5f3c2`，
    merged SHA-256 `dc6fde942169f67e83ea8598792a07994b97507653de6fedbb10c57a8270a09c`，elf SHA-256 `5c13786890eb2bbf375554a3e1e8f055befe89fab6e7b9aff92f8df33d0d0e9a`，dashboardBytes 80165；日志 `build\_away_fail_keep_auth_build_c5.log`）。
  - `firmware\rev3`：`B20261225_231604_895_0ff4c0c13d48-rev3`（app 1,630,320 B，app SHA-256 `42785b5354537fb4a4defd877641fbdf7c18000a12546a8aae3f095de2a39a0f`，
    merged SHA-256 `34ed3e2382110cc542e5f4527e083b225fa4128dc21dce52c964d310829fc5cd`，elf SHA-256 `775b1e140784ff35fb46a2e37ae76f8ec2739b3d01ffcce136f9e5c353b0ac7a`，dashboardBytes 80165；日志 `build\_away_fail_keep_auth_build_c6.log`）。
- **测试包**：`release\P4-3CAN-ETH-WIFI-V2.0\` 与 `release\P4-3CAN-ETH-WIFI-V2.0.zip`
  （18,140,138 字节，sha256 `455809d8ac7ec1be5eb1fe38bc94b93d24720a6f938fa2d105a196e5f0204842`）；包内 `SHA256SUMS.txt` 由脚本重新生成覆盖两份固件与新脚本。
- **未刷板**：本轮新固件尚未刷入板子；COM7 上跑的仍是旧构建 `B20261225_161657_525_d87e533bc59a-rev3-c5`（热点在线）。

---

## 二十三、2026-12-26 追加：离车泊入「全关后倒计时」可自定义（3–60 秒，默认 20 秒）· C5 Wi-Fi OTA 小升级包

用户要求「离车泊入车门全关后倒计时固定 20 秒太长，开放到界面自定义秒数，最低 3 秒最高 60 秒」，并做一个「可通过 Wi-Fi 直接刷入的小升级包」。

### 1. 倒计时秒数可配（3–60 秒，默认 20 秒）

- `away_park_pure.h`（保持 CRLF）：新增 `AWAY_PARK_COUNTDOWN_MIN_SEC_PURE = 3`、`AWAY_PARK_COUNTDOWN_MAX_SEC_PURE = 60`、
  `AWAY_PARK_COUNTDOWN_DEFAULT_SEC_PURE = 20` 与 `awayParkCountdownSecValidPure(uint8_t sec)`；原
  `AWAY_PARK_COUNTDOWN_MS_PURE = 20000` 保留作默认 20 秒文档常量。
- `vehicle_logic.h`（保持 CRLF）：
  - 新增全局 `awayParkCountdownSec`（默认 20）；新增 `awayParkCountdownSecSet(uint8_t sec)`：先做 3–60 范围校验，
    再写 NVS `features/apCdSec`（`putUChar`），成功后才更新内存值；非法值不落盘。
  - `awayParkTick()` 进入 COUNTDOWN 时 `awayParkCountdownDeadlineMs = now + awayParkCountdownSec * 1000`（校验失败回落默认 20 秒）；
    改值只影响下一次进入倒计时，进行中的本轮 deadline 不变。
  - `featureCfgLoad()` 在 `if (featuresOpened)` 内加载 `apCdSec`（越界忽略，保持默认 20）。
- `web_api.h`（保持 CRLF）：
  - `awayParkStatsJson()` 新增 `countdownSec` / `countdownMs` / `countdownMinSec`（3）/ `countdownMaxSec`（60），
    均持 `awayParkMux` 读取；`countdownRemainMs` 语义不变（本轮倒计时剩余）。
  - `POST /api/away-park/config` 新增 `countdownSec` 参数：`awayParkParseU8Arg` + 3–60 范围校验，
    非法（`0/2/61/255/abc/空/-5/3.5/100` 等）返回 400「倒计时秒数必须在 3-60 秒之间」且不改配置；
    保存失败（NVS 写失败）返回 503；成功返回 200 + 新 stats。
- `dashboard_source.html`（保持 CRLF）：
  - 离车泊入页 `ap-controls` 新增「全关后倒计时」区块（`apSecCd`）：`<input type="range" id="apCdRange" min="3" max="60" step="1">`
    + 右上角当前秒数 `apCdVal`，拖动时实时显示秒数，松手（change）即 `POST config?countdownSec=N`，成功 toast「倒计时已改为 N 秒，下次全关后生效」，
    失败 toast 并由下次刷新回滚显示。区间来自 stats 的 `countdownMinSec/countdownMaxSec`（旧固件无字段时按 3/60 兜底），只读/还原中禁用。
  - 页面写死的「20 秒倒计时」全部改为按 `countdownSec` 动态显示：开门提示横幅、WAIT_EXIT Hero 副标题、COUNTDOWN Hero 标题
    （「车门已全关 — N 秒倒计时中」）；倒计时圆环 `total` 改用 `countdownMs`（兜底 `cdSec*1000`）；步骤条第 5 步与自动流程说明第 4 条改为通用文案。
- 测试：
  - `tools/host_tests/test_away_park_pure.cpp`（+10 条）：常量值 3/60/20 与边界 `0/2/3/20/60/61/255` 校验。
  - `tools/host_tests/runtime_harness.cpp`（+54 条）：`Preferences` stub 记录 `apCdSec → g_nvsCdSec`，`resetAll()` 复位为默认 20；
    新增 `testAwayParkCountdownConfig20261226()`：默认 20 秒、stats 字段 `20/20000/3/60`；9 组非法值均 400 且配置与 NVS 不变；
    设 3 秒 → 200、NVS=3、stats `3/3000`；走完整自动流程 `openThenCloseDoorAndReachCountdown()` 验证
    `deadline == cdStart + 3000`，倒计时中改 30 秒不影响本轮 deadline，2999 ms 仍 COUNTDOWN、3000 ms 进 BEGIN（请求码 12）；
    设 60 秒 → 200、NVS=60、stats `countdownMs=60000`。
  - `tools/_sim_ui.py`（+2 状态，共 28）：`countdownSec/countdownMs/countdownMinSec/countdownMaxSec` 进 base；
    新增 `countdownSec=5` 用例（Hero「5 秒倒计时」、滑条值 5、标签「5 秒」、timer total=5000）与 `countdownSec=60` 用例（Hero「60 秒倒计时」）。

### 2. C5 Wi-Fi OTA 小升级包

- 目录：`release\P4-3CAN-OTA-C5-B20261226_151600_082_b7358f1a34cb\`，内含：
  - `P4-3CAN-OTA-C5-B20261226_151600_082_b7358f1a34cb.bin`（app 分区镜像，1,631,632 字节，SHA-256 `8cab62d38ed09b86bd8a0043f35c06f9db0b70e7683d1312493ad4c406755e78`，文件头 `E9`，二进制内含构建号 `B20261226_151600_082_b7358f1a34cb-rev3-c5`）；
  - `OTA刷写说明.txt`（手机操作步骤 + 注意事项，UTF-8 无 BOM + CRLF）；
  - `build-info.json`（同 `build\local\rev3-c5\build-info.json`）、`SHA256SUMS.txt`。
- 手机刷入路径（固件自带 OTA，无需串口）：
  1. 手机连热点 `JIANG-P4-3can`（默认密码 `12345678`）→ 浏览器打开 `http://192.168.4.1/`；
  2. 设置页「固件 · OTA 更新」→「选择 .bin 文件」选 `P4-3CAN-OTA-C5-B20261226_151600_082_b7358f1a34cb.bin` →「开始升级」；
  3. 100% 后设备自动重启（~10–20 秒），重新连热点看设置页「构建编号」应为 `B20261226_151600_082_b7358f1a34cb-rev3-c5`，「离车泊入」页出现「全关后倒计时」滑条。
  固件 `POST /update`（`Update.begin/Update.write/Update.end`）只写程序区、**保留 NVS**（车型/引脚/Wi-Fi/离车泊入授权等配置不变）；
  刷写前 `prepareCanForMaintenance()` 失败会拒刷并记错误，可 `/api/ota/status` 查看。

### 验证与构建

- **宿主测试全过**（日志 `build\_host_tests_away_countdown.log`）：CAN guards 23/0、awaypark **205**/0（上一版 195 + 10）、
  blackbox 122/0、vehicle-detect 45/0、runtime **905**/0（上一版 851 + 54）、replay 83+29+47=159/0、面板仿真 **28** 状态 0 失败、
  设置页 9 项 0 失败、引脚 26 项 0 失败，`ALL HOST TESTS PASSED`；dashboard 源 316,411 B → gzip 80,859 B（原 313,578 B → 80,165 B）。
- **仅编译 C5（rev3-c5）**（用户本轮未要求 C6）：`build.ps1 -SiliconRevision rev3 -HostedSlave c5`，日志 `build\_away_countdown_build_c5.log`；
  source SHA-256 `b7358f1a34cb3e725bf09c613359360f5a0c75d4a901ffd7df3fa74488c870c7`、ui SHA-256 `6af3ff3aa1201c46c6527d845816c40f7b19685c746f7d9f8c4b40e95bc27097`；构建 `B20261226_151600_082_b7358f1a34cb-rev3-c5`（app 1,631,632 B，
  app SHA-256 `8cab62d38ed09b86bd8a0043f35c06f9db0b70e7683d1312493ad4c406755e78`，merged SHA-256 `04e18cfbfd44bb3418636b27e2e5c7673b9c277b600c74f8417607ec60d25b20`，elf SHA-256 `63157ece4b76b1e5c0b21795e7dfa497fce8b8f6868bca5cf2fcb72ed8263a24`，dashboardBytes 80,859）。
- **OTA 小包自检**：`P4-3CAN-OTA-C5-B20261226_151600_082_b7358f1a34cb.bin` 哈希与 `build-info.json.appSha256` 一致；文件首字节 `E9`（ESP app 镜像魔数）；
  二进制内可检索到构建号 `B20261226_151600_082_b7358f1a34cb-rev3-c5`；目录内 `SHA256SUMS.txt` 覆盖 bin / 说明 / build-info 3 项。
- **未重打完整包 / 未刷板**：完整包 `release\P4-3CAN-ETH-WIFI-V2.0.zip` 仍是上一轮产物（C6 rev3 本地也是上一轮源码）；
  `build\make_v2_pkg.ps1` 的 `$note` 已补记本版说明，下次完整打包自动带上。板子（WIFI-C5，COM7）当前跑的仍是旧构建
  `B20261225_161657_525_d87e533bc59a-rev3-c5`，待用户用手机走 OTA 刷入 `P4-3CAN-OTA-C5-B20261226_151600_082_b7358f1a34cb.bin` 后核对构建号。
- 备份：`build\_bak_away_countdown\`；补丁脚本：`build\_patch_away_countdown.py`、`_patch_docs_away_countdown.py`、`_make_ota_pkg.py`。

---

## 二十四、2026-12-27 追加：0x331 唤醒补发对齐上游（VH 屏障 · 回显成功才让位 · 独立唤醒边沿 · stats JSON 修复）

- **背景**：用户「已经插上了 C5 板子，休眠后再开机还是会重启两次」。12-24 两轮（休眠期补发门控 + 极限加固）后仍复现；
  本轮把本工程 `eap_norestart.h` / `doInjectTlsscRestore()` 与上游 `P4can-universal-noreboot-plus/tlssc_norestart.h`、
  `NO_REBOOT.md`、`P4can-No-Reboot/source/docs/EAP-ANTI-RESTART-PR.md` 逐条对照，找到 3 处移植时没带过来的机制 + 1 处状态 JSON 缺陷。
- **改动**（`eap_norestart.h`、`vehicle_logic.h`，均保持 CRLF）：
  1. **0x331 只要求 CAN B（VH）新鲜**：`eapNrReplayOnce()` 与 `doInjectTlsscRestore()` 由 `canTxTwaiTransmit()`
     （要求 `CAN_TX_FRESH_BOTH` = CAN A + CAN B 都新鲜）改为
     `canTxTwaiTransmitWithMaskTagged(&out, epoch, CAN_TX_FRESH_VH, CAN_TX_TRACE_SOURCE_TLSSC)`。
     上游原话：「屏障只要求 CAN B 新鲜：旧版要求 CAN A 也新鲜，冷启动时 CAN A 晚到会让整个补发窗口被拒」。
  2. **让位要以「回发成功」为前提**：`vehicle_logic.h` 新增 `tlsscRestoreLastEchoOk`（`doInjectTlsscRestore()` 里按
     `err == ESP_OK` 置位；原车 0x331 已是目标值/被召唤准入挡掉时也明确置 true/false）；
     `eapNrTick()` 的 `stockFresh` 让位条件改为 `stockFresh && tlsscRestoreLastEchoOk`（对齐上游 `tlssNrLastEchoOk`）：
     车在发但我们的回发被闸门/队列挡掉时，继续由 10 Hz 快铺接管。
  3. **独立唤醒边沿兜底**：`eap_norestart.h` 新增 `eapNrBusSlept`（`eapNrVehicleAwake(now)` 为假即置位）；
     `eapNrTick()` 在总线由静默恢复时自己调一次 `eapNrOnVehicleWake()`（监督任务唤醒只认 `recoverySleeping` true→false，
     若休眠期三路里有一路仍有残帧，sleeping 可能永不置位）；`eapNrOnVehicleWake()` 加 `eapNrLastWakeMs` 1.5 s 去重，
     两个唤醒触发点同一拍只补发一轮（10 帧 / 20 ms）。
  4. **stats JSON 引号修复**：`eapNrJson()` 里 `"busAwake":true","stockRx"` 多一个引号，整段不是合法 JSON →
     面板 `safe('/api/eap-norestart/stats')` 解析失败返回 null，「TLSSC 免重启」卡片读不到状态。已修并新增 `echoOk` 字段。
- **验证**：宿主测试全过（`build\_host_tests_eap_wakefix.log`）：CAN guards 23/0、awaypark 205/0、blackbox 122/0、
  vehicle-detect 45/0、runtime 905/0、replay 83+29+47=159/0、面板仿真 28 状态 0 失败、设置 9 项、引脚 26 项，
  `ALL HOST TESTS PASSED`；dashboard 未改（316,411 B → gzip 80,859 B）。
- **构建**（仅 C5，未编 C6，用户未要求）：`B20261226_185021_600_4273285ec990-rev3-c5`
  （source SHA-256 `4273285ec9904f5544868f3a87e6f9ac0e8c0a548fbb276cf783b7753757d85a`、
  ui SHA-256 `6af3ff3aa1201c46c6527d845816c40f7b19685c746f7d9f8c4b40e95bc27097`、
  elf SHA-256 `854c87a4e3d8151952b6ac432d09a9e27266325c88e9db7a64a6d4dd359f3f82`、
  app 1,631,824 B、app SHA-256 `adaf5b97b9c922ba35218c7130952f8dedf2d8534a49fdb49b356a974b074c1d`、
  merged SHA-256 `e66ac2ce5ab01c5b1381349c4634ca77ccc90592b45aed17aa2791fc7c183101`、dashboardBytes 80,859）。
- **OTA 小包**：`release\P4-3CAN-OTA-C5-B20261226_185021_600_4273285ec990\`（bin 1,631,824 B + `OTA刷写说明.txt` +
  `build-info.json` + `SHA256SUMS.txt`，3 项哈希全验一致；bin 首字节 `E9`、二进制内含构建号）。
- **未验证（需实车）**：车机是否不再连续重启 2 次。唤醒后请抓 `/api/eap-norestart/stats`
  （期望 `wakePrimeCount` +1、`wakePrimeOk` ≈ +10、`fastSent` 增长、`echoOk=true`、`replayFail` 不涨、`sleeping=false`、`busAwake=true`）。
  另注：上游 README 称「仍有部分概率重启，尤其是 USB 供电和 300.12 系统」；若车机软件 ≥2026.14，0x331 改写本就被上游标注封堵，重启可能另有原因。
- 备份：`build\_bak_eap_wakefix\`；补丁脚本：`build\_patch_eap_wakefix.py`。

---

## 二十五、2026-12-27 追加：0x331 冷启动抢跑（车内 USB 供电每次上车的首帧提前发出）

- **背景**：用户实测车机 `2026.26.300.12`、车内 USB 口供电、板子跑 12-26 `151600` 构建，每次上车仍重启 2 次。
  车内 USB 口在车辆休眠时断电 → 每次上车板子与车机 MCU 同时冷启动；旧版第一帧 0x331 要等 setup 里十几段 NVS
  配置加载 + 三路 CAN 安装全部跑完才发，晚于车机 MCU 第一轮读 DAS 配置 → 第一轮落空锁存 → 多重启一轮。
  上游 README 也注明「USB 供电 + 300.12 仍有概率重启」。
- **改动**（`eap_norestart.h`、`can_core.h`、`web_api.h`、`.ino`，均保持 CRLF）：
  1. `eap_norestart.h` 新增 `eapNrEarlyFeatureGate()`（profile 支持检查 + 只读 `features` 命名空间 `cfg3282`
     blob[14] bytes[2]/bytes[4] 或旧键 `banned`/`tlRestore`，`banDefV1`/`tlRestoreDefV1` 未打标则默认开启，fail-closed）
     与 `eapNrEarlyColdBootPrime()`（`eapNrBootPrimeDone` / 管理性禁发 / USB 被动模式 早退 → 门控 → `eapNrLoad()` →
     `eapNrEnabled && eapNrFrameValid && activeCanBIsChassis()` → 先落 `bannedCar=true; tlsscRestoreEnabled=true;` →
     未装则 `p4CanInstall(p4CanBusB(), …)` → `twaiReady = p4CanOnline[p4CanBusB()]` → `eapNrBootPrime()`）。
  2. `.ino`：在 `Vehicle Profile=…` 打印之后、配置加载之前调用 `p4CanGpioLoadAtBoot(); eapNrEarlyColdBootPrime();`；
     三路安装循环改为「`p4CanHandles[bus]` 已存在则取 `p4CanOnline[bus]`，否则才 `p4CanInstall`」，避免 CAN B
     被抢跑提前装好后重复 install 返回 false 触发 `restartP4CanSafely()`。
  3. `can_core.h` 新增 `bootCapEapPrimeMs`；`web_api.h` `bootCaptureToCsv()` 新增事件行
     `EAP_NR_0x331_PRIME`（`cached 0x331 boot replay (first frame sent)`），只在 boot prime 首帧 `err == ESP_OK` 时记一次。
- **设计取舍**：不改补发节奏（仍 10 帧 / 20 ms，之后 60 s 10 Hz 快铺）；不整体搬 `featureCfgLoad`（避开 600 行带副作用逻辑），
  早读失败或任一门控不满足就直接返回，由 setup 原有 `eapNrLoad()/featureCfgLoad()/eapNrBootPrime()` 兜底。不新增服务端/串口依赖。
- **验证**：宿主测试全过（`build\\_host_tests_eap_coldboot.log`）：CAN guards 23/0、awaypark 205/0、blackbox 122/0、
  vehicle-detect 45/0、runtime 905/0、replay 83+29+47=159/0、面板 28 状态 0 失败、设置 9 项、引脚 26 项，`ALL HOST TESTS PASSED`；
  dashboard 未改（316,411 B → gzip 80,859 B）。
- **构建**（仅 C5，未编 C6）：`B20261226_191131_517_7fff29b7b92a-rev3-c5`
  （source SHA-256 `7fff29b7b92ad567551ef5cb9a728264893963bff90a200ef358c063bc70f119`、
  ui SHA-256 `6af3ff3aa1201c46c6527d845816c40f7b19685c746f7d9f8c4b40e95bc27097`、
  elf SHA-256 `f0eac6e92a2f11e3de4919f30b021362032748d0afbb66b46ac2c82efb4de6c4`、
  app 1,632,576 B、app SHA-256 `240ac48a2986e6640eae4c7a6fb9ea972ebc3503c719f9066711847db0bb2b8c`、
  merged SHA-256 `f90f9d44b50db5a5372c5bc9a695b9804b21cdcc16d7adceb845aca9ca4521f9`、dashboardBytes 80,859）。
- **OTA 小包**：`release\P4-3CAN-OTA-C5-B20261226_191131_517_7fff29b7b92a\`（bin 1,632,576 B + `OTA刷写说明.txt` +
  `build-info.json` + `SHA256SUMS.txt`）。
- **未验证（需实车/上车）**：本轮只是把首帧提前（**推断**能把「2 次」降到「1 次或 0 次」），需刷入后看
  `/api/system/boot-capture.csv` 里 `EAP_NR_0x331_PRIME` 的 `time_ms` 是否明显早于旧版（应在 `FIRST_CAN_B_ANY` 附近、
  配置加载之前），并统计车机上电后的重启次数。另有未排除可能：车机两段式重启 / 2026.14+ 对 0x331 校验更严。
- 备份：`build\_bak_eap_coldboot\`；补丁脚本：`build\_patch_eap_coldboot.py`。

---

## 二十六、2026-12-27 追加：蓝牙独立于热点（热点起不来也能蓝牙全量控制）+ 热点后台重试 + 蓝牙控制页

- **要求**：用户「1、通过蓝牙要能完全控制，现在有个问题，wifi 总是拉不起来网页，是否可以通过蓝牙解决。
  2、直接编译完整大包通过 USB 刷进去」；随后明确「不需要编译 C6 只需要编译 C5」。
- **背景/现象（板端实测，旧构建 151600）**：`/api/wifi/status` 里 `networkState=READY`、`apActive=true`、`ip=192.168.4.1`、
  `hostedWifiStarted=true`、`autoOffMin=0`（未开上电自动关），但同一时刻 `sleeping=true`（车已休眠，车辆休眠事件会关热点）；
  手机/电脑侧热点时有时无，网页经常打不开。BLE 本身在旧固件里就依赖「热点已成功启动」才允许初始化，热点一失败，
  网页与蓝牙一起不可用。
- **改动（第二版，最终版；第一版有启动崩溃已废弃）**：
  1. `p4_network.h`（CRLF）：新增 `p4NetworkWifiStartedAtMs`（`p4NetworkBeginWifi()` 成功置 `wifiStarted=true` 时记 millis）；
     `p4NetworkAllowsBle()` 由「只认 apStarted」改为 `apStarted || (wifiStarted && now-wifiStartedAt >= 8000ms)`
     （保留旧安全时序：热点 8 秒内先起；8 秒仍没起就放行蓝牙）。
  2. `ble_api.h`（LF）：`p4BleApiTask` 开头的等待门控加 15 秒兜底——超时后无论热点是否起来都尝试初始化 BLE。
  3. `web_api.h`（CRLF）：
     - `webTask` 先注册全部路由并 `p4BleApiEnsureStarted()`（不再等热点成功）；HTTP `server.begin()` 仅在
       `!p4BoardIsWifi() || p4NetworkApStarted` 成立时调用（Wi-Fi 板热点未起前不调，避免 lwIP 未初始化触发
       `assert failed: tcpip_send_msg_wait_sem (Invalid mbox)` 循环崩溃——第一版把 `server.begin()` 提前就踩了这个坑）；
       `webServerStarted` 之后才 `handleClient()`。
     - 新增 `wifiApRetryTick()`：开机门控（`wifiApBootDone` 置位前不开跑，15 s 兜底）；`lastRetryMs==0` 首次只记时间；
       之后每 5 s 重试一次 `wifiApActivate()`，只重试「初始从未起过 / 休眠唤醒恢复失败」，
       用户手动关（kind 1）、上电自动关（kind 2）、车辆休眠关（kind 3 休眠中）不重试。
     - `webTask` 主循环 `wifiAutoOffTick(); wifiApRetryTick(); blackboxMonitorTick(); webBeat++; vTaskDelay(1);`。
- **蓝牙控制页（Web Bluetooth，免连热点）**：
  - `build\ble_control_bridge.js`（约 14.9 KB，LF）：拦截 `window.fetch`，所有 `/api/` 请求改走 BLE NUS GATT
    （Service `6e400001-…` / RX `6e400002-…` 写 / TX `6e400003-…` Notify；首请求带响应写触发配对，成功后切无响应写；
    20 字节分片；id 匹配；跨分片 UTF-8 拼接；同 GET 在途合并；30 s 超时；非 `/api/` 透传原生 fetch）；
    `/update` XHR 被拦截并提示改用 USB 或热点网页升级；页面右下角浮动条（连接蓝牙 / 断开 / 重连）。
  - `build\_make_ble_page.py`：由 `dashboard_source.html` 生成 `build\ble_control.html` 与
    `release\P4-3CAN-BLE控制页.html`（331,471 B，sha256 `0adc2622d1380a7a6819ba0698338dae63920f603e4fbc6b3c5923b2f26a01d3`）。
  - 自测：`node build\_test_ble_bridge.cjs` 模拟 Web Bluetooth + 固件协议 **pass=24 fail=0**。
  - `tools\ble_api_cli.py`（bleak 命令行）：`--scan` / `"GET /api/…"` 多命令 / `--repl` / `--address`。
- **测试**：宿主测试全过（`build\_host_tests_ble_control2.log`）：guards 23/0、awaypark 205/0、blackbox 122/0、
  vehicle-detect 45/0、runtime 905/0、replay 83+29+47=159/0、dashboard scripts=1 node_exit=0、面板 28 状态、
  Settings 9、Pins 26，`ALL HOST TESTS PASSED`。
- **构建**（按用户要求只出 C5；C6 变体未纳入本包）：
  - C5：`B20261226_193413_945_d609d7ca9e6b-rev3-c5`（source SHA-256 `d609d7ca9e6b8751f3a9e98cb45fc68aa85d525e049a3a06fecd8974035afa45`、
    ui SHA-256 `6af3ff3aa1201c46c6527d845816c40f7b19685c746f7d9f8c4b40e95bc27097`、
    elf SHA-256 `d4b9f0c9d0b5cd9c7bf271a76817cd91deb3ffd6cb496d9902cec33388d94233`、
    app 1,632,864 B、app SHA-256 `7e5c5145dbfcb5e67855be67aa217918a8b26f4777e3424979016cfea8033e13`、
    merged SHA-256 `eaaefc7a97924645628f890ade61d6fb47aa702e01cee439a2186f934b7455b5`、dashboardBytes 80,859）。
- **USB 刷入与板端实测（WIFI-C5，COM7）**：
  - 板子出厂 `otadata` 曾指向 app1，已写 `0xe000` otadata 切片指向 app0；本轮 `python tools\flash.py --port COM7 --variant rev3-c5 --app-only`
    写 app 分区 `0x10000`（1,632,864 B，Hash verified，保留 NVS 车型/WiFi 配置）。
  - 刷后 COM7 无 panic 日志；`/api/system/build` 经蓝牙返回 `buildId=B20261226_193413_945_d609d7ca9e6b-rev3-c5`、
    `boardType=WIFI-C5`、`resetReason=POWERON`；
    `/api/ble/status`：`ready=true`、`connected=true`、`secEncrypted=true`、`advStarted=true`、`notifyOk=42`、`notifyErr=0`；
    `/api/wifi/status`：`networkState=READY`、`apActive=true`、`autoOffMin=0`、`sleeping=true`。
  - BLE 扫描可见 `44:BD:8D:CD:D1:B2 rssi=-36 name=JIANG-P4-3can nus=True`；bleak 配对连接、MTU 256、三接口调用全部成功。
- **完整包**：`release\P4-3CAN-ETH-WIFI-V2.0.zip`（`make_v2_pkg.ps1 -C5Only`，只含 `firmware\rev3-c5`，
  含 `蓝牙控制页.html`、`tools\ble_api_cli.py`、`测试说明.txt`、`双引擎-上游基线流程说明.md`、`SHA256SUMS.txt`）。
- **未验证**：Web Bluetooth 在真机浏览器（Chrome/Edge 桌面、安卓 Chrome、iPhone Bluefy）的配对弹窗 / MTU 行为本机无法自动化，
  仅用 Node 模拟通过（24/24）；蓝牙控制页里所有 `/api/` 接口走同一固件通道，本轮已实测 build/ble/wifi 三接口，
  其余接口未逐条经 BLE 点测。热点「拉不起来网页」本身：固件侧热点状态已 READY/active，车已休眠（sleeping=true）会被车辆休眠事件关闭，
  建议车 Ready（未休眠）时再用热点网页复测一次。
- 备份：`build\_bak_ble_wifi_decouple\`（第一版原文件）、`build\_bak_ble_wifi_decouple2\`（第二版前文件）；
  补丁脚本：`build\_patch_ble_wifi_decouple.py`、`build\_patch_ble_wifi_decouple2.py`、`build\_patch_pkg_ble.py`。

---

## 二十七、2026-12-27 追加：蓝牙控制页 → 安卓 APK（原生 BLE 桥接，适配折叠屏）

- **要求**：用户「这个蓝牙控制页面是否可以开发成安卓 apk，适配小米 18FOLD」→「开始做」。
- **结论/形态**：固件不改。Android WebView 不支持 Web Bluetooth（`navigator.bluetooth` 仅 Chrome 有），
  故做成原生 App：WebView 内嵌同一份蓝牙控制页，页面 `/api/` 的 fetch 由 `ble_control_bridge_android.js`
  经 `@JavascriptInterface`（`window.P4Native`）交给原生 `BluetoothGatt` 走同一套 NUS 协议
  （Service `6E400001-…` / RX 写 / TX Notify / 一行 JSON `{id,method,path,body}`）。
- **工程**：`E:\tesla-fsd\p4can-pure-edition-ethm\android-apk\`（Gradle 8.14.3 + AGP 8.13.0 离线构建，JDK 17，Java 17，无第三方依赖）。
  - 包名 `com.p4can.blecontrol`，应用名「P4-3CAN 蓝牙控制」，versionName 1.0 / versionCode 1，
    minSdk 26、compileSdk/targetSdk 35、buildTools 35.0.0。
  - `MainActivity.java`：WebView 载入 `file:///android_asset/ble_control.html`；运行时申请权限
    （API 31+ `BLUETOOTH_SCAN`（neverForLocation）+ `BLUETOOTH_CONNECT`；API ≤30 `ACCESS_FINE_LOCATION`），
    蓝牙未开弹系统开启；edge-to-edge + WindowInsets（systemBars | displayCutout | ime）留边；
    折叠屏适配：`resizeableActivity=true` + `configChanges`（内外屏/分屏切换不重建 Activity，BLE 连接不断）、
    深浅色栏适配、返回键先 `webView.goBack()`。
  - `BleManager.java`：原生 BLE 状态机——扫描（按服务 UUID 或名称 `JIANG-P4-3can`，5 s 取最强 RSSI）→
    `connectGatt(TRANSPORT_LE)` → 未绑定先 `createBond()`（Just Works + LE SC，等 `ACTION_BOND_STATE_CHANGED`，12 s 兜底）→
    `discoverServices()` → `setCharacteristicNotification` + 写 CCCD `0x2902` → `requestMtu(247)`（2.5 s 兜底）→ ready；
    写入统一 `WRITE_TYPE_DEFAULT`（带响应）20 字节分片串行队列，8 s 超时；通知 value 原样 base64 送 JS；
    GATT 回调统一切主线程；超时/断开/错误逐级回传 JS；`getStateJson()` 供页面刷新后回读连接状态。
  - `NativeBridge.java`：`@JavascriptInterface` 暴露 `hasBluetooth / connect / disconnect / writeChunk / getState / setScreenOn`。
  - `build\ble_control_bridge_android.js`（LF）：与 Web 版同一套 fetch 拦截逻辑（20 字节分片、base64、
    未连接拒绝、非 `/api/` 透传、`/update` 不拦截且禁用 OTA 按钮、底部 `#bleBar`），另加：
    初始化 `getState()` 回读（页面刷新后仍显示已连接）；首次 ready 后自动 `location.reload()` 让面板重新拉数据；
    本端断开后的迟到 disconnected 回执忽略（不破坏紧接着的重连）；连接期间保持亮屏。
  - `build\_make_ble_android_page.py`：生成 `android-apk\app\src\main\assets\ble_control.html` 与
    `release\P4-3CAN-BLE控制-Android网页版.html`（334,674 B，sha256 `0b5ddd3c22a75737689155bd9d1c660f321e690e6ea6daee566f259d65610aa2`）；
    首配页无连接提示语由「请确认手机仍连接 JIANG-P4-3can 的 Wi-Fi」改为「请点击右下角『连接蓝牙』连接板子（JIANG-P4-3can），连接成功后页面会自动刷新」；
    APK 版样式补充：禁长按选字/呼出菜单（输入框除外）、`touch-action: manipulation`、`overscroll-behavior: none`。
  - `android-apk\build_apk.ps1`：一键（重生成页面 → `gradle assembleRelease --offline` → 拷贝 release 目录）。
- **产物**：`release\P4-3CAN-BLE控制-Android-v1.0.apk`（111,517 B，sha256
  `5f3d9bd67f1b8dc2d2b177dabb1df13f84942218481c785e7f84adb0d5ef3d79`，APK v2 签名（debug keystore，侧载安装），
  aapt2：package `com.p4can.blecontrol` versionCode 1 versionName 1.0 minSdk 26 targetSdk 35，label「P4-3CAN 蓝牙控制」，
  权限 `BLUETOOTH_SCAN(neverForLocation)` / `BLUETOOTH_CONNECT` / `BLUETOOTH` / `BLUETOOTH_ADMIN` / `ACCESS_FINE_LOCATION`（后三 maxSdk 30））。
- **验证**：
  - Node 自测 `build\_test_ble_android_bridge.cjs`（模拟 `P4Native` + 固件协议）：**pass=26 fail=0**
    （每次写入 ≤20 字节、UTF-8 跨分片中文、POST 表单 body、并发排队/同 GET 合并、绝对 URL、/update 不拦截、
    断开挂起请求失败、重连、原生报错路径）。
  - 模拟器（android-35 google_apis x86_64；自建 `p4fold` 2160×1916@400dpi 折叠内屏）：`adb install` 成功、启动渲染截图正常；
    点「连接蓝牙」→ 状态条先显示「正在扫描 JIANG-P4-3can…」→ 5 s 后「连接失败：未发现 JIANG-P4-3can（确认板子已上电、蓝牙未被其他手机占用）」
    （原生扫描/状态回传链路通）；`wm size 1080x2400 && wm density 420` 模拟切外屏：进程 PID 不变（Activity 未重建）、
    页面单列布局正常；关闭模拟器。
- **未验证（需真机）**：小米 18 Fold 实际 BLE 配对弹窗/绑定、首次加密与 MTU 协商、掉线重连、
  HyperOS 权限/后台策略、真实铰链/多窗口表现（模拟器没有真实 BLE 设备，无法测真连接）；APK 内 OTA 仍禁用（与蓝牙控制页一致）。

---

## 二十八、2026-12-27 追加：完整重打包（C5 + C6 双变体 + Android 蓝牙控制 App + 一键刷机）

- **要求**：用户「打包一个新的 3can 固件（包含 C5 C6），含一键刷机，支持这个蓝牙 app 控制的」。
- **固件（两份同源 `d609d7ca9e6b…`，均含 2026-12-27「蓝牙独立于热点 · 热点失败后台重试」与 0x331 冷启动抢跑）**：
  - `firmware\rev3-c5`：`B20261226_193413_945_d609d7ca9e6b-rev3-c5`（app 1,632,864 B，
    app SHA-256 `7e5c5145dbfcb5e67855be67aa217918a8b26f4777e3424979016cfea8033e13`，merged `eaaefc7a97924645628f890ade61d6fb47aa702e01cee439a2186f934b7455b5`）
    → ETH-M 有线板 / WIFI6-DB（C5）无线板；已 USB 刷 WIFI-C5 板实测蓝牙控制接口。
  - `firmware\rev3`：`B20261226_193613_047_d609d7ca9e6b-rev3`（app 1,632,848 B，
    app SHA-256 `602282191c6b9d6a48aff96dd7ba8d67a9922ad8e654a88e0312bb0be43460d8`，merged `86bad730a89b3ec062c5dd6ccb360ce9af808a36a5b46b7c9af07a7132d0d52f`）
    → ETH-M 有线板 / C6 无线板；同源编译，未上板实测。
- **包内容**（`release\P4-3CAN-ETH-WIFI-V2.0\` 与同名 zip）：
  `一键刷机.bat`（CRLF ASCII 包装）+ `tools\flash_auto.ps1`（已支持按包内是否存在 `firmware\rev3` 决定
  C6 选项显隐 / ETH-M 用哪份；完整包 = 三选一：1=C5 → rev3-c5、2=C6 → rev3、3=ETH → rev3）+
  `tools\esptool.exe`、`tools\flash.py`、`tools\ble_api_cli.py`、`tools\can3_tx_test.py`、
  `Android\P4-3CAN-BLE控制-Android-v1.0.apk`（111,517 B，sha256 `5f3d9bd67f1b8dc2d2b177dabb1df13f84942218481c785e7f84adb0d5ef3d79`）、
  `蓝牙控制页.html`（331,471 B）、`测试说明.txt`（已加【手机 App：蓝牙控制】段与 APK 说明）、
  `双引擎-上游基线流程说明.md`、`build-info.json`（C5）、`SHA256SUMS.txt`（20 项全部校验通过）。
  - `make_v2_pkg.ps1` 不带 `-C5Only` 即出双变体完整包，并把 APK 拷贝到包内 `Android\`。
- **zip**：`release\P4-3CAN-ETH-WIFI-V2.0.zip`，18,355,973 B，sha256
  `7bd4ae7418280c7459b06dc96839637a0123eb42dc0ae465517cd5fe76f9481b`。
- **验证**：包内 SHA256SUMS 20/20 一致；`一键刷机.bat` 为 CRLF；包内 `测试说明.txt` 含双变体构建号/哈希、Android App 段、
  BLE 独立说明。包内 `flash_auto.ps1 -Variant c5 -DetectOnly` 当时因板子 COM7 已不在线报「没找到任何串口」（环境问题，非脚本错误）。
- **未验证**：C6 板未上板；Android App 真机（小米等）BLE 实连未测；一键刷机整片刷写本轮未执行（避免清空板上 NVS）。

---

## 二十九、2026-12-26 追加：FSD 可视化 / 注入策略 / Lane Graph 移植到 3can 固件（LAB，默认关）

- **要求**：用户「移植到 3can 固件」——把 2can（`t2can-p4-ethm-tx`）的整组 FSD 可视化（LAB）功能搬到 3can（`P4-CAN-Universal-v3.29.3`）。
  3can 基线（P4CAN-PureEdition v3.29.3）本身没有这组代码，只有方向相反的 `fsd_hide.h`「隐藏 FSD 界面」。
- **移植内容**（按 2can 原样对齐；唯一改动：`fsdLabSupported()` 改为 `activeCanBIsChassis()`，本工程没有 Model S 2017 档案）：
  - **新增文件** `fsd_ap_policy_pure.h`（自 2can 原样拷贝，纯逻辑、可宿主测试）：注入策略
    `0=始终注入 / 1=AP 优先（默认） / 2=最小注入`；AP 接管并稳定 1 s 后才允许改写；最小注入只在接管后改写 500 ms；
    接管后若出现 abort(8/9)，3 s 内刚注入过则判「疑似注入诱发 abort」并锁定，直到人工复位（开关 FSD 视觉或换策略即复位）。
    设计来源：Tesla 2026.14.x 对「CAN 注入正在进行」挡下 AP/TACC 接管，上游（flipper-tesla-fsd）对策是 AP-First。
  - **`vehicle_logic.h`**：
    - 策略状态 `fsdApPolicy`（~392）；`fsdApPolicyObserveDas()` 在 `handle921`（0x399）`countryOverrideAuthorizationBarrierUnlock` 之后调用（3596）；
      `featureCfgLoad()`（8025）读回 NVS `features/fsdVisual`（packed `enabled|value<<1`）、`fsdPolicy`（默认 1=AP 优先）、`fsdLaneGraph`（8172-8187 块）。
    - fsdLab 段（~6640 起）：`FsdLabSignal`（两路：0=0x3FD mux0 bit46 `UI_enableFullSelfDriving`，data[5] bit6；1=0x3FD mux2 profile，data[7] bits4..6）、
      `fsdLabObserveStock()`（6648/6764：记原车值与数据年龄、收帧计数、判断是否允许回显）、`fsdLabComposeLocked()`（6781：屏障内改写 + 注入计数）、
      `fsdLabApply()`（开关/写值 + NVS 持久化 + 清 abort 锁）、`fsdLabSetPauseOnAp()`、`fsdLabSetPolicy()`、`fsdLabSetLaneGraph()`。
    - **mux0 与 TLSSC 共用一次回显**：`tlsscTransmitWithFsd()`（6868）在同一 `canTxBarrierMutex` 持有内先 `fsdLabComposeLocked()` 再发帧
      （FSD 写 bit46、TLSSC 写 bit38/39，互不覆盖，同一帧只发一次，不加总线负载）；`injectTLSSC()`（6891）顶部 `fsdLabObserveStock(src)`、
      末尾走 `tlsscTransmitWithFsd`；只发了 FSD 的那一帧不污染 TLSSC 的状态与计数（旧 `tlsscTransmitGuarded` 保留未调用）。
    - **mux2 单独回显** `fsdLabEchoMux2()`（6826）：`can_runtime.h` 的 `case 1021`（0x3FD）`else if (mux == 2)` 触发（901），走 `canTxTwaiTransmitValidated(..., CAN_TX_FRESH_BOTH, ...)`。
    - **Lane Graph**：0x3FD mux1 bit45 `UI_showLaneGraph`；`fsdLabEchoLaneGraph()`（6851）由 `can_runtime.h:899` 在 mux1 的 `visionControlObserveStock(f)` 之后调用；
      它只声明「要画车道图」，不动 FSD 状态机、不挡 AP（上游列 beta 且未上车验证，这里同样未验证）。
    - **门控**：`labMenuEnabled`（3can 默认 true，`p4can_core_state.h:143`）+ `fsdLabSupported()`（= `activeCanBIsChassis()`，CAN B 必须是底盘）；
      `can_runtime.h:98` 在 `invalidateDas` 时调 `fsdApPolicyInvalidate(now)`。**默认关**（`fsdVisual` 无键=关、策略默认 AP 优先、`pauseOnAp`=关、`laneGraph`=关）。
  - **网页接口**（`web_api.h`）：
    - `GET /api/lab/fsd/stats`（`fsdLabStatsToJson` 8222）：`supported/labEnabled/pauseOnAp/apBlocked/enableEcho/policy/policyAllows/dasValid/apState/abortLatched/injectionSuspected/abortCount/laneGraph/laneGraphRx/laneGraphTxOk/laneGraphTxFail/enableValue/enableOriginal/enableAgeMs/enableRx/enableTxOk/enableTxFail` 与 `profile*` 同族。
    - `POST /api/lab/fsd/update`（`httpFsdLabUpdate` 8271）：`field=enable|profile|pauseOnAp|policy|laneGraph`，`enabled=0|1`，`value=0|1`（`profile`/`policy` 可为 `2`）；
      参数错 400 `Invalid FSD field, enabled or value`；不支持或 `enabled=1 && !labMenuEnabled && field!="policy"` → 409 `Requires LAB and Chassis CAN B`；写失败 503 `FSD update unavailable`；成功 200 回整份 stats。路由注册在 8602-8603。
  - **面板**（`dashboard_source.html`，沿用 3can 风格）：「更多功能 → 智驾核心」卡片「隐藏 FSD 界面」下方新增行
    「FSD 可视化 · 0x3FD 回显改写 · 默认关」（`fsdVisRow`，1114）+ 子面板：接管状态、策略闸门、mux0 回显 收帧·成/败、mux2 回显、车端原值·数据年龄、
    注入策略下拉（始终注入 / AP 优先 / 最小注入）、AP 期间暂停（只在「始终注入」下有效）、Lane Graph（收帧·成/败 + 说明）。
    JS：`fsdVisPolicyHint()`（3351）、`refreshFsdVis()`（3356，随 `refreshMoreAll` 刷新）；`bindToggle` ×3 + 策略下拉 change 监听；`bindCollapse('fsdVisRow','fsdVisPanel')`。
  - **`index_html.h`** 由 `tools/build_dashboard.py` 重新烘焙：dashboard source=321,676 B，gzip=82,181 B，SHA-256 `9d71f163c68b2e838c63ca8a4acd476c14e117261b4cf25635dd1f99cda77a79`。
- **宿主测试**：新增 `tools/host_tests/test_fsd_policy_pure.cpp`（9 场景：always / preEngage / apFirst / minimal / abort / reset / noPicture / laneGraph / setPolicy，46 checks 0 failures），
  `tools/host_tests/run_host_tests.ps1` 已挂入。全量（`build/_host_tests_fsd_lab.log`）：CAN guards 23/0、awaypark 205/0、blackbox 122/0、vehicle-detect 45/0、fsd 策略 46/0、
  runtime 905/0、replay 83+29+47、面板 28 状态 0 失败、设置 9/0、引脚 26/0，`ALL HOST TESTS PASSED`；`check_dashboard_js.py` node_exit=0。
- **构建**（同源 `52a7855dd0185bd6…`，均通过 build_identity 校验）：
  - C5 `B20261226_224243_364_52a7855dd018-rev3-c5`：app 1,638,576 B，app SHA-256 `5d13d4ad1dd00ec6aeceea7aa1a9be91a3dbfa39d30c85d8f532c690d533705e`，
    merged SHA-256 `8d486e1ed0f173d724ac5984e12ee1519f73678f8d808ad794fe0ad2c622daa6`，elf SHA-256 `99b543032a475c84705e4577d3a6780cb0f9e60dad24d9ef8c640a2c0ca968b4`；日志 `build/_fsd_lab_build_c5.log`。
  - C6/ETH `B20261226_224900_483_52a7855dd018-rev3`：app 1,638,464 B，app SHA-256 `0d1e8c44eafc2732c2dee1d4cb15d8f13784200471f659365f54d10a75747d6c`，
    merged SHA-256 `d133be824ee1c6aeba94a286f6766955f7c9719a6cc520406545d1d7c90a5e56`，elf SHA-256 `be81e1a399d9b1bd6c6ac0175ec504bdf839569fe23bcf158d42b6e18d5cf068`；日志 `build/_fsd_lab_build_c6.log`。
  - **二进制核对**（`build/_check_fsd_lab_bin.py` 同款检查）：两份 app.bin 均含 `/api/lab/fsd/stats`、`/api/lab/fsd/update`、三条错误串、`fsdVisual`/`fsdPolicy`/`fsdLaneGraph`；
    内嵌 gzip 解压 321,676 B（SHA-256 同上 `9d71f163…`），含 `fsdVisSw`/`fsdVisPolicySel`/`fsdVisPauseSw`/`fsdVisLaneGraphSw`。
- **BLE 控制页 / APK / 完整包**：
  - `build/_make_ble_page.py` 重生成 `蓝牙控制页.html`（336,736 B）；`build/_make_ble_android_page.py` 重生成 Android 内嵌页（339,939 B）。
  - `android-apk/build_apk.ps1` 重打 `release/P4-3CAN-BLE控制-Android-v1.0.apk`（112,857 B，sha256 `95a2b9c8c730c7cd9d468c1b4406d6f1b2f9770d4d1a3bcf2fb4b1f8e35bf903`，内嵌新面板已核对）。
  - `build/make_v2_pkg.ps1` 重打 `release/P4-3CAN-ETH-WIFI-V2.0/` 与 `P4-3CAN-ETH-WIFI-V2.0.zip`，`$note` 已加【2026-12-26 更新（FSD 可视化）】段并更新构建号/宿主测试统计。
- **完整包**：`release/P4-3CAN-ETH-WIFI-V2.0/` 与 `release/P4-3CAN-ETH-WIFI-V2.0.zip`（18,379,918 B，sha256 `8db6a932fca204c1aaa12489e3a79c0aa8ccf447a7627abb3525e538748fe1c5`）；包内 C5 `firmware/rev3-c5/app.bin` 1,638,576 B、C6/ETH `firmware/rev3/app.bin` 1,638,464 B、Android APK 112,857 B、`蓝牙控制页.html` 336,736 B、`一键刷机.bat`（CRLF）、`测试说明.txt`（已加【2026-12-26 更新（FSD 可视化）】段）、`双引擎-上游基线流程说明.md`（含第三十七节）、`SHA256SUMS.txt` 20/20 一致。
- **未验证 / 风险**：尚未实车/板测（0x3FD mux0 bit46 / mux2 / mux1 Lane Graph 车端表现、AP 优先/最小注入、abort 锁）；未整片刷写。
  对非批准地区启用 FSD 可视化可能违反 Tesla 服务条款，属用户自担风险；本功能默认关，需 LAB 总开关 + CAN B 为底盘才可用。

---

## 三十、2026-12-27 追加：C6 无线板固件改为 16MB Flash（32MB 版 C6 不再发布）· ETH-M 改回 rev3-c5

- **要求**：用户「C6 的那个固件改成 16mb flash 的，32mb 的不要了」。
- **原因**：C6 无线板（板载 ESP32-C6，原厂 stock ESP-Hosted）只有 16MB Flash，原来 rev3 按 32MB 编出的 32MB 整片镜像（merged.bin 33,554,432 B）刷不进 16MB 板。
- **改动**：
  - `build.ps1`：按变体选 Flash/分区——`rev3-c5` 保持 `FlashSize=32M + app5M_fat24M_32MB`；`rev3`（C6）与 `legacy` 改为 `FlashSize=16M + app3M_fat9M_16MB`（app0/app1 各 3MB + 9.9MB FAT，含 OTA；NVS 仍 0x5000 = 20KB）。
  - `tools/build_identity.py`：新增 `FLASH_BYTES_BY_VARIANT` / `PARTITION_BY_VARIANT`，`record` 时校验 FQBN 的 `FlashSize` / `PartitionScheme` 与变体一致；merged.bin 尺寸不再写死 32MB（rev3/legacy=16MB、rev3-c5=32MB）。
  - `tools/flash_auto.ps1`（包内同份）：C6 选项 `firmware\rev3`（16MB Flash）；ETH-M 选项改回 `firmware\rev3-c5`（32MB，rev3-c5 同样支持 ETH-M；`-Variant eth` 与 `--variant eth` 都指向 rev3-c5）；刷前提示镜像尺寸与变体不符（例如误用旧的 32MB C6 镜像/刷错目录）。
  - `tools/flash.py`：`--variant eth` → rev3-c5；交互菜单改为 1=C5（rev3-c5, 32MB）/ 2=C6（rev3, 16MB）/ 3=ETH-M（rev3-c5, 32MB）/ 4=legacy。
  - `build/make_v2_pkg.ps1`：打包时断言 `firmware\rev3-c5\merged.bin` 为 32MB、`firmware\rev3\merged.bin` 为 16MB；`$note`（适用硬件、固件特性、一键刷机选项/命令）同步更新，并新增【2026-12-27 更新（C6 无线板固件改为 16MB Flash）】段。
  - `P4-CAN-Universal-v3.29.3/编译配置/编译参数.txt` 顶部加注：该文件是上游 C6v3 旧参考（32MB），本工程现行参数以 `build.ps1` 为准（C6 16MB / rev3-c5 32MB）。
- **构建**（同源 `5ba38c05900a…`，均通过 build_identity 校验；日志 `build/_c6_16mb_build_c5.log`、`build/_c6_16mb_build_c6.log`）：
  - C5 `B20261227_104205_834_5ba38c05900a-rev3-c5`：app 1,638,576 B，app SHA-256 `1af734bdcf8b9fa02f0ef5a3aae1a5112543f97f0109781bc6f56c0a8d50e53c`，
    merged 33,554,432 B（32MB）SHA-256 `4f91f6cf5cb53dd34d3a70edb4ef93728ff1052259a4e4578f084b9e6d1e2406`，
    elf SHA-256 `bc220896fbf6007ca6808fe0accf871fa69e8e3b0d78c99d7dec8c3869cb8f67`。
  - C6 `B20261227_104223_303_5ba38c05900a-rev3`：app 1,638,464 B，app SHA-256 `32974179f3c2d4170b8fb7b7e8dd8ac670d258a9188ee64ec44613a7ad27d24c`，
    merged 16,777,216 B（16MB）SHA-256 `41138a919d7f22b8280bf781476a9d94a1a0359d3c7f817b4ba0c8524e629071`，
    elf SHA-256 `6b3322de1c513fa7366318e408e78839fa6a42ffda9f8d33dc682b9727bc5bb6`。
  - **镜像核对**（`build/_check_c6_16mb_bins.py`）：C6 merged=16,777,216 B，bootloader/app 头 flash-size 档=4（16MB），分区表 nvs 0x5000 / app0 0x10000+0x300000 / app1 0x310000+0x300000 / ffat 0x610000+0x9E0000 / coredump 0xFF0000；C5 变体仍 32MB（档=5，app0/app1 各 0x480000）；两份 merged 内 0x10000 处 app 与 app.bin 完全一致；app 内均含 `/api/lab/fsd/*` 与 `fsdVisual`。
- **未验证**：2026-12-27 已由用户在 C6 16MB 实板（COM3）用修复版「一键刷机」选 2 刷写成功（见第三十一节；首次写 flash 掉线，重插一次 USB 后继续写完）；C6 实板首次刷后请确认串口 `[BOARD] hosted probe OK: target=esp32c6 -> WIFI-C6`、`/api/system/board` 为 `WIFI-C6`、`/api/system/build` 构建号为 `B20261227_104223_303_5ba38c05900a-rev3`。
- **完整包**：`release/P4-3CAN-ETH-WIFI-V2.0/` 与 `release/P4-3CAN-ETH-WIFI-V2.0.zip`（18,367,233 B，sha256 `411b6870e31482fd9e4458834046b1c22a047670d565a8693ee6cca939254b9f`）；包内 `firmware/rev3/merged.bin` 16,777,216 B（16MB，C6）、`firmware/rev3-c5/merged.bin` 33,554,432 B（32MB，C5/ETH-M）、Android APK 112,857 B、`tools/flash_auto.ps1`/`flash.py` 与工程同份、`测试说明.txt`（已加【2026-12-27 更新（C6 无线板固件改为 16MB Flash）】段）、`双引擎-上游基线流程说明.md`（含第三十八节）、`SHA256SUMS.txt` 20/20 一致。

---

## 三十一、2026-12-27 追加：一键刷机修复「检测后立即写 flash 报串口忙/不存在」（C6 16MB 板实测反馈）

- **现象**（用户 C6 16MB 板，COM3）：`已识别到 ESP32-P4：串口 COM3`、读到 `ESP32-P4 (revision v3.2)`、`Detected flash size: 16MB` 均正常，
  随后 `esptool write-flash 0x0 ...\firmware\rev3\merged.bin` 立即失败：
  `Could not open COM3, the port is busy or doesn't exist (FileNotFoundError(2, 系统找不到指定的文件))` → 921600 失败后退 460800，
  脚本又立刻跑 flash-id 探测也失败，报「板子已不在线」。
- **原因**：检测阶段用的 `esptool flash-id` 结束时默认 `--after hard_reset`，ESP32-P4 原生 USB 串口（USB-Serial-JTAG）在芯片复位后会短暂断开并重新枚举；
  脚本紧接着打开同一串口写 flash，正好撞上「端口还没回来/句柄还没释放」，所以报 `busy or doesn't exist`。
  旧逻辑在 921600 失败后立刻重跑 `flash-id`（又会复位一次），于是 460800 重试也一并不成立。
- **修复**（`tools/flash_auto.ps1`，包内同份；UTF-8 BOM + CRLF）：
  - 写 flash 前先轮询等目标串口重新出现（最多 15 s，每 300 ms 查一次），再停 500 ms 让端口稳定；若 3 s 内还没自动回来，打印提示「请现在重新插拔一次 USB 线（脚本会继续等待并自动重试，不用关窗口）」；
  - 同一波特率失败自动重试：921600 最多 3 次、460800 最多 2 次，每次间隔 1.5 s；
  - 删除「921600 失败后立即重跑 flash-id」的分支（不再二次复位）；
  - 失败提示改为排查顺序：① 没有其他程序占用串口（串口监视器 / Arduino IDE / 终端）② 重新插拔 USB ③ 换 USB 口/数据线 ④ 按住 BOOT 再点 RESET 后重试；
  - 顺便修正刷机前提示语：ETH-M 有线板 → `firmware\rev3-c5`（32MB），C6 无线板 → `firmware\rev3`（16MB）。
- **验证**：PowerShell 解析通过；无串口环境下 `-DetectOnly` 与新逻辑路径正常走到「没找到串口」；镜像大小告警逻辑（c6 给 32MB 镜像会告警、16MB 不告警）已实测。
  **2026-12-27 用户 C6 16MB 实板（COM3）刷写成功**：第一次写 flash 时板子掉线（USB 掉驱动），在脚本等待重试（bat 窗口保持打开）期间重新插拔一次 USB 后自动继续写成功并重启；据此又加了一条提示：等待 3 s 串口还没自动回来时打印「请现在重新插拔一次 USB 线（脚本会继续等待并自动重试，不用关窗口）」。
  本机无 ESP32 串口设备，整段刷写未在本机复现（由用户实板复测）。
- **打包**：本次仅 `tools\flash_auto.ps1` 与文档有变化，固件二进制（C5 `B20261227_104205_834_5ba38c05900a-rev3-c5` / C6 `B20261227_104223_303_5ba38c05900a-rev3`）与第三十节完全相同；
  重新打包后的 `release/P4-3CAN-ETH-WIFI-V2.0/` 与 `.zip` 数值已回填到第三十节「完整包」一行（覆盖旧 zip）。
- **用户下一步**：把新包解压到新目录（或只把包内 `tools\flash_auto.ps1` 覆盖到 `D:\261227-P4-3CAN-ETH-WIFI-V2.0\tools\`），
  插好 C6 板后双击「一键刷机.bat」选 `2`（C6 无线板）；刷写期间不要打开串口监视器占用 COM 口。

---

## 三十二、2026-12-27 追加：离车泊入免插安全带（seatHold：0x30A 25 ms 连续续发 + 0x3C2 mux0 100 ms 补发，默认开）

- **要求**：用户反馈「离车泊入必须把安全带插在背后，不然开门那一瞬间就挂 P 档」；选择「直接改固件试」，要求不插安全带也能离车泊入。
- **诊断**（实测 `capture\door_open_20261218_2347.csv`）：原车 0x30A 约 20 Hz、高半字节计数器每帧 +1、校验 `d[7]=(0x0D+sum(d[0..6]))&0xFF`；0x3C2 mux0（BODY/CHASSIS）开门后 byte6 = 0x5A、byte0 bit4 0→1，我方只把 byte6 低 4 位改 0x0A。旧固件只有「收到原车帧才 1:1 回发一帧」这一条路径；安全带插背后时原车帧本身带扣=1，不插时全靠改写——开门那一瞬间原车 0x30A / 0x3C2 的节奏供不上或回发未被采信，就挂 P。
- **改动**：
  - `away_park_simulation_pure.h`：新增常量 `AWAY_PARK_SEAT_HOLD_30A_MS_PURE = 25u` 与纯函数 `awayParkSimulationEncode30aPure(d, n, m, counter)`（m&2 → byte0 低 3 位 = 1；m&1 → bits3-4 = 8；计数器写高半字节：dlc8 → d[6]、dlc4 → d[2]；重算 d[7] / d[3] 校验）。
  - `vehicle_logic.h`：
    - 新增 `awayParkSeatHold`（NVS `features/apSeatHold`，**默认 true**）；
    - `awayParkSimulationSend30a` 忽略 adv、改用自己的 +1 计数器序列（`awayParkSimulationNext30aCounter` / `awayParkSimulationRemember30a`，与周期补发共用同一条序列）；
    - 新增 `awayParkSimulationHold30aOnce(now)`（用上一帧改写结果续写计数器 +1 再发）与 `awayParkSimulationEmit30a(...)`（`hold && !ok` 只记 Tx、不计 `awayParkSimFailStreak`，避免 40 Hz 下误触原因码 7 自动复位）；
    - 新增 `awayParkSimulationSeatHoldService(now)`（`awayParkSimulationResendTick` 里 `awayParkSimulationRetryService(now)` 之后）：注入期 0x30A 每 25 ms 补发一帧；0x3C2 mux0 每 100 ms 用 3 s 内新鲜的原车 mux0 模板对允许总线（BODY/CHASSIS，`awayParkSimulationTxBusAllowed`）补发；0x3C2 byte0 bit4（`VCLEFT_driverPresent`）未改；
    - 保留原有 1:1 回发路径。
  - `web_api.h`：`POST /api/away-park/config` 新增 `seatHold=0|1`（非法 400 `invalid seatHold`、保存失败 503 `seatHold save failed`）；`GET /api/away-park/stats` 新增 `seatHold` / `seatHold30aTx` / `seatHold3c2Tx`。
  - 测试更新：`tools/host_tests/test_away_park_pure.cpp` 的 `test30a()` 追加 Encode30aPure 与 25 ms 常量断言；`tools/host_tests/runtime_harness.cpp` 的 `test3c2Loop` / `testSafetyFrameTestMode` 不周期灌帧期望改为 seatHold 默认开下的新期望（0x3C2 补发 ≥1；`awayParkSeatHoldSet(false)` 后为 0）。
- **测试**：宿主测试全过 —— CAN guards 23/0、awaypark 纯逻辑 214/0、blackbox 122/0、vehicle-detect 45/0、fsd 46/0、runtime 913/0、replay 83+29+47/0、面板 28 状态、设置 9 项、引脚 26 项（日志 `build/_seathold_hosttests.log`）。
- **构建**（同源 `15e4ed9b2bab…`，日志 `build/_seathold_build_c5.log`、`build/_seathold_build_c6.log`）：
  - C5 `B20261227_115626_662_15e4ed9b2bab-rev3-c5`：app 1,639,984 B，app SHA-256 `b25ab6f9afbd7bfad7a0a80e7516d41381e5f34dbadd6f84bda2fe385e035f73`，
    merged 33,554,432 B（32MB）SHA-256 `667445829f3490f959305c3c35383471e31bdc428a4fa3fc8c85746495cc3ed0`，
    elf SHA-256 `f3c8110311847e8df0636b9199fe03ed5062624d5e9cfd311f5e2d69619fbfd2`。
  - C6 `B20261227_115758_507_15e4ed9b2bab-rev3`：app 1,639,872 B，app SHA-256 `07227bd04c368ec583e37cd273630d4c8ac5428e8c32cb43a4a4874a368d6e59`，
    merged 16,777,216 B（16MB）SHA-256 `a7b5a8fd5768628c8edfe7db73219bcee293d6c1f2c56626275e8ef1c5c13903`，
    elf SHA-256 `c0fb6532d5dd6b17cb39d2cff63531d752a4de30e3ff2a59e5f5e7d23705f51d`。
  - **产物核对**：两份 app.bin 都含 `apSeatHold` / `seatHold30aTx` / `seatHold3c2Tx` 字段串与构建戳 `15e4ed9b2bab`；两份 merged 的 0x10000 处 app 与 app.bin 逐字节一致；bootloader 头 flash 档 C5=5（32MB）、C6=4（16MB）。
- **未验证 / 风险**：实车未验证。需上车确认不插安全带做离车泊入、开门瞬间不再挂 P；若仍挂 P，看 `GET /api/away-park/stats` 的 `seatHold30aTx`（约 40/秒）与 `seatHold3c2Tx`（约 10/秒）是否增长，以及 `GET /api/system/stats` 的 CAN3 `TxAccepted` / `BusOffCount`。
- **一键开关**：`POST /api/away-park/config?seatHold=0` 关闭（回到只 1:1 回发的旧行为）/ `seatHold=1` 恢复（默认）；NVS `features/apSeatHold`。
- **完整包**：`release/P4-3CAN-ETH-WIFI-V2.0/` 与 `release/P4-3CAN-ETH-WIFI-V2.0.zip`（18,373,470 B，sha256 `c4d5a55921b5767b8b183edc1257287bd34809e06c2face18e48acacbb02adf7`）；包内 `firmware/rev3/merged.bin` 16,777,216 B（16MB，C6）、`firmware/rev3-c5/merged.bin` 33,554,432 B（32MB，C5/ETH-M）、Android APK 112,857 B、`tools/flash_auto.ps1`/`flash.py` 与工程同份、`测试说明.txt`（已加【2026-12-27 更新（离车泊入免插安全带 · 安全带保持 seatHold · 默认开）】段）、`双引擎-上游基线流程说明.md`（含第四十节）、`SHA256SUMS.txt` 全部一致。

---

## 三十三、2026-12-27 追加：三块板 CAN 出厂默认引脚统一为 2/20、3/21、4/22（无线板 C5/C6 跟随 ETH-M）

- **要求**：用户「请把默认引脚改为 2 20 3 21 4 22 重新打包固件」，并确认 C5 与 C6 两块无线板都改（ETH-M 出厂默认本来就是这组）。
- **改动**：
  - `can_gpio.h`：`p4CanGpioDefaultsPure()` 去掉按板型分叉，三块板统一返回车身 TX2/RX20、底盘 TX3/RX21、扩展(PARTY) TX4/RX22（即 `CAN_BODY_TX/RX` … 宏，本来就是 2/20、3/21、4/22）。原先 C6 默认 20/21、22/23、26/27，C5 默认 4/5、2/3、26/27。
  - `pin_config.h` 顶部板型注释同步；`tools/make_release.py` 里的板型文案同步。
  - 允许引脚范围不变（`p4CanGpioPinAllowedPure`）：Wi-Fi 板仍排除 SDIO 14–19 / 54、C6 另排除 BOOT 6、USB 24/25；新默认 6 个脚在 C5、C6 两块板上都是允许脚。
  - **只改出厂默认**：NVS `p4gpio/map` 里已保存过引脚映射的板子仍以 NVS 为准；整片刷 `merged.bin` 清 NVS 后生效，或在面板设置页 CAN 引脚卡片点「恢复默认引脚」（把 `GET /api/system/can-gpio` 的 `defaults` 存进 NVS）后重启。
- **测试**：宿主测试全过（`build/_pins_hosttests.log`）：CAN guards 23/0、awaypark 纯逻辑 214/0、blackbox 122/0、vehicle-detect 45/0、fsd 46/0、runtime 913/0、replay 83+29+47/0、面板 28 状态、设置 9 项、引脚 26 项（计数与上一版相同）。
- **构建**（同源 `a5f93fa1012a…`，日志 `build/_pins_build_c5.log`、`build/_pins_build_c6.log`）：
  - C5 `B20261227_134757_181_a5f93fa1012a-rev3-c5`：app 1,639,920 B，app SHA-256 `1a1ac6e16c9a635bd05fc05233e7dc97dd24d9d6f58a54fdc4e6b98d5e7598d5`，
    merged 33,554,432 B（32MB）SHA-256 `4f6fade0e8e4b4ebaac60621f6e25fae24d253f5c10b34c8f32c34a63836f97f`，
    elf SHA-256 `82b3d604e78c7d916eda943a2dc63044ccd6e92792861fa97f590244243aab58`。
  - C6 `B20261227_134947_304_a5f93fa1012a-rev3`：app 1,639,808 B，app SHA-256 `b06c76f0894e2750a2f44da1aa34ec0c472c48df4170f9083897ce1aca9cc50f`，
    merged 16,777,216 B（16MB）SHA-256 `fc0ccc77911707606aed5f5a82f264b3e3b8412594dcd9c3c6636f0814656919`，
    elf SHA-256 `1b6255113fba4eac7be32dc5d01b0847d7c942f9ab9eed08aa58a8c12c0361ea`。
- **未验证**：实车未验证；刷后 `GET /api/system/can-gpio` 的 `active` 应为 `tx [2,3,4] / rx [20,21,22]`（NVS 无旧映射时；有旧映射需整片刷清 NVS 或点「恢复默认引脚」）。
- **完整包**：`release/P4-3CAN-ETH-WIFI-V2.0/` 与 `release/P4-3CAN-ETH-WIFI-V2.0.zip`（18,374,803 B，sha256 `9fe6783cc8ea4489949efc80010c5ebf52c2f2cd5dcebd64c7a18b19e0c640dd`）；包内 `firmware/rev3/merged.bin` 16,777,216 B（16MB，C6）、`firmware/rev3-c5/merged.bin` 33,554,432 B（32MB，C5/ETH-M）、Android APK 112,857 B、`tools/flash_auto.ps1`/`flash.py` 与工程同份、`测试说明.txt`（默认引脚已统一为 2/20 3/21 4/22 并加【2026-12-27 更新（三块板 CAN 出厂默认引脚统一为 2/20 3/21 4/22）】段）、`双引擎-上游基线流程说明.md`（含第四十一节）、`SHA256SUMS.txt` 全部一致。

---

## 三十四、2026-12-27 追加：离车泊入回退 — seatHold 周期补发导致更差，默认改回关闭（恢复旧行为）

- **实车反馈**（用户）：刷了第三十二节的 seatHold（当时默认开）之后，离车泊入反而更差——不插安全带一下车就挂 P；就算把安全带插背后，下车也报提醒（方向盘报警）。
- **原因**：seatHold 在注入期周期补发 0x30A（每 25 ms）与 0x3C2 mux0（每 100 ms）。这与 2026-12-18 原作 README 的结论相反：「只在收到原车帧时改写回发一次，不周期灌帧（连续灌会被判重复帧，反而直接挂 P）」——`awayParkStockObserve3c2` 里保留着同一句注释。人一离座，原车 0x30A / 0x3C2 的占位、带扣位一变，改写帧就不再等原车、按 25 / 100 ms 高频重发，车机把重复帧判成故障 → 更早挂 P / 报提醒。
- **修复**：
  - `vehicle_logic.h`：`awayParkSeatHold` 静态默认值 `true` → `false`；`featureCfgLoad` 里 NVS `features/apSeatHold` 缺省也改 `false`（整片刷后即关闭）；
  - `awayParkSimulationSend30a`：`awayParkSeatHold` 关闭时计数器直接用「原车计数器 + 1」（与旧版逐字节一致），只有打开 seatHold 才走自己的连续 +1 序列（`awayParkSimulationNext30aCounter`）；
  - seatHold 代码 / 接口 / 统计字段保留：`POST /api/away-park/config?seatHold=1` 才启用周期补发，`?seatHold=0` 关闭并落盘；`GET /api/away-park/stats` 的 `seatHold` 现在默认 `false`、`seatHold30aTx` / `seatHold3c2Tx` 默认 0；
  - 测试：`tools/host_tests/runtime_harness.cpp` 的 `test3c2Loop` / `testSafetyFrameTestMode` 改为断言默认关（不周期灌帧），再断言打开后 0x3C2 补发 ≥1、关闭后停发。
- **测试**：宿主测试全过（`build/_seat_off_hosttests.log`）：CAN guards 23/0、awaypark 纯逻辑 214/0、blackbox 122/0、vehicle-detect 45/0、fsd 46/0、runtime 916/0、replay 83+29+47/0、面板 28 状态、设置 9 项、引脚 26 项。
- **构建**（同源 `01550d577dfd…`，日志 `build/_seatoff_build_c5.log`、`build/_seatoff_build_c6.log`）：
  - C5 `B20261227_135830_866_01550d577dfd-rev3-c5`：app 1,639,952 B，app SHA-256 `aba0ad826012c35e2acef4fdc0f7c2cc744f000ead37b19bd3402729a8641806`，
    merged 33,554,432 B（32MB）SHA-256 `0ec0a027a4ce960089e79b5769602d80bc9921bcd9652e86bafa6f9f18d58d42`，
    elf SHA-256 `49f4996fc062c7eefdf141a28b4f167335b216d4a9237fd63fcbf749da224649`。
  - C6 `B20261227_140019_327_01550d577dfd-rev3`：app 1,639,840 B，app SHA-256 `d78d14acc07477ba3202c51f83c5a4a39ac03d811c15e0cacfb3f8efa57f16ad`，
    merged 16,777,216 B（16MB）SHA-256 `57473fd61da82484a17944ce6d4eaf5c7ffa6be452832b60e9af59ee30cb8e17`，
    elf SHA-256 `4918b8c6f3c426bdf9a6b71b530c38fb76c1aa96ec8e04915a732bfd8d7e87f9`。
- **不重刷的验证办法**：在旧包固件上 `POST /api/away-park/config?seatHold=0`，效果与本次默认关相同（写 NVS `apSeatHold=false`）。
- **未验证 / 未解决**：实车未验证本次回退；「不插安全带离车泊入开门挂 P」仍未定位，需要实车数据：出错时的 `GET /api/away-park/stats`、`GET /api/system/stats`、`GET /api/system/can-gpio`、`GET /api/system/board` 以及门开时的抓包 CSV。
- **完整包**：`release/P4-3CAN-ETH-WIFI-V2.0/` 与 `release/P4-3CAN-ETH-WIFI-V2.0.zip`（18,376,929 B，sha256 `d2c088447accfb0e52ea10bc139f00f2d48a18e1d01bcee4cac5dd775a3ab958`）；包内 `firmware/rev3/merged.bin` 16,777,216 B（16MB，C6）、`firmware/rev3-c5/merged.bin` 33,554,432 B（32MB，C5/ETH-M）、Android APK 112,857 B、`tools/flash_auto.ps1`/`flash.py` 与工程同份、`测试说明.txt`（已加【2026-12-27 修复（离车泊入 seatHold 周期补发导致更差 → 默认改回关闭，行为回到旧版）】段）、`双引擎-上游基线流程说明.md`（含第四十二节）、`SHA256SUMS.txt` 全部一致。

---

## 三十五、2026-12-27 追加：只重编 C5 单变体包 + 一键刷机加刷前自检（构建号 / SHA-256）

- **要求**（用户）：「重新生成你目前认为最正确的固件包 只需要编译C5即可，然后做好一键刷入脚本」。
- **做法**：不改任何固件逻辑，按当前源码（`01550d577dfd…`，与第三十四节 seatHold 默认关回退版同源）只重编 `rev3-c5`，
  出 C5 单变体包（包内只有 `firmware/rev3-c5`，不含 C6 的 `firmware/rev3`）。
- **一键刷机脚本加固**（`tools/flash_auto.ps1`，UTF-8 BOM + CRLF；pwsh 7 与 Windows PowerShell 5.1 语法解析均 0 错误）：
  - 刷前读 `merged.bin` 的「镜像内嵌构建号」并打印，与包内 `build-info.json` 比对（不一致告警）；所选板型与构建号后缀不匹配也给警告；
  - 按包内 `SHA256SUMS.txt` 校验所选镜像的 SHA-256，不匹配直接中止刷写（退出码 1）；
  - 菜单选 2（C6）在 C5 单变体包里改为提示并重新输入（不再直接退出）；删掉重复打印两遍的镜像大小检查块；
  - 刷前 / 刷完都打印构建号（刷完提示网页设置页 / `GET /api/system/build` 的 buildId 应对得上）。
- **一键刷机.bat**：`where pwsh` 命中就用 PowerShell 7，否则回落 Windows PowerShell 5.1；退出码非 0 打印 `[FAILED] exit code N`。
- **构建**（只编 C5，日志 `build/_c5only_build.log`）：
  - C5 `B20261227_145019_166_01550d577dfd-rev3-c5`：app 1,639,952 B，app SHA-256 `39806c1ed4c7cf4d3ced9064892ffecab36e7e02036673079fe7572c5d3fae84`，
    merged 33,554,432 B（32MB）SHA-256 `2256aa8918533d35ed9eb5c5a9adf462fac6709bdbf8cf1f48becb045776619e`，
    elf SHA-256 `55323c523b30840b049c1bfed8f88bda10cec16aa7667a9765ee6cf033d3a193`。
- **测试**：全量宿主测试重跑通过（`build/_c5only_hosttests.log`），计数与第三十四节一致：
  runtime 916/0、awaypark 纯逻辑 214/0、CAN guards 23/0、blackbox 122/0、vehicle-detect 45/0、fsd 46/0、
  replay 83+29+47/0、面板 28 状态、设置 9 项、引脚 26 项。
- **脚本实跑**：打包后 `release/.../tools/flash_auto.ps1 -Variant c5 -DetectOnly` → 打印「镜像内嵌构建号 B20261227_145019_166_01550d577dfd-rev3-c5」+
  「固件 SHA-256 校验通过」；COM7（CH343 / ESP32-P4 rev v3.2 / 32MB Flash）识别成功；C5 单包里菜单选 2 → 提示后重新输入 1 → 正常继续
  （pwsh 7 与 Windows PowerShell 5.1 都验过）；只检测，未写 flash。
- **未验证**：实车未刷；「整片刷后 3 秒倒计时一到就出『大方向盘 + 请干预』」根因仍未定位——本包固件逻辑与第三十四节回退包等价
  （源码哈希相同），换包本身不改变行为，仍需实车数据：`GET /api/away-park/stats`、`GET /api/system/stats`、
  `GET /api/system/can-gpio`、`GET /api/system/build` 与门开时的抓包 CSV。
- **C5 单包**：`release/P4-3CAN-ETH-WIFI-V2.0/` 与 `release/P4-3CAN-ETH-WIFI-V2.0.zip`（16,376,272 B，sha256 `d14c31f2c1c2d07a0d2fcb6bca6a7716dbafca6219443e529809d06063fcd5cd`）；
  包内 `firmware/rev3-c5/merged.bin` 33,554,432 B（32MB，包内无 `firmware/rev3`）、Android APK 112,857 B、
  `tools/flash_auto.ps1`/`flash.py` 与工程同份、`测试说明.txt`（已加【2026-12-27 追加（只重编 C5 单变体 · 一键刷机加刷前自检：构建号 + SHA-256）】段）、
  `双引擎-上游基线流程说明.md`（含第四十三节）、`SHA256SUMS.txt` 全部一致。

---

## 三十六、2026-12-27 追加：默认值调整 — Wi-Fi 热点常开（自动关=0）、蓝牙开、增强辅助开、离车泊入开、方向盘确认键开=上滑

- **要求**（用户）：「NVS配置帮我把WIFI 默认一直开（设0），蓝牙默认打开，增强辅助默认打开，离车泊入默认打开，按键确认默认打开用上滑。」
- **实现**（改为固件出厂默认值，整片刷清 NVS 后即生效；之后在面板手动改过会写 NVS，以 NVS 为准）：
  - `web_api.h`：`WIFI_AUTO_OFF_DEFAULT_MIN` 10 → **0**（默认一直开、不自动关热点）；
  - `s3xy_ble.h`：`s3xyBluetoothEnabled` 静态默认 `false` → **true**；`s3xyAutoLoadConfig()` 里 `bluetoothEnabled` 默认 `false` → **true**（`getBool("bt", true)`）；
  - `vehicle_logic.h`：`awayParkEnabled` / `awayParkSimulationEnabled` 静态默认 `false` → **true**（离车泊入默认开、授权常开）；
    `awayParkSwcEnabled` 默认 `false` → **true**、`awayParkSwcSource` 默认左键 → **上滑**（`AWAY_PARK_SWC_SCROLL_UP_PURE` = 3）；
  - 增强辅助：本来源码就是默认开（`bannedCar = activeProfileBannedCarSupported()`，Model Y Legacy 等非 YL 车型为 true；`tlsscRestoreEnabled` 静态默认 true；`eapNrEnabled` 首次升级默认开）——**本次未改代码**；
  - `dashboard_source.html`：Wi-Fi「上电后自动关热点」提示改「默认 0（不自动关）」、输入框默认值 0、JS 兜底 0；「蓝牙功能」提示「默认关」→「默认开」。
- **刻意未动**：`awayParkSeatHold` 仍默认关（第三十四节实车回退）；离车泊入其它流程逻辑、引脚默认、FSD LAB 默认未动。
- **测试**：全量宿主测试全过（`build/_defaults_hosttests.log`），计数同第三十五节：runtime 916/0、awaypark 214/0、guards 23/0、blackbox 122/0、
  vehicle-detect 45/0、fsd 46/0、replay 83+29+47/0、面板 28 状态、设置 9 项、引脚 26 项。
- **构建**（只编 C5，日志 `build/_defaults_build_c5.log`）：C5 `B20261227_150235_200_d3f216a0e4b5-rev3-c5`：app 1,639,808 B，SHA-256 `641076045ffe1eee5ad89a27b8b07184a8905bf87a04ee1daf6cfa9d31b8c136`；
  merged 33,554,432 B（32MB）SHA-256 `a3a6f82b7408acd6bf32bf043371fe2ac0e0a2b72c2ad76a67d3a74df1a52e20`；elf SHA-256 `0db78251cd2167d1fc7fca7170e42baa3e346fbd167ad2a0f0afcf78ad07cf8c`；源码哈希 `d3f216a0e4b5…`。
- **已直接刷入**（用户插板，`release/.../tools/flash_auto.ps1 -Variant c5 -Port COM7`，日志 `build/_defaults_flash.log`）：COM7（CH343 / ESP32-P4 rev v3.2 / 32MB Flash），921600 波特率，
  Wrote 33,554,432 bytes in 133.4 s → `Hash of data verified.` → 复位重启；NVS 已清空 → 首启为选车型页面（Model Y Legacy），选完自动重启后默认值生效。
- **核对口径**（选完车型重启后）：`GET /api/wifi/status` 的 `autoOffMin=0`；`GET /api/s3xy/stats` 的 `bluetoothEnabled=true`；
  `GET /api/features/status` 的 `banned=true`、`tlsscRestore=true`、`s3xy=true`；`GET /api/away-park/stats` 的 `enabled=true`、`swcEnabled=true`、`swcSource=3`、`seatHold=false`。
- **未验证**：实车未验证；「整片刷后 3 秒倒计时一到出『大方向盘 + 请干预』」仍未定位（本次未改逻辑）。
- **C5 单包**：`release/P4-3CAN-ETH-WIFI-V2.0/` 与 `release/P4-3CAN-ETH-WIFI-V2.0.zip`（16,377,876 B，sha256 `05f126732ae7225ebb2a2549d7010d9a6a31360425501cd2ec991081fc7db58c`）；
  包内 `firmware/rev3-c5/merged.bin` 33,554,432 B（32MB，包内无 `firmware/rev3`）、`测试说明.txt` 已加【2026-12-27 追加（默认值调整 …）】段、
  `双引擎-上游基线流程说明.md` 含第四十四节、`SHA256SUMS.txt` 全部一致。

---

## 三十七、2026-12-27 追加：默认车型改为 Model Y Legacy（老款 Y）并自动写入 NVS — 整片刷后不再停选车型页

- **要求**（用户）：「车型默认model Y老款 写入NVS 重新刷一遍」。
- **做法**（为什么不是 NVS 分区镜像）：整片刷（`merged.bin` 写到 0x0）会清空 NVS，原固件在 `!vehicleProfileValid(storedProfile)` 且
  `!universalInitialized` 时会 `nvs_flash_erase()` 然后置 `vehicleProfileSetupMode = true`，停在网页选车型页；本机没有
  `esp-idf-nvs-partition-gen`（`pip show` NOT FOUND），不能离线生成 NVS 分区镜像，所以改成**固件首启自己把默认车型写进 NVS 并正常启动**。
- **改动**：
  - `P4-CAN-Universal-v3.29.3.ino` 启动段（原 `vehicleProfileSetupMode = true;` 那一支）：NVS 里没有有效车型、且 NVS 读取本身没报错
    （`!vehicleProfileNvsError`）时，先 `vehicleProfileSave(VEHICLE_MODEL_Y_LEGACY, VEHICLE_TOPOLOGY_TRIPLE_STANDARD, TURN_SIGNAL_STALK)`
    再 `vehicleProfileLoadFromNvs()` 回读，成功就**不再进入选车型模式**、按默认车型正常启动；只有写 NVS / 回读失败才回落到原来的
    `vehicleProfileSetupMode = true`（SAFE SETUP MODE）。
  - 写入 `v3profile` 命名空间 5 个键：`profile`=3（Model Y Legacy）、`topology`=2（`VEHICLE_TOPOLOGY_TRIPLE_STANDARD`，三路标准拓扑）、
    `turn`=1（`TURN_SIGNAL_STALK` 拨杆）、`univInit`=1、`migNotice`=1（读后被固件置 0）。
  - Model Y Legacy 的 `tlsscRestoreSupported=true` → `bannedCarSupported=true`，所以第三十六节的「增强辅助默认开」在这个默认车型下成立。
  - `dashboard_source.html`：车辆配置说明改为「换车型会自动存盘并重启。首次开机 / 重置后默认就是 Model Y Legacy（老款 Y，自动写进配置）；
    配置读取出错时才会跳选车页。」；重置设备提示改为「配置已清除，设备正在重启，默认车型 Model Y Legacy 会自动写回。」。
- **副作用（已接受）**：出厂重置（清 NVS）后也会自动回 Model Y Legacy；仍可在面板「设置 → 车辆配置 → 更改车型」修改，改完重启生效。
- **刻意未动**：车型判定/拓扑/TLSSC 逻辑、`vehicleProfile*` 函数、上一轮 5 项默认值（Wi-Fi 自动关=0 一直开、蓝牙开、增强辅助开、离车泊入开、
  方向盘确认键开=上滑、`seatHold` 关）全部保持。
- **测试**：全量宿主测试全过（`build/_mydef_hosttests.log`），计数同上一版：runtime 916/0、awaypark 214/0、guards 23/0、blackbox 122/0、
  vehicle-detect 45/0、fsd 46/0、replay 83+29+47/0、面板 28 状态、设置 9 项、引脚 26 项。
- **构建**（只编 C5，日志 `build/_mydef_build_c5.log`）：C5 `B20261227_151628_358_8fd6fe0ad8c4-rev3-c5`：app 1,639,952 B，SHA-256 `396b95ae8f1d0cd5c2b1e5727a7a0851d29948336c5b7502bf95165d264d8986`；
  merged 33,554,432 B（32MB）SHA-256 `67657a5b943386386c4a4a2cba6d8e0e2290a493e8feb67c432bb67f1ebbb262`；elf SHA-256 `e5b2ff7e7e78dd5c0cce6ef7fe5af94d1bd38629334c1ff4136ad4e689dad5ce`；源码哈希 `8fd6fe0ad8c4…`。
- **已直接整片刷入**（用户插板，`release/.../tools/flash_auto.ps1 -Variant c5 -Port COM7`，日志 `build/_mydef_flash.log`）：COM7（CH343 / ESP32-P4 rev v3.2 / 32MB Flash），
  打印「镜像内嵌构建号: B20261227_151628_358_8fd6fe0ad8c4-rev3-c5」「固件 SHA-256 校验通过: 67657a5b…」，
  Wrote 33,554,432 bytes (1009132 compressed) at 0x00000000 in 133.3 seconds → `Hash of data verified.` → `[完成] 固件写入成功并已重启。`。
- **NVS 回读实证**（刷后用 `esptool read_flash 0x9000 0x5000` 读板子 NVS，产物 `build/_mydef_nvs.bin`）：`v3profile` 命名空间下有
  `profile=3`、`topology=2`、`turn=1`、`univInit=1`（`migNotice` 首写 1、读后置 0）。整片刷已清空 NVS，这些值只可能来自固件首启写入，
  说明默认车型已写进 NVS 且板子按 Model Y Legacy 启动（不再停选车型页）。
- **注意**：本构建 `P4CAN_SERIAL_DIAGNOSTICS=0`（USB CDC 专用于 logger 协议，`serial_diag.h` 把 `P4CAN_SERIAL_*` 定义为空操作），
  所以 `.ino` 里那句 `P4CAN_SERIAL_PRINTLN("Default vehicle profile -> Model Y Legacy (written to NVS)")` 在出厂构建里不会输出到串口；
  核对请用 NVS 回读，或看 `GET /api/profile/status` 的 `profileName` 为 `Model Y Legacy`（不用先在网页选车型）。
- **未验证**：实车未验证；「整片刷后 3 秒倒计时一到出『大方向盘 + 请干预』」仍未定位（本次未改逻辑）。
- **C5 单包**（已含本次改动与更正后的核对口径）：`release/P4-3CAN-ETH-WIFI-V2.0/` 与 `release/P4-3CAN-ETH-WIFI-V2.0.zip`
  （16,381,045 B，sha256 `426379edbea466b1eb38c9d4715d4247950a11a8330942bdf4811f7c8cdb9c06`）；包内 `firmware/rev3-c5/merged.bin` 33,554,432 B
  （32MB，包内无 `firmware/rev3`）、`测试说明.txt` 已加【2026-12-27 追加（默认车型 Model Y Legacy 自动写入 NVS）】段、
  `双引擎-上游基线流程说明.md` 含第四十五节、`SHA256SUMS.txt` 全部一致。刷机后只改了 `测试说明.txt` / 基线文档的核对口径文字，
  **固件二进制未变**（merged SHA-256 仍 `67657a5b…`）。

---

## 三十八、2026-12-29 追加：C6 16MB 无线板（rev3）用最新源码重编并整片刷入 COM9 — 包恢复为双变体完整包

- **要求**（用户）：「现在已经插上了 P4C6 16M FLASH 的 3can，请帮我用最新的包刷进去」。
- **背景**：第三十七节的包是 C5 单变体包（只含 `firmware/rev3-c5` 32MB），不含 C6 无线板要用的 `firmware/rev3`（16MB）；`build/local/rev3` 还停在
  2026-12-27 14:02 的旧源码（源码哈希 `01550d577dfd…`）。本轮**不改任何源码**，用当前源码（`8fd6fe0ad8c4…`，与 rev3-c5 同源）重编 rev3
  （`build.ps1 -SiliconRevision rev3 -HostedSlave c6`），再打**完整双变体包**（`make_v2_pkg.ps1`，不带 `-C5Only`），包内同时含
  `firmware/rev3-c5`（32MB，C5 无线板 / ETH-M 有线板）与 `firmware/rev3`（16MB，C6 无线板）。
- **构建**（日志 `build/_c6_build.log`）：C6 `B20261229_151714_013_8fd6fe0ad8c4-rev3`：app 1,639,936 B，SHA-256 `1b0076338e307a8f6aae997de0f30cdca1ea44f252477e89112da6354c967279`；
  merged 16,777,216 B（16MB）SHA-256 `f8ba005e8c2460de0c1643cca8ece8b8e0399de97fb1b0a82d4d5aba9e148bc9`；elf SHA-256 `006b1df6477a899eaa94673924d92785acded295ed107dbedeb798f315fcc8e4`；
  FQBN FlashSize=16M + app3M_fat9M_16MB；源码哈希 `8fd6fe0ad8c4…`（与 rev3-c5 同源 → 第三十六/三十七节的默认值与默认车型 Model Y Legacy 同样在这个构建里）。
  C5 `rev3-c5` 仍是 `B20261227_151628_358_8fd6fe0ad8c4-rev3-c5`（app 1,639,952 B，SHA-256 `396b95ae…`，未重编）。
- **刷入**（`release/.../tools/flash_auto.ps1 -Variant c6 -Port COM9`，日志 `build/_c6_flash.log`）：
  - 板子枚举为 COM9（USB VID:PID=303A:0012，原生 USB 口）；`esptool --chip esp32p4 -p COM9 flash_id` 实测：ESP32-P4 rev v3.2、16MB Flash、MAC 80:f1:b2:d6:4f:d8；
  - 首次尝试失败（`检测到串口: （无）`，板子 USB 掉线，用户重插后 COM9 恢复）；重试时前两次 `write-flash` 因复位后 USB 重新枚举报 `Could not open COM9`，
    脚本自动重试第 3 次成功：`Wrote 16,777,216 bytes (992745 compressed) at 0x00000000 in 48.3 seconds` → `Hash of data verified.` → `[完成] 固件写入成功并已重启。`；
  - 刷完板子 USB 口不再枚举（COM9 消失，该板走原生 USB-OTG 口），所以这次不能像第三十七节那样 `read_flash` 回读 NVS；默认车型 Model Y Legacy 与默认值
    由同一份源码编出，推断一致生效，接口核对请看 `/api/profile/status` 与 `/api/system/board`（应 `board=WIFI-C6`）。
- **测试**：本轮未改源码，沿用 2026-12-27 的宿主测试结果（`build/_mydef_hosttests.log`，全过）。
- **未验证**：C6 板未做接口 / NVS 回读核对（本机连不上热点，扫描到的 `JIANG-P4-3can` 无法确认就是这块板）；实车未验证；
  「整片刷后 3 秒倒计时一到出『大方向盘 + 请干预』」仍未定位（本次未改逻辑）。
- **完整双变体包（最终）**：`release/P4-3CAN-ETH-WIFI-V2.0/` 与 `release/P4-3CAN-ETH-WIFI-V2.0.zip`
  （18,387,221 B，sha256 `76420f0d9e059dde394ab6ed48917568fcd947416c031b8f2792d5587b3923e5`）；含 `firmware/rev3-c5`（32MB）与 `firmware/rev3`（16MB）两套固件、
  `测试说明.txt` 已加【2026-12-29 追加（C6 16MB 无线板 rev3 用最新源码重编并整片刷入 COM9）】段、`双引擎-上游基线流程说明.md` 含第四十六节、
  `SHA256SUMS.txt` 全部一致。刷机后只改了 `测试说明.txt` / 基线文档，**固件二进制未变**（rev3 merged SHA-256 仍 `f8ba005e…`，rev3-c5 merged 仍 `67657a5b…`）。

---

## 三十九、2026-12-30 追加：CAN 常供电休眠/唤醒管理 — 车辆电源状态机 + 统一发送权限（编译通过；已按用户指示刷入 COM7 C5 板，未实车）

- **要求**（用户任务书）：优化 CAN 常供电模式下的休眠与唤醒管理机制，解决 ①P 挡车机意外重启 ②休眠后再上车重启 ③外接设备常供电锁车后频繁自唤醒；
  建立基于 0x2E1 的独立电源状态机，统一发送权限（可接收≠可发送、收到报文≠车辆唤醒、保持供电≠持续通信），进入休眠前清 TX 队列，
  离线测试 T01–T22 + 视频场景回归。
- **新增**：`vehicle_power_fsm_pure.h`（7 状态 UNKNOWN/INITIALIZING/ACTIVE/PREPARING_SLEEP/SLEEPING/WAKING/FAULT，
  0x2E1 mux1 解码 `data[0]&0x07==1` / `data[1]&0x1F`，SLEEP={1,5,6,7}、AWAKE={2,3,4,8..16}、NEUTRAL={0,17}，
  连续 2 帧确认 + 20 ms 去重 + 8 s 窗口，仅 ACTIVE 允许发送，离开 ACTIVE 立即撤销）；
  `vehicle_power_gate.h`（原子发送许可 + 被拦截计数）；
  `vehicle_power_runtime.h`（0x2E1 观察、周期推进、非阻塞清三路 TX 队列、黑盒 `BB_CODE_POWER=12`、`/api/power/status` JSON）。
- **修改**：`p4_can.h`（`p4CanSendFrame` / `p4CanSendB` 在 `twai_transmit_v2` 前统一检查许可，被拦截返回 `ESP_ERR_INVALID_STATE`）；
  `eap_norestart.h`（删除冷启动抢跑 `eapNrEarlyColdBootPrime` 与 `eapNrBusSlept` 边沿，`eapNrTick/BootPrime/ReplayOnce/OnVehicleWake` 加许可检查，
  stats 加 `powerState/sendPermit`）；`can_runtime.h`（三路 0x2E1 喂状态机；supervisor 每拍 `vehiclePowerRuntimeTick`，
  `activeEntrySeq` 变化才触发首次 bootPrime / 之后 OnVehicleWake）；`web_api.h`（新增 `GET /api/power/status`）；
  `blackbox_pure.h`（`BB_CODE_POWER=12`）；`.ino`（启动 `vehiclePowerRuntimeInit(millis(), bootResetReason)`，删 setup 直接 `eapNrBootPrime()` 与 `eapNrEarlyColdBootPrime()` 调用）。
- **测试**：新增 `tools/host_tests/test_vehicle_power_fsm_pure.cpp`（T01–T22 + 视频场景回归 A/B/C，虚拟时间），接入 `run_host_tests.ps1`；
  `check_can_priority.py` 加 117 项结构守卫。全量宿主测试通过：9069 checks / 0 失败（新增 7387/0，runtime 916/0，CAN guards 117/0，
  awaypark 214/0，blackbox 122/0，vehicle-detect 45/0，fsd 46/0，replay 159/0，dashboard 28 状态，Settings 9，Pins 26）。
- **编译**（未刷板）：C5 `B20261230_100238_814_4c29cc1e6168-rev3-c5`（app 1,647,680 B，SHA-256 `7cc0a9f8…`，merged `dd5f67fb…`，
  Flash 34%，RAM 100,488 B / 30%）；C6 `B20261230_100418_100_4c29cc1e6168-rev3`（app 1,647,664 B，SHA-256 `08496a83…`，
  merged `b43a1071…`，Flash 52%，RAM 100,488 B / 30%）。源码哈希 `4c29cc1e6168…`。
- **诊断**：`GET /api/power/status`（state/sendPermit/lastReason/faultReason/status/counters/policy/boot/can）、
  `/api/eap-norestart/stats` 新增 `powerState/sendPermit`、黑盒 `BB_CODE_POWER`。
  当前构建 `P4CAN_SERIAL_DIAGNOSTICS=0`，`[PWR]` 串口打印为空操作，请以接口与黑盒回读为准。
- **未验证**：未刷板、未连实车、未做道路/功耗测试；0x2E1 字段口径来自工程 DBC `Model3CAN.dbc`（公共参考，未实车验证），
  若实车不发 mux1 或值不在值表内将停留 UNKNOWN/FAULT（禁止额外发送）；开机 0x331 补发需等 2 帧 AWAKE 确认，时机晚于旧冷启动抢跑，需实车确认；
  上午报告 P0-1（0x331 无 Bus-Off 熔断）未修；`release/` 未重打包（仍为 2026-12-29 双变体包）。
  详见 `docs/vehicle-power-state-machine-20261230.md`。
- **刷入记录（2026-12-30，按用户指示）**：用包内 `tools\flash_auto.ps1 -Variant c5 -Port COM7 -Firmware build\local\rev3-c5\P4-CAN-Universal-v3.29.3.ino.merged.bin`
  整片刷入 COM7（ESP32-P4 rev v3.2 / 32MB Flash / MAC `e8:f6:0a:eb:30:ae`），日志 `build/_power_flash.log`：
  `镜像内嵌构建号: B20261230_100238_814_4c29cc1e6168-rev3-c5` → `Wrote 33554432 bytes (1012175 compressed) at 0x00000000 in 133.7 seconds` →
  `Hash of data verified.` → `[完成] 固件写入成功并已重启。`；整片刷会清空 NVS（按既有逻辑首启自动写默认车型 Model Y Legacy，未回读 NVS）。
  刷后尝试访问 `192.168.77.1` / `192.168.4.1` 的 `/api/system/build` 超时（本机未连板子网络），未做接口核对；未实车验证。`release/` 包未重打（包内仍是 2026-12-29 旧固件）。
