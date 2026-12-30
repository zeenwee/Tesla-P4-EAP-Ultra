# 离车泊入 · 上游基线流程核对与双引擎对照（2026-12-19）

> 目的：把「上游原版（有问题）的流程」和「当前修复版流程」同时放进固件，页面/接口一键切换，
> 用来对比确认问题点到底出在哪一环。本文是上游基线流程的核对记录与切换/测试说明。

## 一、上游基线是哪一份

- 来源：公开仓库 `ldchenzee/P4CAN-AwayPark`（本地目录 `E:\tesla-fsd\P4CAN-AwayPark`，**只读对照，未修改**）。
- 基线版本：该仓库 **git HEAD `3c112ed`**（2026-12-15 脱敏提交；源码即原作者 2026-12-11 从主工程移除前的半成品）。
- 核对来源文件（均取自 `git show HEAD:...`）：
  - `01_独立模块/away_park_pure.h`、`01_独立模块/away_park_simulation_pure.h`
  - `02_宿主改动片段/vehicle_logic.h.md`、`can_runtime.h.md`、`web_api.h.md`、`dashboard_source.html.md`、`p4can_forward.h.md`
- 注意：本地该目录的**工作区**内容比 HEAD 新（早前留下的 B1 修复中间稿），不是本次说的「上游基线」；
  本次复刻一律以 HEAD 为准。

## 二、上游基线流程（核对结论）

### 2.1 状态机（只有 7 个相位，没有 B1 自动流程）

```
IDLE ──(页面/接口点「手动开始」且总开关已开、原车 0x293 新鲜、未 parked)──►
   ├─ 车辆已就绪(0x399 fresh & ready) ──► BEGIN ──(parked=1)──► DONE
   └─ 车辆未就绪                      ──► ARMED ──(30s 内 ready)──► BEGIN
                                              └─(30s 超时)──► FAULT(5)
BEGIN/PARKING 下：120s 超时 → FAULT(5)；原车 0x293 断流 > 2s → FAULT(6)；
                  发送成功过但 lastTx > 1.5s 无成功发送 → FAULT(7)
ABORTING：中止保持 1s → 回 IDLE（或 parked 时 DONE）
DONE / FAULT：停请求，但**没有自动回落**（只能关总开关或重启）
```

- 开始/中止帧：0x293（BODY/CAN-A 或 CHASSIS/CAN-B，按原车 0x293 来源总线回发）。
  开始写 `UI_autoParkRequest=12`（原车已给 1..4 方向则保留），中止写 7；帧内计数器+校验按原版 `awayParkApply293Pure` 重算。
- 重发：`awayParkResendTick` 在 BEGIN/PARKING 下只要距上次发送 ≥ 20ms，就拿最新缓存原车 0x293 再发一次开始码（不依赖新来帧）。
- 观察：
  - 0x399 固定按 bit24 ready / bit25 parked / bit26 waitBrake 解码（不可配）。
  - 0x24E 只读不改，合法判据 `byte0&3` + 尺寸 byte6/byte7 非 0 且 < 254。
  - 0x30A（CAN-A 帧，dlc 4/8）与 0x3A1（CAN-A 帧，dlc 8）在收到原车帧时立即改写回发一帧，前提是总开关已开且 sim 开关已开（=带入总开关）；
  - **0x3A1 只认旧校验种子 0xC0，且只处理 `d6&15==2` 的“在座页”**；原车切到离座页后不再回发。
  - **0x3C2 只缓存单份模板（不筛 mux、不看总线），没有任何回发调用**；
  - **0x102 / 0x2E1 车门帧完全没有处理**（不改写、不缓存模板）。
  - 总开关（`apEnabled`，同时写 `apSimMask`）：打开即打开写入闸门（与相位无关）；打开 2 分钟后在 IDLE/DONE/FAULT 下自动关闭；关闭时若处于 BEGIN/PARKING（或 FAULT 且发过帧）先补一次中止码 7，然后把缓存的 0x30A/0x3A1(A/B)/0x3C2 原样各补发两轮（原版带 `delay(2)`）。
- 接口：`GET /api/away-park/stats|config`、`POST /api/away-park/config?enabled=1|0`、`/begin`、`/abort`；没有 reset、没有逐步、没有安全帧测试、没有手动车位确认、没有方向盘确认键。

### 2.2 上游基线已知问题（README 7 条 + 代码核对补充）

| # | 问题 | 代码位置/原因 |
|---|---|---|
| 1 | 泊车完成后不还原原车帧、车机不落锁 | DONE 只停 0x293 请求；`awayParkSimulationRestoreStock()` 只在关闭总开关时调用 |
| 2 | 「开始泊车」可能只生效一次 | `awayParkBegin()` 不清 `awayParkLastTxMs`；第二轮 BEGIN 后 tick 发现 `now-lastTx > 1.5s` 直接 FAULT(7) |
| 3 | 0x3C2 座椅开关帧没有回发 | `awayParkSimulationSend3c2()` 写了但没有任何调用点；`awayParkSimulationResendTick()` 为空 |
| 4 | 中止/故障后相位不回 IDLE | FAULT 没有回落路径（ABORTING 有 1s 超时回落）；只能关总开关或重启 |
| 5 | 页面状态偶发不同步 | 页面轮询 stats 与实际相位各算各的（旧页面，无逐步/无标识） |
| 6 | 只在一种旧款车身平台验证过 | 0x30A 在 Party、0x3A1 种子 0xC0、0x3A1 只处理在座页、0x24E 车位；与 Model Y 新固件（0x3A1 种子 0x14、0x30A 在 PARTY、0x24E 全零）不符 |
| 7 | 没有失败恢复策略 | 无重试；发送失败只累加计数；无安全帧兜底 |
| 补 | 总开关一开就持续写入，不看相位 | 闸门 = `enabled && simulationEnabled`，IDLE/DONE/FAULT 也照写 |
| 补 | 0x30A 会往来源总线回发（可能 PARTY） | `awayParkSimulationSend30a(..., s.bus)` 无总线限制（本车实测往 PARTY 发会 bus-off） |
| 补 | 无 0x102/0x2E1 车门改写 | 下车开门打断泊车 |

## 三、固件里的双引擎实现

### 3.1 引擎选择

- 运行时变量：`awayParkEngine`（`AWAY_PARK_ENGINE_CURRENT=0` / `AWAY_PARK_ENGINE_UPSTREAM=1`），持久化到 NVS `features/apEngine`。
- 切换接口：`POST /api/away-park/config?engine=0|1`（必须单独提交；切换前先落盘、再停旧引擎并还原原车帧，切换后新引擎为未授权，需要重新打开总开关）。
- 页面：离车泊入独立页顶部「流程版本（可切换对比测试）」两个按钮（当前版（修复）/ 上游基线（原版）），点切换有确认弹窗。
- 启动加载：`featureCfgLoad()` 先读 `apEngine`，再按引擎把 `apEnabled` 恢复到对应引擎（`awayParkEnabled` 或 `apUpEnabled`）。
- 状态独立：上游引擎用独立一套 `apUp*` 变量（相位/请求/计时/0x293 计数/仿真模板/0x399 解码/0x24E/0x3C2），与当前版状态互不污染；
  所有 can_runtime 钩子（`awayParkTick` / `ObserveDas399` / `ObserveSlot24E` / `StockObserve3c2` / `SimulationObserveA/B/Door` / `Observe293CanA/B` / `SwcObserve` / `RetryService`）在函数入口按 `awayParkEngine` 分流。
- 当前版专属能力（安全帧测试、手动确认车位/方向盘键、逐步模式、`dasReadyBit` 改位号、重试表）在上游基线模式下接口返回 409、页面隐藏。
- 上游基线模式下 stats 返回 `engine:"upstream"`，字段名与当前版对齐（`phase`/`enabled`/`txOk`/`enableRemainMs` 等），页面走专用渲染分支。

### 3.2 上游基线代码位置（`P4-CAN-Universal-v3.29.3/vehicle_logic.h`）

- 状态区：搜索「双引擎：离车泊入流程版本」——`apUp*` 状态与入口前置声明；
- 实现区（runtime 末尾、`countryOverrideModeSnapshot` 之前）：搜索「上游基线引擎」——`apUpObserveDas399`、`apUpObserveSlot24E`、`apUpStockObserve3c2`、`apUpTransmit293`、`apUpSimulationSend30a/3a1A/3a1B`、`apUpRestoreStock`、`apUpEnabledApply`、`apUpBegin`、`apUpAbort`、`apUpReset`、`apUpObserve293CanA/B`、`apUpSimulationObserveA/B`、`apUpResendTick`、`apUpTick`、`awayParkEngineApply`；
- 上游基线沿用原版自己的常量（`APUP_*`：0x24E 新鲜 1000ms、0x293 新鲜 500ms、0x399 新鲜 800ms、重发 20ms、总开关自动关 120s 等；**不能沿用当前版放宽后的阈值**），0x3A1 校验种子在 `apUpChecksum3a1Pure` 固定 0xC0。

### 3.3 相对原版的刻意偏离（只有安全/环境适配，不改流程逻辑）

1. **不往 CAN3(PARTY) 发任何注入/还原帧**：本车实测往 PARTY 回发 0x30A/0x102 会把该路打 bus-off；上游原版没有此限制。被拦下的发送计入 `simulationBlocked`。
2. 还原的两轮连发去掉了原版 `delay(2)`（避免在 CAN/HTTP 任务里阻塞）。
3. 增加了仅用于切引擎/页面复位按钮的 `apUpReset()`（等价于原版“关总开关再开”的清相位动作，不写 NVS）。

## 四、怎么切换 / 怎么确认问题点

1. 打开离车泊入页 → 顶部「流程版本」点「上游基线（原版）」→ 确认切换 → 打开右上角总开关授权。
2. 可逐条复现的问题点：
   - **0x3C2 不回发**：下车抬臀后车机拿到 OFF → 挂 P；页面「安全帧」计数安全帧只有 0x30A/0x3A1（若种子匹配），无 3C2。
   - **0x102/0x2E1 不改写**：开门时车机直接看到开门状态。
   - **0x3A1 只认 0xC0**：本车实测种子 0x14 → 上游基线下 0x3A1 一帧都不回；安全帧计数 `simulationTx3a1=0`。
   - **0x30A 在 PARTY**：本车 0x30A 来自 PARTY，被安全适配拦下 → 页面显示拦截数 `simulationBlocked` 增长，0x30A 实际不回发。（原版在此车会往 PARTY 发，导致 bus-off。）
   - **第二轮开始直接失败**：第一次手动开始能发 0x293，车机泊入完成后（DONE）不还原；再点一次开始，tick 立即 FAULT(7)「发送中断」。
   - **FAULT 卡死**：故障后不会自动复位，页面停在 FAULT，只能关再开总开关或点复位。
   - **总开关 2 分钟自动关**：IDLE/DONE/FAULT 下到点自动关闭。
   - **车位只认 0x24E**：本车 0x24E 全零 → 页面「未选好」（当前版可用手动确认车位绕过，上游基线不能）。
3. 切回「当前版（修复）」：切换会自动停上游引擎并补发缓存原车帧；之后需要重新打开总开关授权。

## 五、验证

- 宿主测试（`tools/host_tests/runtime_harness.cpp` 新增 `testUpstreamBaselineEngine`，79 项断言）：
  覆盖引擎切换/参数拦截、上游总开关常开闸门、0x3C2 不回发、0x102/0x2E1 不改写、0x30A BODY 回发/PARTY 拦截、0x3A1 只认 0xC0、0x24E 全零时 slotOk=false、ARMED→BEGIN 与方向保留、20ms 重发、DONE 不还原、第二轮 FAULT(7)、FAULT 不回落、2 分钟自动关、关总开关两轮还原、切回当前版后当前版行为恢复。
- 全量宿主测试：见 `build/host-tests-final.log`；离线预览 `preview/ui-preview.html` 已包含切换按钮与上游 mock；页面截图 `build/shot_away_upstream_mobile.png`、`build/shot_away_mobile.png`。
- 实车验证（2026-12-19）：已刷入 rev3 `B20261219_130102_018_742a43fd552f-rev3`；本轮只做了 0x30A / party30a 的注入试验（见下节），离车泊入完整流程未实车验证。

## 六、0x30A / party30a 测试开关与实车实测（2026-12-19）

本车实车抓包（门开 / autopark_ready / p_to_d 三份）里 **0x30A 只在 CAN 3 / PARTY**（BODY/CHASSIS 都是 0 帧）；
固件默认的 `awayParkSimulationTxBusAllowed()` 禁止任何注入/还原帧往 PARTY 发，所以 0x30A 一直 `simulationTx30a=0`。

按「和上游基线一样：原车来一帧 0x30A 就回一帧、能回到来源总线」的要求加了测试开关 **`party30a`**（默认关，只对 0x30A 放行 PARTY，其它帧仍禁发；当前版 / 上游基线两套引擎都生效）：

- 接口：`POST /api/away-park/config?party30a=1|0`（上游基线模式下也可单独提交）；NVS `features/apParty30a`；stats 里带 `party30a`。
- 生效路径：`awayParkSimulationSend30a` / `awayParkSimulationSendRaw(0x30A)` / 清理还原计划里的 0x30A（`awayParkSimulationTxAllowed(id,bus)`）；上游引擎的 `apUpSimulationSend30a` 同步放行（不再计 `simulationBlocked`）。

**实车实测（2026-12-19 13:0x，当前版 + 安全帧测试模式，地板在车上）**

- 打开 `party30a` 前：安全帧测试注入正常（0x3A1 21 / 0x3C2 42 / 0x102 2 / 0x2E1 2，0x30A 0），CAN3 `TxAccepted=0 / BusOff=0 / BusErrors=0`。
- 打开 `party30a=1` 后约 1 秒：
  - 0x30A 确实按 1:1 回发出去了：`simulationTx30a=6`（CAN3 `TxAccepted=6`）；
  - 但**每发一帧就 bus-off 一次**：CAN3 `BusOffCount=6`、`BusErrors=141`、`TEC=128`、`State=2(bus-off)`、`Ready=false`，随后 `Recoveries=6` 自动恢复；
  - 总线抖动连带 `simulationTxFail` 从 0 涨到 73（重试 57 次失败）。
- 触发自动停止条件（BusOff 增量 ≥2）后立即关掉 `party30a=0 / safetyTest=0 / enabled=0`：
  - CAN3 回到 `State=1(running) / Ready=true / TEC=0 / REC=0`，`RecoveryFailures=0`；2 秒内 CAN3 仍收到 1506 帧（恢复后正常收帧）；
  - `simulationTx30a` 停在 6 不再增长。

**结论**：0x30A 的 1:1 回发路径本身能工作，但在这台车上往 CAN3/PARTY 回发 0x30A 会让该路几乎每帧 bus-off（6 帧 6 次，与历史 45 帧 44 次一致）。
因此 `party30a` 默认保持关闭；需要复测时可临时 `config?party30a=1` 打开、测完立刻关掉。

## 七、2026-12-19 晚修复：BEGIN/PARKING 阶段保持安全帧注入直到 parked（DONE）

**实车现象（用户两次对比测试）**
- ① 开门下车关门 → 20s 到点：自动泊入失败；车机屏幕出现大方向盘提示。
- ② 开门但人留在车内再关门 → 20s 到点：能开启自动泊入。
- 安全带都是手动插在背后（安全带信号不影响结论）。

**板端日志（第一轮下车场景）**：298.5s 自动进 WAIT_EXIT（开始注入）→ 316.5s 车门全关进 COUNTDOWN（20s）→ 336.5s 到点进 BEGIN，发出 `0x293`（`txOk=4`，`UI_autoParkRequest=12`）→ **250ms 内 `phase→idle`、`reason=12`（前置条件失效）**：板端走 `FailAndReset` → 停注入、补发中止码 7、还原 7 帧原车模板、关闭总开关授权。

**根因**：旧 `awayParkTick()` 在 BEGIN/PARKING 阶段还要求 `dasFresh / 0x102 新鲜 / 0x2E1 mux0 新鲜 / 车门全关 / waitBrake=0` 全部成立；下车后车机收到 0x293 请求会立刻进入“等待驾驶员确认”（0x399/0x39B bit26 `waitBrake` 置 1、屏幕显示大方向盘提示），板端就把这当成条件失效在 250ms 内把安全帧注入撤了（还原原车帧后车机马上看到驾驶员离座）。人留在车内时驾驶员真实存在，车机不需要进入该等待状态 → 同一套指令就能开启。

**修复（`vehicle_logic.h` `awayParkTick`）**：BEGIN/PARKING 阶段不再因 `waitBrake` / 车门帧 / ready 抖动取消注入：
- 收到 parked 且 0x399/0x39B 新鲜 → `DONE` → **这时才停注入并还原原车帧**（随后 8s 自动回 idle）；
- 只在硬失败时退出：120s 总超时(5)、原车 0x293 断流 >2s(6)、发送停滞 1.5s(7)、平台不支持；
- 注入闸门在 BEGIN/PARKING 保持打开，`0x102/0x2E1/0x3C2/0x3A1` 继续按原车帧改写回发（0x30A 仍受 PARTY 默认禁发限制）。

## 八、2026-12-19 深夜：下车后“请干预”根因（0x30A 占位位）与处理

**根因证据（板端抓包，下车前后各一段）**
- 下车前（snap 183–190s，WAIT_EXIT 期间）：0x30A raw = `09 00 01 00 00 00 xx xx` → byte0=0x09＝**座椅占位 1 + 安全带 1**；
- 下车后（snap 220–227s，PARKING 期间）：0x30A raw = `08 00 01 ...` → byte0=0x08＝**座椅占位 0 + 安全带 1**（安全带手动插背后，所以 bit3 仍为 1）；
- 0x3C2 mux0 byte6 低 4 位：0x0A（占位+带扣 ON）→ 0x06（占位 OFF）。0x3C2 我们已改写回 0x0A；**0x30A 位于 CAN3(PARTY)，固件没改写它**（本板往 PARTY 发每帧都 bus-off，无法回发）。
- 结论：车机从原车 0x30A 看到“座位没人”，20s 到点收到 0x293 开始请求后不会真正开始泊车：0x39B bit26 waitBrake=1、屏幕出现大方向盘+“请干预”；人留在车内时占位=1 所以正常。

**修复（2026-12-19 / B20261219_133933_612_e1c8b19ba239-rev3）**
1. 新增 `seat30aAlt` 开关（默认开，`POST /api/away-park/config?seat30aAlt=0|1`，NVS `features/apSeat30aAlt`，stats 上报）：
   原车 0x30A 来自 PARTY 且未开 `party30a` 时，把改写帧（byte0 低 3 位=1 占位、bit3-4=8 安全带、推进计数器、重算校验）
   **改从 BODY + CHASSIS 各回发一帧**（仅当前版引擎；上游基线保持原版拦 PARTY）。若车机网关把它转发给 DAS/座位判定，即可补上占位；
   网关不转发也无副作用（BODY/CHASSIS 发送有 ACK，实测零错误）。
2. `0x293` 节拍收敛：BEGIN/PARKING 由原车 0x293（2Hz）1:1 触发；`awayParkResendTick` 从 100ms 改为 **1s 兜底**；
   CHASSIS(B) 原车帧新鲜时只在 B 路回发（BODY 的 0x293 是网关转发副本，不再重复回）。
   ——此前保注入 51s 内发了 666 帧 0x293（~12Hz），把 CAN1 打出 2 次 bus-off；改后约 1–2 帧/秒。
3. 板端验证（2026-12-19 晚）：安全帧测试 8s 内 `simulationTxOk=104 / Fail=0`，CAN1/CAN2/CAN3 `BusOff=0`、`Tec=0`；
   当时驾驶座有占位（0x30A=0x09）所以未触发 0x30A 改写（`simulationTx30a=0`），改路效果需下车测试确认。

**硬件提示（PARTY 发不出去的疑点）**：本板 CAN3 每次发送都 32 次重传无 ACK → bus-off（接收正常），符合第三路 SN65HVD230 的 CTX→GPIO4 接触不良 / RS 未接 GND（standby 只收不发）/ 模块故障。若 `seat30aAlt` 试后无效果，请检查第三路收发器接线；修好后可用 `party30a=1` 直接回 PARTY。

## 九、2026-12-19 终极版：0x30A 直接经 PARTY 回发 + 0x30A/0x39B 观察日志（`seatlog`）

**上一轮（seat30aAlt 改路）实测结论**：板端抓包 seg6 显示下车后 CAN3 上 0x30A 绝大多数仍是 `08`（仅 1/10 采样出现 `09`），网关转发不可靠；0x39B byte3 一直是 `0x84`（waitBrake=1），“请干预”照旧。`simulationTx30a=1376` 说明改路帧确实从 BODY/CHASSIS 发出且零错误，但车机没有把它当成占位信号。

**按用户要求改为直接经 PARTY 发送**
- `party30a` 默认改为 **开**（`POST /api/away-park/config?party30a=0|1` 可关）：原车 0x30A 来自 PARTY 时，改写帧（byte0 低 3 位=1 占位 + bit3-4=8 带扣 + 推进计数器 + 重算校验）**1:1 直接回发到 PARTY**（当前版与上游基线两套引擎都走这条；像上游基线原版那样）。
- `seat30aAlt` 默认改为 **关**（不再走 BODY/CHASSIS 网关转发改路；保留开关仅作对比）。
- 注：本板之前往 PARTY 发过都会 bus-off（无 ACK）。如果接线/收发器已修好，直发即可生效；若下轮测试还是 bus-off，见上面硬件提示，需检查第三路收发器。

**新增观察日志 `GET /api/away-park/seatlog`（RAM 环 160 条，旧→新）**
- `kind`：`1`=0x30A RX（前 6 字节变化或 2s 心跳；看占位位 0x08/0x09 变化与保持）；`2`=0x30A TX 成功；`3`=0x30A TX 失败；`4`=DAS(0x399/0x39B) RX（前 6 字节变化或 2s 心跳，看 waitBrake/ready/parked 位变化）。
- `bus`：kind 1/2/3 为物理总线 `0=BODY 1=CHASSIS 2=PARTY`；kind 4 为来源 `1=0x399(Party/A) 2=0x39B(Body/A) 3=0x399(Chassis/B)`。
- 返回：`{"ok":true,"count":N,"entries":[{"ms":…,"k":…,"bus":…,"raw":"0900010000009047"},…]}`。
- 原有开门自动抓包（`/api/researchcapture/log.csv`）不变，仍包含 0x30A/0x399/0x39B 全帧；`seatlog` 额外把**我们发出的 0x30A TX** 也记下来，便于对照“占位是否保持/有没有回出去”。
- 板端验证（刷入 `B20261219_135435_108_d21bb37b24f1-rev3` 后）：`seatlog` 正常返回（idle 3s 内 18 条：kind1 10 条、kind4 8 条）；当时车上仍有人（0x30A RX=0x09），未触发 0x30A 改写；NVS 里 `seat30aAlt`/`party30a` 已通过接口改为 `0`/`1`。

## 十、2026-12-19 深夜排查：「现在开门就挂 P 档」回归（B20261219_135435 实测数据）

**用户反馈**：刷入上一版（`party30a` 默认开直发 PARTY）后，实车测试“开门就挂 P 档”，比上一版（能走到 20s 倒计时、车机弹“请干预”）更差。

**板端实测（刷机后 uptime 282–498s 共 7 轮流程）**

1. **7 轮都没走到 BEGIN**：`beginCount=0`、`session=30`、`resetCount=16`、`autoResetCount=11`、`faultCount=2`、`abortCount=5`。
   - 5 轮在进入 COUNTDOWN 后 1.25–3.5s 就 `idle(reason=4)`——原因码 4 只来自 `POST /api/away-park/abort`（页面「中止」按钮），不是固件自动复位。
   - 2 轮（第 3、4 轮）因 `reason=12`（前置条件失效）复位；第 4 轮正好在 20s 倒计时到期时发生，因为 `awayParkReady` 已为 0，`awayParkBeginLocked(fromCountdown)` 直接失败。
2. **8 段开门自动抓包（slot C，`/api/researchcapture/log.csv`）**：每次开门后 ≤0.5s，`0x399` byte3 从 `0x81/0xE1`（bit24 `DAS_autoparkReady=1`）变成 `0xE0`（ready=0，bit29–31 `DAS_lssState` 4→7）。也就是**车机在开门瞬间就退出了“离车泊入就绪”**。`0x30A` 全程 `09`（占位=1+带扣=1），`0x3C2` 开门后原车切到 mux1 页（`29 55 …`），`0x102` 开门帧照常出现。
3. **0x30A 直发本轮从未触发**：`simulationTx30a=0`（`apply m=7` 对 `byte0=0x09` 是幂等的，原车已占位 → 不改写不发）。所以这轮“开门挂 P”不是直发 0x30A 引起。
4. **CAN3(PARTY) 7 次发送 / 7 次 bus-off / 7 次自动恢复，与 7 次收尾还原一一对应**：`can3 TxAccepted=7 BusOffCount=7 Recoveries=7 BusErrors=171`；`restoreCount=7`。
   - 根因：`awayParkPrepareCleanup()` 里 `if (v30a && awayParkSimulationTxAllowed(0x30Au, b30a)) plan.add(...)`，`party30a` 默认开后 `TxAllowed` 对 PARTY 放行 → 每轮收尾还原都把缓存的 0x30A 模板（来源 PARTY）发往 PARTY → 32 次重传无 ACK → bus-off。**这是这版确定引入的固件缺陷。**
   - 还原期间 `p4CanAllRunning()==false`（CAN3 掉线），还会连带把 BODY/CHASSIS 的注入发帧全部挡掉。
5. `seatlog` 缺陷：三个 DAS 来源（0x399 Party / 0x39B Body / 0x399 Chassis）共用一份“上次值”比较缓冲，来源交替刷新 → 每条都记，160 条环很快被冲满（读完只剩最后 ~170s），测试窗口的日志被覆盖。当前数据里看到的 0x30A/0x39B 都是测试结束后的空闲期。

**这轮修改（待刷机版本）**

- `awayParkPrepareCleanup()` / `apUpRestoreStock()`：**还原/清理永不发 PARTY**（改用 `awayParkSimulationTxBusAllowed`），只还原 BODY/CHASSIS 模板 —— 直接消灭每轮收尾 1 次 CAN3 bus-off。
- `party30a` 默认改回 **关**、`seat30aAlt` 默认改回 **开**（NVS 里已有旧值 `apParty30a=true / apSeat30aAlt=false` 需刷后接口改回或删键）；`awayParkSimulationSend30a` 的直发分支不再入重试队列（`allowRetry=false`）。
- **直发自动降级**：打开 `party30a` 时，每次往 PARTY 发 0x30A 前记下 `p4CanBusOffCount[PARTY]`；下次发前若计数变了 → 本开机内 `awayParkParty30aDegraded=true`（stats 新增 `party30aDegraded`），不再往 PARTY 发 0x30A，自动回退 `seat30aAlt` 改路（即使 `seat30aAlt` 关着）。重新开关 `party30a` 可清掉降级再试一次。
- `seatlog`：容量 160→240、心跳 2s→5s，`0x30A` 按总线、`DAS` 按来源各自比较（不再互相刷屏），`kind`/`bus` 编码不变。
- 宿主测试：`runtime checks=868/0`（新增 `testRestoreNeverSendsParty30a`，`testParty30aToggle` 增加默认改路/直发降级/重新开关用例，`testSeatLog` 增加按来源不串扰与 5s 心跳断言）；replay 3 份 CSV 全部通过。
- 已编译刷板：`B20261219_143004_628_b6a468a4a338-rev3`（app SHA-256 `57e6d7ceaf282fac`，zip `c024d4cc33520f60`），刷后 NVS 置 `party30a=0 / seat30aAlt=1`，CAN1/2/3 全部 running、busOff=0；`seatlog` 实测 30A 心跳 5s、DAS 双来源 5s 心跳。

**仍未定位（需要车上再验证）**

- 为什么车机在开门瞬间就退 ready（上一版 133933 是否也存在未留抓包，无法对比）。板上已能证实的是**安全帧改写都发出去了**（本轮 `simulationTxOk=1975`，0x102 552 / 0x3A1 1343 / 0x3C2 34 / 0x2E1 46，CAN1/CAN2 无 bus-off），但车机仍按真实车门/离座反应。下一步建议：用页面「安全帧测试」开关（只注入不跑流程，始终发“司机还在+门已关”改写帧）单独测一次开门，看车机是否仍挂 P；同时把 `seatlog`（本次改好、不会被刷爆）和开门抓包导出，用来确认车机到底读的是哪条信号（0x102/0x2E1 车门、0x3A1 在座页、0x30A 占位）。
- 本板 CAN3 发送硬件疑点仍在：7 发 7 bus-off，说明第三路收发器发不出去（直发 PARTY 方案在修好硬件前不成立）。

## 十一、2026-12-19 深夜二：安全帧测试 + 就绪状态实测（`B20261219_143004` 板端数据）

**用户操作**：① 只开「安全帧测试」等 2s 开门；② 先让车机进入离车泊入就绪（0x39B=0x81/0xE1）再开安全帧测试等 2s 开门；观察“立即干预”。板端数据（同一开机 uptime 0→982s）比对：

1. **① 只开安全帧测试（uptime 139–181s，seg1–3）**：`seatlog` 全程（3.2–289s）`0x39B/0x399` byte3 只有 `0x80` 和 `0xE0` → **ready 位（bit24）从未置 1**；`0x30A` 全程 `0x09`。三段开门抓包同样是 PRE `0x80` → 开门后 `0xE0`。→ 这次测试车机根本不在“离车泊入就绪”状态，开门挂 P 属普通逻辑，安全帧改写测不出结论。
2. **② 就绪 + 安全帧测试（uptime 375–446s，seg5/6）**：
   - `375544` WAIT_EXIT（自动触发，说明已授权+ready+车位满足）；`380976` 开门（seg5）：PRE 0x399/0x39B = `01 06 DF 81 B0 48 …` → **ready=1 ✓**；开门后 **+500ms 就变 `0x80`（ready=0）**——即使注入在跑（前期 safetyTest/WAIT_EXIT 闸门都开着）也没拦住 ready 掉落。
   - `390821` COUNTDOWN；`410852` **BEGIN**（beginCount=1，板端按原车 0x293 回发开始码 12）；随即车机进入等待干预：`0x399/0x39B` = `08 06 DF 84 B0 48 …`（byte0=0x08 `DAS_autopilotState`=8；byte3=**0x84 → bit26 waitBrake=1**）=“立即干预”。它出现在 **BEGIN 之后（~411s）**，不是开门瞬间。
   - seg6（`420756`，再次开门）PRE/POST 都还是 `0x84`；seatlog：`08/84` 一直持续到 **`437142`** 才回到 `01/80`（BEGIN 后约 26s，车机自己超时退出等待态）；你坐回座位是 `423875`（原车 0x30A 08→09），提示又挂了 ~13s。`445422` 中止 → `446424` idle；`450520` DAS 变 `01/E0`。
   - 结论：“立即干预”= 车机收到 0x293 开始请求后的 waitBrake 等待态（和之前一样），不是新东西；不同的是**这次 ready 曾经为 1、流程真的发到了 BEGIN**（上一版 135435 是倒计时到点 ready=0 直接 reason=12 复位，没发 0x293），并且你会坐在车里等它清，所以观察到它持续到坐回座位后 ~13s。
3. **新发现（严重）：CAN3(PARTY) 又有发送 → bus-off**
   - 第②轮 BEGIN 后：`411103 / 411604 / 411854` 三次 CAN3 `TxAccepted→bus-off`（1 轮 3 发 3 bus-off）。
   - 后续一轮（uptime 821.7→835.5s）：**CAN3 连续 109 发 → 109 次 bus-off / 109 次恢复 / 2625 次 bus error**（每 ~280ms 一次，持续 14s），直到 `idle reason=7（发送停滞）` + `enabled=false` 自动关授权；连带 `simulationTxFail=422`、`simRetryFail=370`、`restoreStatus=failed`、CAN1 bus-off 1 次（bus-off 期间 `p4CanAllRunning()=false` 把 BODY/CHASSIS 正常注入也挡掉）。
   - 不是 0x30A：`seatlog` 该窗口没有任何 `k=2/3` 或 bus=2 的 0x30A TX 记录，`party30a=false`。**目前代码里所有 away-park 发送入口都对 PARTY 有 `TxBusAllowed` 检查，找不到这条路径** —— 疑似别的模块/回退路径在 BEGIN 阶段往 PARTY 发（待白名单计数 + 被抓 ID 确认）。
4. **seatlog 又被刷爆**：0x30A 改路（BODY+CHASSIS 各 20Hz）时 `kind=2` TX 日志每帧记 → 40 条/秒，240 条环 6 秒刷满，把 381–419s（开门、COUNTDOWN）整段挤掉；仅剩 419.8s 后日志。

**本轮修改（对应新版本）**

- `p4_can.h::p4CanSendFrame`：**标准拓扑（非 YL）物理 CAN3(PARTY) 发送白名单** —— 只放行 `p4CanPartyTxAllow30a && id==0x30A`（由 `party30a` 开关置位），其它帧一律拦下不发并累计 `p4CanPartyTxBlockedCount / LastBlockedId / LastBlockedDlc / LastBlockedMs`；stats 新增 `partyTxBlocked`、`partyTxLastId`、`partyTxLastDlc`、`partyTxLastMs`。这样未知来源往 PARTY 发的帧会被拦下（不再 bus-off），且能直接看到它的 ID。
- `seatlog`：0x30A TX 日志也改为按总线“前 6 字节变化或 5s 心跳”限流（失败仍全记），不再 40 条/秒刷爆环。
- 宿主测试：`runtime checks=876/0`（`testSeatLog` 增加 TX 限流/心跳断言，stats 增加 partyTxBlocked 字段断言）。

**已编译刷板**：`B20261219_145224_178_4b6f9708562b-rev3`（app SHA-256 `003ecb14c8b98544…`），刷后板端 `party30a=0 / seat30aAlt=1 / enabled=0`（上一轮自动关闭后的状态），CAN1/2/3 running、busOff=0，stats 已输出 `partyTxBlocked/partyTxLastId/partyTxLastDlc/partyTxLastMs`。


## 十二、2026-12-19 深夜三：waitBrake 拦截分析 + brakeBypass 实验开关（`B20261219_145224` 板端实测）

**用户操作**：打开总开关 → 车机进入离车泊入就绪 → 打开安全帧测试等 2s → 开门。现象：仍“立即干预”，怀疑进 BEGIN 后被 waitBrake 拦。

**板端实测（同一开机 uptime 0→440s；新 `party30a` 白名单已生效）**

- `partyTxBlocked=0 / partyTxLastId=0 / partyTxLastDlc=0 / partyTxLastMs=0`；CAN3 `TxAccepted=0 / BusOffCount=0 / Recoveries=0`。→ 上一版（143004）那 3 次 / 109 次往 PARTY 的发送**这轮没有复现**，白名单一次也没拦到；CAN3 `BusErrors` 仍涨到 1361（接收/线路侧错误，不掉线）；CAN1 `Tec=127 / BusErrors=32`（error-passive 边缘）。未知 PARTY 发送源仍未锁定（继续留白名单 + 计数，下次出现看 `partyTxLastId`）。
- 流程：`274356` WAIT_EXIT → `294642` COUNTDOWN → **`314678` BEGIN**（`beginCount=1`）→ `316181` PARKING → `336468` ABORTING（手动中止）→ `337470` idle。`txOk=65`（0x293 开始码一直在回发）。
- **waitBrake 时序（seatlog）**：
  - `314691`（BEGIN 后 13ms）DAS `06 06 DF 85`：byte3=0x85 → **ready=1 + bit26 waitBrake=1**；
  - `315850` `08 06 DF 84`：byte0=0x08（autopilotState=8），ready=0，waitBrake 仍 1；
  - `326742 → 326755` 变 `01 06 DF 80`：**waitBrake 清掉（约 12s 后）**，但 ready=0、没有 parked；之后一直到 `336468` 中止板端仍在 PARKING 回发 0x293。
  - 期间原车 0x30A（PARTY）自 `291314` 起一直是 `0x08`（座位无人）；我们的 0x30A 改路 0x09 只到 BODY+CHASSIS（seatlog 每 5s 两条 TX），PARTY 侧没变。
- **不是板端被 waitBrake 拦**：BEGIN/PARKING 早已不按 waitBrake 取消注入（上一轮改的）。是**车机 DAS 自己在收到 0x293=12 后置 waitBrake=1 等确认**（司机踩刹车/在座），等不到约 12s 后退出泊车就绪。上游基线（HEAD 3c112ed）**只在页面显示“就绪 · 等待刹车”，代码里 waitBrake 只解码不参与任何门控/清除**——`awayParkBegin()` 只看 enabled/!parked/stockFresh/ready；上游没有说明怎么绕过 waitBrake（发了 0x293 就等 parked，等不到就 120s FAULT(5)）。

**本轮修改（brakeBypass 实验开关，默认关、不持久化、仅当前版）**

- 依据 DBC：`0x145 ESP_status` 的 `ESP_driverBrakeApply`=bits29-30（byte3 bits5-6，1=未踩 2=踩下）、`ESP_brakeApply`=bit31；`0x39D IBST_status` 的 `IBST_driverBrakeApply`=bits16-17（byte2 bits0-1）；两帧 byte0 为加性校验 `byte0 = id_hi+id_lo+sum(byte[1..dlc-1])`（已用抓包逐帧验算一致），byte1 低 4 位为计数器。
- `vehicle_logic.h` 新增 `awayParkBrakeBypass` 状态 + `awayParkBrakeRewritePure()` + `awayParkBrakeObserve()` + `awayParkBrakeBypassSet()`：打开后，在 BEGIN/PARKING 且 `waitBrake` 由 0→1 时触发一次 **2 秒“踩刹车”脉冲**（把原车 0x145/0x39D 改写为 driverBrakeApply=2、推进计数器、重算校验，只发 BODY/CHASSIS，PARTY 永不发）；waitBrake 回 0 后再变 1 会再触发。
- `can_runtime.h`：BODY 与 CHASSIS 循环把 0x145/0x39D 帧喂给 `awayParkBrakeObserve`（只读观察，不改原车）。
- `web_api.h`：`POST /api/away-park/config?brakeBypass=1|0`（上游基线返回 409）；stats 新增 `brakeBypass`、`brakeTx`。
- 宿主测试 `runtime checks=899/0`（新增 `testBrakeBypass`：默认关不发、BEGIN+waitBrake 触发 2s 脉冲、0x145/0x39D 改写值 & 校验、脉冲后停、waitBrake 回 0 再触发、PARTY 永不发、HTTP 开关）。

**待验证**：刷卡后打开 `brakeBypass=1` 再走一次就绪→开门流程，看 waitBrake 是否被“踩刹车”脉冲放行进入泊车；若无效，属推测方向失败（还可能缺的是座位占位到 DAS/PARTY——需先修 CAN3 发送硬件）。

**已编译刷板**：`B20261219_150803_177_1e4c92918201-rev3`（app SHA-256 `469c647e76685062e…`，zip `6461bfe97fa4b35c…`），刷后 stats 已输出 `brakeBypass:false / brakeTx:0`；`partyTxBlocked:0`。打开方式：`POST /api/away-park/config?brakeBypass=1`（或每次刷机后由我代设）。


## 十三、2026-12-20 凌晨：brakeBypass 首测（2s 脉冲）未放行 waitBrake → 改为“按住不放”

**板端实测（`B20261219_150803`，brakeBypass=1）**

- 本轮 5 次流程前 4 次在 COUNTDOWN 后被中止（`reason=4`），第 5 次：`544793` WAIT_EXIT → `558824` COUNTDOWN → **`578868` BEGIN**（`beginCount=1`）→ `580371` PARKING → `614653` ABORTING（手动）→ `615655` idle；`txOk=95`。CAN3 全程 `TxAccepted=0 / BusOff=0`（白名单未触发，`partyTxBlocked=0`）。
- **brakeBypass 确实发出去了**：`brakeTx=241`（waitBrake 0→1 后 2 秒内把原车 0x145/0x39D 改写为 driverBrakeApply=2 发往 BODY/CHASSIS）。
- **但 waitBrake 没被放行**（seatlog）：`578741` DAS `06 06 DF E5`（ready=1+waitBrake=1）→ `579796` `08 06 DF E4`（autopilotState=8、ready=0、waitBrake=1）→ **`587181` `01 06 DF E0`**：waitBrake 清了但 ready=0、`parked` 始终 false。`587181` 正好是用户 `586594` 开门后约 0.6s（seg6 抓包：PRE/TRIGGER 都是 `08 … E4`，POST+1000 变 `01 … E0`）→ “立即干预”是开门后才消失，不是刹车脉冲放行的。
- 脉冲结束后 0x145/0x39D 恢复原车值（seg6 采样均为 value=1）；脉冲窗口内没有抓包（只有开门触发），无法确认 CAN3 侧是否也看到改写值。
- 结论：**伪造 driverBrakeApply=2（0x145/0x39D，2 秒脉冲）没有让 DAS 退出 waitBrake**。可能原因：① 需要“持续按住刹车”而不是 2s 脉冲；② DAS 判定还要别的条件（座位占位 0x30A 在 PARTY 一直是 0x08 无人）；③ DAS 不采纳被改写的 0x145/0x39D。

**本轮修改**：`awayParkBrakeObserve` 从 2 秒脉冲改为**按住不放**——BEGIN/PARKING 且 `waitBrake=1` 期间，每收到原车 0x145/0x39D 就回一帧 driverBrakeApply=2 的改写帧（只发 BODY/CHASSIS），`waitBrake` 归 0 或退出相位立刻停。宿主测试 `runtime checks=900/0`。

**已编译刷板**：`B20261219_152242_048_e7d6cfe8cb96-rev3`（app SHA-256 `6d7bbd76bcd3827e…`），刷后已置 `brakeBypass=1 / party30a=0 / seat30aAlt=1`（`enabled=false`，需在页面重新打开总开关）。


## 十四、2026-12-20：白名单被拦身份确认（0x370 NAG 扭矩回显）+ CAN3 发送诊断测试接口

**在线实测（`B20261219_152242_048_e7d6cfe8cb96-rev3`，板子 192.168.77.1）**

- CAN3（PARTY）：`TxAccepted=0`、`TxRejected=28852`、`BusOffCount=0`、`RxCount=5,540,087`。
- `/api/away-park/stats`：`partyTxBlocked=28852`、`partyTxLastId=880 (0x370)`、`party30a=false`、`party30aDegraded=false`。
- `/api/nag/config`：`enabled=true`、`method=2 (TORQUE+SCROLL)`、`mode=3`、`targetId=880 (0x370)`；
  `/api/nag/stats`：`txOk=19`（= `tsl9TxOk`，TSL9 通道）、`txFail=28852`、`nativeATxFailTotal=28852`、`lastTxBlock=SEND_ERROR`。
- `/api/service-mode/stats`：`txB0=7, txB1=0, txB2=0`，`rx339` 只在 BODY（28851）→ 维修模式 0x339 全部走 BODY 成功，不碰 CAN3。

**结论**：28852 次被拦尝试全部是 **NAG 扭矩回显 0x370**（`p4_can.h` 的标准拓扑 CAN3 白名单在软件层拦下，`can3TxRejected` 同步 +1），一帧都没进 TWAI。
因此 `TxAccepted=0 / BusOff=0` 表示「没真发过」而不是「修好了」。这也基本确认了 12-19 提到的「未知路径往 PARTY 发帧」来源就是 NAG 回显线程（推断，与白名单上线后的拦截计数一致）。
白名单目前是**默认拒绝**：标准拓扑下除 `party30a=1` 时的 0x30A 外，任何发往 PARTY 的帧都会被拦（0x339 fanout 若触发也会被拦；0x30A 在 party30a=0 时由离车泊入层先挡，不上白名单；其它功能全部走 BODY/CHASSIS）。YL 拓扑不走这条白名单。

**本轮修改（构建 `B20261220_151340_594_38fde017d105-rev3`）**

- 新增 `can_party_tx_whitelist_pure.h`：白名单判定纯函数 `p4CanPartyTxAllowedPure(isYl, allow30a, testActive, testId, stdId)`，`p4_can.h` 改为调用它；新增 `p4CanPartyTxTestActive / p4CanPartyTxTestId` 测试窗口状态（仅测试 handler 执行期间为真，只放行测试 ID）。
- 新增 `POST /api/system/can3-tx-test`（GET 查最近结果）：参数 `count` 1..10（默认 1）、`id` 0..0x7FF（默认 0x7FE，支持 0x 十六进制，拒绝 0x370 防 NAG 回显借窗口涌入）、`dlc` 0..8（默认 8）、`data` 偶数位十六进制 ≤16 字符（默认 `0011223344556677`）、`gapMs` 20..200（默认 50）。
  测试期间仅放行测试 ID 发往 PARTY；每帧后检查 `p4CanBusOffCount[PARTY]`，一旦增加立刻停发；返回 `result` = `OK` / `BUS_OFF` / `TX_REJECTED` / `PARTIAL` / `ABORTED` 及前后 `TxAccepted/TxRejected/BusOff/partyTxBlocked` 计数。前置：`canMaintenanceActive/canTxAdministrativeHold` → 409 `can-admin-hold`；`canUsbPassive()` → 409 `can-usb-passive`；`!p4CanAllRunning()` → 409 `can-not-ready`。
- 宿主测试：`runtime_harness.cpp` 增加 `testPartyTxWhitelistPure`（9 条断言），全量 `runtime checks=909 / failures=0`，replay 72/18/36、dashboard/settings 全过。
- 构建：`B20261220_151340_594_38fde017d105-rev3`（app SHA-256 `4a28f1ff050b6bff5a1b4f4fc66119c21e6da989e0c189758b0444738c2ce332`，zip SHA-256 `e2ab025850b588a82dee547673493c859b70508d58ffbc679b4298be86c5be58`），release 包 `release/P4-3CAN-ETH-V1.1-B20261220_151340_594_38fde017d105-rev3-awaypark-test/`；**尚未刷板**（等用户插 USB）。

**刷机与实测结果（2026-12-20 15:23）**：COM4 app-only 刷入成功（`write-flash 0x10000`，Hash of data verified），重启后 `/api/system/build` = `B20261220_151340_594_38fde017d105-rev3`。立刻调用 `POST /api/system/can3-tx-test?count=1`（ID=0x7FE）：`result=BUS_OFF`、`attempted=1 / accepted=1 / rejected=0`、`busOffBefore=0 → busOffAfter=1`、`txAccepted 0→1`、`busOffDelta=1`；`can3Recoveries=1`。随后板子自动恢复：`can3Ready=true`、`RxCount` 60755→70965 继续增长、`TrafficAgeMs=3`。NVS 保留：NAG `enabled=true / method=0 (TORQUE) / targetId=0x370`、`seat30aAlt=true / party30a=false`。结论：**CAN3 TX 硬件仍未修好**，与离车泊入/NAG 无关（0x7FE 是孤立测试帧，一帧即把 CAN3 打出 bus-off）；0x370 白名单拦截保持不变，待查第三路收发器 TX 通路（TXD/CTX 到 GPIO4、RS/STB 引脚、供电、终端）。


## 十五、2026-12-21：ESP32-P4-WIFI6-DB（C5 协处理器）兼容性与 C5 专用构建

- 新板型号：Waveshare **ESP32-P4-WIFI6-DB**（ESP32-P4NRW32X + 板载 **ESP32-C5**，2.4/5GHz Wi-Fi 6 + BLE）。
  esptool 实测：ESP32-P4 revision v3.2（postv3）、32MB Flash、MAC `e8:f6:0a:eb:30:ae`（与 ETH-M 板不同板）。
- 引脚匹配：C5 ESP-Hosted SDIO CLK=GPIO18 / CMD=GPIO19 / D0–D3=GPIO14–17 / RESET=GPIO54，与固件 `pin_config.h` 的 `HOSTED_*` 一致；
  官方 GPIO 表里 GPIO2/3/4/5/26/27 为排针脚 → C5 CAN 默认 4/5、2/3、26/27 可用；GPIO31/52/51 是排针脚（ETH PHY 探测读 0xFFFF，不误判）；GPIO45 是 TF 卡电源，不冲突。
- **原「通用」构建（stock C6 库）不能直接用于 C5 板**：整片刷 `B20261220_151340_594_38fde017d105-rev3` 后启动即：
  `E (4524) transport: Identified slave [esp32c5] != Expected [esp32c6]` → `assert failed: verify_host_config_for_slave transport_drv.c:694` → 重启循环。
  原因：核心 3.3.12 预编译 `libespressif__esp_hosted.a(transport_drv.c.obj)` 的 `process_priv_communication` 写死 C6（chip id 13），C5（chip id 23）触发断言。
- 修复（沿用上游 `P4can-universal-noreboot-plus-git/tools/patch_c5_hosted.py`）：
  1. 复制该脚本到 `tools/patch_c5_hosted.py`；
  2. `build.ps1` 新增 `-HostedSlave c5`：生成 `build/c5_hosted/transport_drv_c5.o`（交换 13↔23 使 C5 被接受），链接时把该对象加入 `compiler.c.elf.extra_flags`（与 `-Wl,--wrap=esp_hosted_sdio_set_config` 并存），输出构建变体 `rev3-c5`（`build/local/rev3-c5/`，构建号后缀 `-rev3-c5`）；
  3. `tools/build_identity.py` 支持 `rev3-c5` 变体（ChipVariant=postv3；不参与 rev3/legacy 配对检查），并把 patch 脚本纳入 `source_hash()`。
  ⚠ 补丁把期望芯片从 C6 换成 C5：**C5 版不能用于 C6 板**；默认 `-HostedSlave c6` 的 rev3/legacy 构建（ETH-M + C6）保持原样。
- 刷机注意：WIFI6-DB 原厂分区表为 nvsfactory@0x9000 / nvs@0x3b000 / otadata@0x10d000 / **factory 应用@0x110000** / model+storage spiffs，
  与本固件（nvs@0x9000 / app0@0x10000 4.5MB / app1@0x490000 / ffat@0x910000 22.88MB）不兼容 → **首次必须整片刷 `merged.bin` 到 0x0**（app-only 0x10000 不会启动）。C5 协处理器固件在其自身 Flash，P4 整片刷写不影响它。
- 其余外设无冲突：板载共享 I2C=GPIO7/8、I2S=9–13、TF SDMMC=39–45、功放使能=GPIO53，本固件未使用。
- 实测结果（`B20261221_160409_823_957f2d7c7e75-rev3-c5`）：
  - 构建 `build/local/rev3-c5/`（app SHA-256 `292411edf13e3d3f9d465ed111f35b646878331a7a2937d389e28b2b682b5b97`，merged SHA-256 `733b8286934b4bcbad3f61a9ac5fa98ef7be6e755228f797b7cf30ce57bed1d7`）；map 确认链接了 `build/c5_hosted/transport_drv_c5.o`（非库内原对象）且含 `__wrap_esp_hosted_sdio_set_config`。
  - `write-flash 0x0 merged.bin`（32MB，921600 波特）成功：135.0s，`Hash of data verified`。
  - 启动后连热点实测：`/api/system/build` → `buildId=B20261221_160409_823_957f2d7c7e75-rev3-c5`、`boardType=WIFI-C5`、`chipRevision=302`；`/api/system/board` → `{"board":"WIFI-C5","boardCode":3,"cached":3,"force":0}`；
    热点 `P4-CAN-0000`（默认密码 `12345678`）出现并可连接，`http://192.168.4.1` 接口正常。
  - 整片刷后 NVS 为空 → 首次开机处于 PROFILE SETUP MODE（只起热点/Web/车型选择；CAN 与 `/api/system/stats` 未启用，`/api/profile/status` 里 CAN 引脚仍是静态默认值）。在页面选好车型（Model Y Legacy）重启后，`p4CanGpioLoadAtBoot()` 会按 WIFI-C5 默认给出 **TX 4/2/26、RX 5/3/27**（BODY 4/5、CHASSIS 2/3、PARTY 26/27）。
- 说明：Arduino `Serial` 在本 FQBN 下走 USB-CDC，CH343(UART0) 只能看到 ROM/IDF 日志，未捕到 `[BOARD]` 文本；以 `/api/system/board` 结果为准。


## 十六、2026-12-21：P4-3CAN-ETH-WIFI-V2.0 打包 + 一键刷机重做（自动找串口/自动识别芯片）

- 版本串 `FW_VERSION` 与界面 `<title>`/顶栏 `.brand` 改为 **`P4-3CAN-ETH-WIFI-V2.0`**；
  统一固件 `rev3-c5`（ETH-M 有线 + WIFI6-DB/C5 无线，开机自动识别板型），构建 **`B20261221_170039_187_71601ad81bf0-rev3-c5`**
  （app SHA-256 `5d96ac4f1f97ceb0a526ce36debd5049988827f0f135f93243b741ef83e4ba87`，elf `0b26e469…`）。
- 修复旧「一键刷机.bat」在 cmd 下因 UTF-8 中文 + `chcp 65001` 解析异常（`'c5'`、`'输入'` 被当作命令执行）：
  - 新 `一键刷机.bat` 为纯 ASCII 包装器（8 行，无中文），调用 `tools\flash_auto.ps1`；
  - `tools/flash_auto.ps1`（UTF-8 with BOM，CRLF，兼容 Windows PowerShell 5.1 / 7）：
    1. 自动枚举 COM 口（优先 CH343/CH340/CP210/USB-Serial），逐个用 `esptool --chip esp32p4 flash-id` 探测，自动选 ESP32-P4；
    2. 多块 ESP32-P4 时列出让用户选；找不到时提示 BOOT+RESET 进入下载模式；
    3. 自动整片写 `firmware\rev3-c5\merged.bin` 到 0x0（921600 失败自动降级 460800 重试），支持 `-DetectOnly` 只检测；
    4. 不再让用户选 rev3/rev3-c5：统一固件运行期自动识别 ETH-M / WIFI-C5（不支持 C6 无线板）。
- 打包：`release\P4-3CAN-ETH-WIFI-V2.0\` 与 `release\P4-3CAN-ETH-WIFI-V2.0.zip`
  （zip 16,086,618 字节，sha256 `21f2497d2dabe335843c9c3360e4b9321a84939d89ad2559bc91a98d2d922c23`）。
- 验证：宿主测试全过；在 Windows PowerShell 5.1 下从包内实测 `一键刷机.bat -DetectOnly`（自动选中 COM7 ESP32-P4）；
  并用包内 `flash_auto.ps1` 整片刷写 COM7 的 WIFI6-DB：Wrote 33554432 bytes (134.9s, 921600) + Hash of data verified。
  刷后连热点 `P4-CAN-0000` 读取确认：`fwVersion=P4-3CAN-ETH-WIFI-V2.0`、`buildId=B20261221_170039_187_71601ad81bf0-rev3-c5`、
  `boardType=WIFI-C5`、`cached=3`。整片刷后 NVS 已清空（板子处于首次选车型状态；页面选 Model Y Legacy 即可）。
- 注：开机后到自定义 AP 生效前，可能短暂看到 C5 从机默认开放热点 `ESP_xxxx`（BSSID 同板）；等约 30~60 秒出现 `P4-CAN-0000` 后再连。


## 十七、2026-12-21：默认热点改名 + 上电自动关热点 + BLE 接口（配对/调用 HTTP API）

- 默认热点：SSID 默认 `JIANG-P4-3can`（原 `P4-CAN-<MAC 尾 2 字节>`），密码默认仍为 `12345678`；面板「恢复默认」与提示文案同步。NVS 里存过自定义 ssid/password 的仍以 NVS 为准。
- 上电自动关 Wi-Fi 热点：`WIFI_AUTO_OFF_DEFAULT_MIN = 10`（NVS `wifiap/autooff`，UInt 分钟，`0` = 不自动关，上限 1440）。
  - `webTask` 主循环调用 `wifiAutoOffTick()`：`p4BoardIsWifi()` 且 Wi-Fi 未手动关闭、AP 已启动、`millis() >= autoOffMin*60000` 时调用 `wifiApShutdown("auto-off")`（停 `p4Up*` 中继/DNS、`softAPdisconnect`、`WiFi.mode(WIFI_STA)`；**不调 `WiFi.mode(WIFI_OFF)`/`esp_wifi_stop()`**，保留 ESP-Hosted 与 BLE 链路）。
  - 接口：`POST /api/wifi/ap/autooff?minutes=N`（0..1440）；`GET /api/wifi/status` 新增 `autoOffMin`、`autoOffRemainMs`、`uptimeS`。面板 Wi-Fi 卡片新增 `#apAutoOffMin` + 保存按钮 + 剩余时间提示。
  - 到点只关热点/中继；断电重启后热点恢复、自动关计时从 0 重算（设置本身在 NVS 持久化）。
- BLE 接口（`ble_api.h` + `api_bridge_ws.h`，仅 Wi-Fi 板启用；统一固件 `rev3-c5` 同时支持 ETH-M 与 WIFI6-DB）：
  - 广播名 `JIANG-P4-3can`；GATT NUS 风格 UUID：Service `6E400001-B5A3-F393-E0A9-E50E24DCCA9E`、RX `6E400002-B5A3-F393-E0A9-E50E24DCCA9E`（WRITE|WRITE_NR|WRITE_ENC）、TX `6E400003-B5A3-F393-E0A9-E50E24DCCA9E`（NOTIFY）。
  - 协议：UTF-8 文本行，一行一条 JSON：`{"id":1,"method":"GET","path":"/api/system/stats"}`、`{"id":2,"method":"POST","path":"/api/nag/update?enabled=0","body":"..."}`（也支持 `GET /api/...` 极简写法）；响应 `{"id":1,"ok":true,"status":200,"body":{…}}`，按 MTU 拆多个 Notify、`\n` 结尾；只允许 `/api/` 前缀（否则 403），路由不存在 404，互斥忙 503。
  - 实现方式：`P4WebServer : WebServer` 记录 150+ 条 `server.on(...)` 路由，BLE 请求在持有 `p4ApiExecMutex` 时进入 capture 模式重放 handler 并截获 `send/sendContent` 输出；webTask 与 BLE 调用共用同一互斥锁串行。
  - 配对：NimBLE Just Works + LE Secure Connections + Bonding（NimBLE NVS store 持久化），连接后外设主动发 Security Request；RX 写要求加密。状态 `GET /api/ble/status`（含 `ready/connected/mtu/requests/errors/notifyOk/notifyErr/connEvents/discEvents/connUpdRc` 等诊断），清除绑定 `POST /api/ble/forget`（`ble_store_clear()`；ETH-M 返回 400）。
  - 通知分片/背压修复：NimBLE 不允许外设角色主动发起 ATT MTU 交换（实测返回 `BLE_HS_EALREADY`），分片大小按中心端协商到的 MTU（20..240 字节）；用 `ble_gatts_notify_custom` 检查返回码，`BLE_HS_ENOMEM`/`EBUSY`/`EAGAIN` 退避重试并节流，修复「首个请求后缓冲打满导致整条链路哑掉」；连接后 600ms 请求连接参数更新（15~30ms、latency 0、4s 超时），否则大响应（`/api/system/stats` 6.5KB）在 20 字节 MTU 下会超时。
  - 与 S3XY BLE 共存：BLE API 任务先接管 NimBLE 栈（`p4BleApiStackOwned()`）后，`s3xy_ble.h` 关闭/失败路径不再 `BLEDevice::deinit(false)`。
- 实测（构建 `B20261221_213631_011_b1a5a9f90aae-rev3-c5`，app SHA-256 `c559455ab982138cd0628232c23ec91406775d889095c6d7a1c327950a73409c`，appBytes 1634208，elf `3c1f0c0c265c887b90533a0780c3364e79311abc4b43f6c112b71f92357f64fe`，merged SHA-256 `46bbb704ccfd718a5384958912518fa9a12b80a293d6d236bc9aa93a5f8a7880`，uiSha256 `709cad511d922debf1103440acb511902abf852772844a63a4b4d7b31ef7f072`，dashboardBytes 81794）：
  - 刷入 COM7 WIFI6-DB（app-only 0x10000，保留 NVS），`/api/system/build` 返回新 buildId、`boardType=WIFI-C5`；热点 SSID=`JIANG-P4-3can`、密码默认 `12345678`（Windows netsh 连接成功，2.4G WPA2-Personal）。
  - `/api/wifi/status`：`passwordIsDefault=true`、`autoOffMin=10`、`autoOffRemainMs`=600000-uptimeS*1000（实测 uptimeS=52 → 547444）；面板首页（gzip 解压后 288,794 字符）含 `apAutoOffMin`/`apAutoOffApply`/`JIANG-P4-3can`/`/api/wifi/ap/autooff`。
  - 自动关热点实测：`POST /api/wifi/ap/autooff?minutes=1`（当时 uptimeS=103，返回 `autoOffMin=1/autoOffRemainMs=0`）→ 约 3 秒后 HTTP 不通（热点已关）、扫描中 `JIANG-P4-3can` 消失；此时 BLE 仍在线：通过 BLE 调 `/api/ble/status`、`/api/wifi/status`（`networkState=NOT_STARTED`）成功，并通过 BLE `POST /api/wifi/ap/autooff?minutes=10` 恢复设置；板子复位后热点恢复、`autoOffMin=10`（NVS 持久化）、`uptimeS=52` 时 `autoOffRemainMs=547444`。
  - BLE 验收（Windows 11 + bleak 3.1，Intel BE200，清双端绑定后新配对）：**8/8 通过**——GET `/api/system/build` 0.18s、`/api/wifi/status` 0.14s、`/api/ble/status` 0.41s、GET `/api/system/stats`（6517 字节大响应）3.64s、POST `/api/wifi/ap/autooff?minutes=10` 0.46s、`GET /../etc/passwd` → 403 `only /api/ paths allowed`、`GET /api/does-not-exist` → 404 `not-found`、再发一次 stats 3.82s。
  - 已知限制：Windows 首次用缓存服务连接时中心端不做 MTU 交换（保持 MTU 23 / 20 字节分片），大响应较慢（6.5KB ≈ 3.6s）；手机 App 或主动请求 MTU 的中心端协商到 256（分片 240 字节）后更快。BLE RSSI 约 -80~-86 dBm（C5 与 Wi-Fi 共用天线、AP 同时在跑）；Windows 配对偶发 `PAIR FAILED` 重试即可。
  - 宿主测试全过：`pwsh -NoProfile -ExecutionPolicy Bypass -File tools/host_tests/run_host_tests.ps1` → `ALL HOST TESTS PASSED`（runtime/replay 72+18+36/dashboard JS/settings）。


## 十八、2026-12-22：P0 防车机重启 / P1 离车泊入 / P2 召唤解锁 / P3 Wi‑Fi·BLE（方案 v2 全量落地）

本轮按已确认方案 v2 完成 P0→P3 全部固件改动，统一固件 `rev3-c5`，最终构建 **`B20261222_101012_852_8cbc2da0d1fc-rev3-c5`**
（appBytes 1,621,536，app SHA-256 `0f2bf9491c97b88d825ca0683173b9a0948d1656821871ed113c6ba70141f277`，
merged SHA-256 `6de683716982304e5d88e856a97950ca9e107b8bbcf05ce4b42b59ebaa7fa2f4`，
uiSha256 `7615b04b74bf5930d087280c4ea9eb3aa1acf82170279095cf48e957d436ae1e`，dashboardBytes 78,326）。

### P0 防车机重启（最高优先，沿用 eap_norestart.h + 唤醒重新 prime）

- `can_core.h` 新增 `vehicleSleepSeq` / `vehicleWakeSeq`（CAN 监督在车机休眠/唤醒时的统一事件序号）。
- `can_runtime.h` `canSupervisorTask`：进入休眠（`canRecoverySleeping` 置位）时 `vehicleSleepSeq++`；
  检测到唤醒（`recoverySleeping` 退出 / cold passive wait 恢复）时 `vehicleWakeSeq++` 并调用 `eapNrOnVehicleWake()`。
- `eap_norestart.h` 新增 `eapNrOnVehicleWake()`：唤醒时清 P 档窗口并重新 10 帧 / 20 ms 快速补发缓存 0x331（TLSSC 免重启），
  过 `bannedCar + tlsscRestoreEnabled + TX 屏障`，不依赖 P 档解码；新增计数 `wakePrimeCount / wakePrimeOk / wakePrimeFail` 写入 `/api/eap-norestart/stats`。
- `/api/system/stats` 新增 `vehicleSleepSeq`、`vehicleWakeSeq`（紧邻 `canRecoverySleeping`）。
- 解决的缺口：板子常电时「车机休眠后再开机」原先不会重新 prime 0x331；现在每次车机唤醒都会自动补一轮。

### P1 离车泊入

- **删除旧流程**（按确认方案不保留）：
  - 删除 `AWAY_PARK_ENGINE_*` / `awayParkEngine`、`awayParkEngineApply`、全部 `apUp*` 声明与实现块；
  - 删除 `POST /api/away-park/step` 与 `POST /api/away-park/begin` 路由及 `awayParkStepNext / StepModeSet / AP_STEP_*`、`stepMode` 参数；
  - 页面删除「上游基线 / 逐步手动测试 / 手动开始」控件与文案（`apEngineSec / apEngineBadge / apSecStep / apNextStepBtn / apStepModeBtn / apStepHint / apBegin` 等）；
  - 保留「安全帧测试」「立即注入」「已选好车位」「方向盘确认键」「中止」「复位」；`vehicle_logic.h` 仅保留内部/测试用 `static awayParkBegin()`，不再暴露 HTTP。
- **自动 P 档复位（离车泊入后无法挂挡问题）**：
  - 新增 `awayParkGearParkSnapshot()`（在 `stateMux` 下读 `r79FreshGearRawLocked`，0x118 主 / 0x186 兜底）与
    `awayParkVehicleParkedResetLocked()`（停注入 + 还原原车帧 + 清空状态并关闭授权，不发 abort；**授权关闭部分已被第二十九节取消**，现保留授权）；
  - `awayParkTick`：在 `begin / parking` 阶段，或本会话见过非 P 后回到 P（新鲜 gear==P）→ 立即复位；原因码 `AWAY_PARK_REASON_AUTO_P = 13`（页面文案「检测到车机自动 P 档 · 已复位」）；
  - `WAIT_EXIT / COUNTDOWN` 阶段条件短时丢失**不再**自动复位（仅暂停推进）；仍需 120 s 超时 / 完成 / 中止 / 关总开关才复位；
  - 注入失败兜底：`awayParkSimFailStreak / SimLastOkMs / SimLastAttemptMs`，`WAIT_EXIT / COUNTDOWN` 连续失败 `>= 5` 次 → fail-reset（原因码 7）；`stats` 新增 `autoParkResetCount`、`simFailStreak`（移除 `engine / engineUpstream / stepMode / stepIndex / stepCanNext`）。
  - 自动触发条件改为 `enabled && !parked && stockFresh && (awayParkManualSlot || rawTrigger)`；`awayParkBeginLocked(fromCountdown)` 不再要求 ready。
- **party30a 默认直发 PARTY**：`party30a` 默认 `true`、`seat30aAlt` 默认 `false`；`featureCfgLoad` 加旧 NVS 一次性迁移键 `apParty30aFixV1`（写 `apParty30a=true`、`apSeat30aAlt=false`）；
  保留 CAN3 bus-off 自动降级（探测到 `p4CanBusOffCount[PARTY]` 变化 → `awayParkParty30aDegraded=true` 并回退 BODY+CHASSIS 改路，直到重新打开 party30a）。

### P2 召唤解锁（15 米限制）

- `vehicle_logic.h`：`summonRangeUnlock*` 改为三路观察 + 按来源总线回发：
  - 新增 `summonRangeStockBus / GpsBus / GoalBus`（默认 0xFF）、`summonRangeStockRx`、`summonRangeLastWakeSeq`；
  - `summonRangeUnlockObserve309 / Process3db / Observe3dc` 增加 `bus` 参数并记录来源总线（0x3DB 主体在 BODY）；
  - `summonRangeUnlockTrySendLocked(..., bus)` 用 `p4CanSendFrame(CanFrame{bus=bus,...})` 按原路回发；
  - `ServiceTick` 在 `vehicleWakeSeq` 变化时清旧坐标/模板；`summonRangeUnlockTxReset` 清 bus。
- `can_runtime.h`：`p4CanDrainExtra()` 与 `canTaskNativeA` 早处理段、`canTaskTwai` 的 0x309 / 0x3DB / 0x3DC 观察都传真实 `frame.bus`（原先只看 CAN B）。
- `GET /api/summon-range-unlock/config` 新增 `stockBus / gpsBus / goalBus`（如 `"CAN 1 BODY"`）、`stockRx`、`goalRx`。

### P3 Wi‑Fi / BLE（板型：ESP32-P4-WIFI6-DB 板载 PCB 天线）

- **热点随车辆休眠/唤醒联动**（`web_api.h`）：
  - 新增 `wifiApShutdown(reason, kind)`（kind 1=user 手动关、2=auto-off 自动关、3=vehicle-sleep 车辆休眠关）；
  - 新增 `wifiApRestoreFromSleep(reason)`（`WiFi.mode(want)` + `wifiApActivate` 重开 AP）；
  - `wifiAutoOffTick()`：检测到 `vehicleSleepSeq` 变化 → 关热点；`vehicleWakeSeq` 变化 → 自动恢复热点并重新计时（手动关闭的不恢复）；
  - 自动关计时改用 `wifiApActiveSinceMs`；
  - `GET /api/wifi/status` 新增 `sleeping / userOff / apActive / activeSinceMs / wakeRestoreCount / sleepShutdownCount / lastWakeRestoreMs / lastShutdownKind`。
- **BLE（`ble_api.h`）**：
  - 配对观测计数：`secPending / secEncrypted / secAttempts / secTimeouts / secLastRc`；连接后记录安全状态并调用 `ble_gap_security_initiate`；
  - 栈初始化独立任务 + 20 s 超时：`p4BleInitStackBounded()` / `p4BleInitHelperTask`，计数 `stackInitOk / initTimeouts`；
  - `p4BleMaintenanceTick()`（主循环每 100 ms）：10 s 未加密重试一次、再失败 `ble_gap_terminate(..., 0x13)`；未连接且 5 s 内广播停止则重开广播并计 `advRestarts`；
  - 断开时记录广播重启返回值；`GET /api/ble/status` 新增 `stackInitOk / initTimeouts / advStarted / advRestarts / secEncrypted / secPending / secAttempts / secTimeouts / secLastRc`。

### 宿主测试与验证状态

- 宿主测试（2026-12-22 全量重跑）**全部通过**：
  - CAN scheduling guards 15 / 0 失败；
  - `test_away_park_pure` 195 / 0；`test_blackbox_pure` 122 / 0；runtime `checks=829 failures=0`；
  - 抓包回放 72 + 18 + 36 checks / 0 失败；
  - dashboard 脚本语法检查通过，面板状态仿真 25 个读写/只读流程状态 + 原因码 13 文案 0 失败；
  - 设置页状态检查 9 项 0 失败。
- 测试适配要点：默认改为 `party30a=on / seat30aAlt=off`；`testParty30aToggle` 降级段改为「先直发 PARTY 记 busOff 基线 → busOff 计数变化 → 下一帧自动降级改路」；
  `testSeatLog` 双路 TX 日志段改为显式 HTTP 切 `party30a=0&seat30aAlt=1`；`tools/_sim_ui.py` 删除逐步/上游基线断言并新增「已删除控件不得出现」检查。
- **板端实测尚未进行**：本轮交付前主机无任何 COM 口（COM7 未连接），`192.168.77.1` 与 `192.168.4.1` 均不可达，故 `B20261222_101012_852_8cbc2da0d1fc-rev3-c5` 未刷板；待板子接上后需验证：
  - `/api/eap-norestart/stats` 的 `wakePrimeCount / wakePrimeOk` 在车机休眠→唤醒后增长，且车机不再重启；
  - 召唤：`/api/summon-range-unlock/config` 出现 `stockBus`（0x3DB 来源 BODY）且 `txOk` 增长、可过 15 米；
  - 离车泊入：自动挂 P 后 `/api/away-park/stats` 的 `autoParkResetCount` 增长、`phase=idle`、注入停止、可挂挡；
  - `/api/wifi/status` 新字段在车辆休眠/唤醒时按预期变化（唤醒自动恢复热点），`/api/ble/status` 新字段正常。
- 打包：`release\P4-3CAN-ETH-WIFI-V2.0\` 与 `release\P4-3CAN-ETH-WIFI-V2.0.zip`（16,095,097 字节，sha256 `9693103bf1fcb49d40e3187a953e3986ecb352b2848de1637f0b9ccd1f0af6a4`；包内说明副本已含本节，仅 zip 自身哈希不在副本内）。

## 第十九节 · 车型自动识别（一期 · 纯被动，2026-12-22）

### 结论与范围

- 用户选定：一期「行为类自动识别」+ **纯被动**（明确暂不允许固件发诊断请求读 VIN）。
- 固件真正的行为只有三类（`vehicle_profile.h` 的分支只有 `YL` 与 `Y_LEGACY||3_LEGACY` 两组，Juniper≡Highland、Y Legacy≡3 Legacy），
  所以自动识别的目标定成「行为类」而不是 5 个车型名字：

| 自动识别结果 | 对应 profile | 行为差异 | 本期是否自动套用 |
|---|---|---|---|
| 标准拓扑 + 老平台（V12 雷达） | 3 Model Y Legacy（与 5 Model 3 Legacy 等价） | 有拨杆、Banned Car 可用、老款 0x39B 路由可用 | 是 |
| 标准拓扑 + 新平台（V13/V14） | 4 Model 3 Highland（与 2 Model Y Juniper 等价） | 无拨杆、无老款 0x39B 路由 | 是 |
| Model Y L 拓扑 | 1 Model Y L | CAN A=PARTY / CAN B=BODY(VH) | **否**（无实测指纹表，保持手选） |

### 指纹表来源（本机实测统计）

2026-12-18 三份实车抓包（`capture/live_autopark_ready_20261218.csv`、`capture/live_p_to_d_slot_ready_20261218.csv`、`capture/door_open_20261218_2347.csv`）逐总线 ID 统计：

| 总线 | 角色 | 独占 ID 数 | 三路共有 |
|---|---|---|---|
| CAN 1 | BODY | 251 | 18 |
| CAN 2 | CHASSIS | 70 | 18 |
| CAN 3 | PARTY | 44 | 18 |

三路共有的 18 个 ID（`0x102 0x103 0x108 0x118 0x129 0x20A 0x20E 0x221 0x257 0x25D 0x27D 0x293 0x2A8 0x2E8 0x38B 0x39D 0x3F1 0x7FF`）**不作判据**。
角色标记表取独占集里语义明确的一批：BODY 20 个（`0x212 0x300 0x2F2 0x132 0x292 0x3DB 0x39A 0x545 0x6C8 0x381 0x719 0x441 0x243 0x1F8 0x3C8 0x40A 0x122 0x123 0x789 0x2A7`）、
CHASSIS 21 个（`0x24E 0x410 0x413 0x415 0x425 0x3CB 0x3CA 0x3FC 0x39E 0x30E 0x259 0x26E 0x4FE 0x505 0x22E 0x32E 0x33E 0x131 0x141 0x1C6 0x2F8`）、
PARTY 15 个（`0x30A 0x248 0x34F 0x38E 0x38F 0x39C 0x3E1 0x104 0x105 0x11B 0x032 0x370 0x38C 0x3B5 0x299`）。
代际标记：老平台 7 个（`0x229 0x39B 0x20E 0x22E 0x32E 0x33E 0x389`）、新平台 4 个（`0x678 0x255 0x12B 0x2BA`）。

### 代码

- `P4-CAN-Universal-v3.29.3/vehicle_detect_pure.h`（新，纯逻辑、宿主可测）：
  标记表、`vehicleDetectMarkerOf()`（热路径 switch）、`vehicleDetectAccumObserve()`、`vehicleDetectClassifyPure()`、
  阈值常量（角色 ≥3 种且比次强多 ≥2、代际 ≥2 种、`MIN_FRAMES=200`、`AUTO_MIN_CONFIDENCE=70`）。
- `P4-CAN-Universal-v3.29.3/vehicle_detect.h`（新，板上观察器）：
  `vehicleDetectObserve(bus,id,nowMs)` / `vehicleDetectSnapshot()` / `vehicleDetectReset()`；NVS `v3profile/autoDet` 记「这次车型是自动认的」。
- `can_runtime.h`：三路 RX 接入（CAN A 预取循环、CAN B 收帧、第三路 `p4CanDrainExtra`）。
  **独立于 profile**：换挡引擎在 setup mode 整个挂起（`automatic_shift/gear_shift_runtime.h:233`）、`vehicle_profile` 未定时 BODY 分支也不进（`can_runtime.h:612`），
  所以识别器必须挂在 CAN RX 上裸跑，只看 ID、不做任何 TX。
- `web_api.h`：`GET /api/profile/detect`、`POST /api/profile/detect/start`；`GET /api/profile/status` 新增 9 个自动识别字段；
  `POST /api/profile/select?source=auto` 只接受与识别结论一致的车型（不一致 409，避免前端乱填）。
- `dashboard_source.html`：首配页新增「自动识别车型」卡片（状态 + 置信度 + 说明 + 「重新识别」/「改用手选」），
  识别成功 → 预选车型并 6 秒倒计时自动保存重启；任何手动选择立即取消自动套用。

### 判定规则（保守）

1. 每条控制器取命中种类最多的角色：≥3 种、且比次强多 ≥2 才认；否则该线角色未知。
2. 平台代际：老/新证据只命中一侧且 ≥2 种才认；两侧都出现 → 未判定。
3. 接线：`CAN1=BODY` + `CAN3=PARTY` +（`CAN2=CHASSIS` 或未知）→ 标准接线；否则非标接线，不判定。
4. 结论 = 标准接线 ∧ 代际已认 → B/C 类；否则不给结论。
5. 自动套用（写 NVS）还需：置信度 ≥70、采样帧数 ≥200。

### 宿主测试（2026-12-22）

- 新增 `tools/host_tests/test_vehicle_detect_pure.cpp`：45 项 / 0 失败（老平台→B 类、新平台→C 类、老新冲突→不判定、
  非标接线→不判定、证据太少→不判定、角色打平→不判定、帧数不够→不自动套用、只接两路→仍算标准接线、转向证据只作佐证、非法总线号不污染统计）。
- 三份真实抓包接进回放（`runtime_harness.cpp` 的 `testVehicleDetectReplay`，按 **physical_bus** 喂入，让识别器自己认角色）：
  `door_open` 22843 帧、`live_autopark` 5820 帧、`live_p_to_d` 11640 帧 → 三份都认成 `CAN1=BODY / CAN2=CHASSIS / CAN3=PARTY`、
  `legacy=7 / v13=0` → `STANDARD_LEGACY`，置信度 100；回放 checks 83 + 29 + 47 = 159，0 失败。
- 全量：CAN scheduling guards 15/0、awaypark 195/0、blackbox 122/0、vehicle-detect 45/0、runtime 829/0、面板仿真 25 状态 0 失败、设置页 9 项 0 失败。

### 板端待验证

- `B20261222_192048_026_69aebfa89063-rev3-c5` 尚未刷板（交付时本机无 COM 口）。接上板子后：
  - `GET /api/profile/detect` 在本车（老款 3/Y）应返回 `className=STANDARD_LEGACY`、`autoEligible=true`、置信度 100；
  - 首配页自动预选 + 6 秒倒计时保存可用；点「改用手选」或手动点车型后不再自动覆盖；
  - 拔掉一路（只接两路）仍应判为标准接线；把三路接乱则应报「不判定」而不是乱套；
  - 熄火/车未 Ready 时应显示「等待总线流量…」，不产生结论。

### 测试包（车型自动识别一期）

- 已用 `B20261222_192048_026_69aebfa89063-rev3-c5` 重打 `release\P4-3CAN-ETH-WIFI-V2.0\` 与 `release\P4-3CAN-ETH-WIFI-V2.0.zip`（16,108,153 字节，sha256 `fbaaff85fc6117194d8626701e8cd9bcc8c6e603d7e7995506746350a381297e`）；包内「测试说明.txt」新增 P4 章节，「双引擎-上游基线流程说明.md」含本节。
- 说明书 PDF 已同步重出（15 页，新增「自动识别车型」卡片说明与 `/api/profile/detect`）。

## 第二十节 · 2026-12-24：0x331 休眠期补发门控（锁车后再上车车机连续重启）

### 结论：0x339 排除

- 固件里 0x339 只有**手动**一个发送点：`service_settings.h:89` `serviceModeTransmitOn()`；唯一入口
  `serviceSettingsEnter()` 只由 `POST /api/service-mode/enter`（面板「维修模式」按钮，`web_api.h:8211`）调用；
  状态全在 RAM、不落 NVS、12 s 过期、最多 24 帧。休眠 / 唤醒 / 上电路径都不发 0x339；
  `lighting/lighting_reference_pure.h` 的 0x339 只收不发。抓包里 CAN1(BODY) 的 0x339 是车端自身帧
  （`rx339B0/1/2` 增长正常；`txB0/1/2` 应恒为 0）。
- 休眠→唤醒自动补发的是 **0x331**：`can_runtime.h:1440-1461`（三路静默 5 s → 休眠；`anyFresh` → 唤醒并调
  `eapNrOnVehicleWake()`）、`can_runtime.h:1517-1523`（冷启被动等待恢复）；`eap_norestart.h:156` 立刻 10 帧 / 20 ms 补缓存 0x331。

### 发现并修复的缺陷：休眠期间仍在往车上灌 0x331

- `summon_state_pure.h:386` `summonV26CompatTickPure()`：0x280/0x118 静默超过 `PARKED_TIMEOUT_MS=5000` 后把
  `parked` **回落成 true**（兼容兜底），所以车已休眠时 `tlsscParkedIdleNow()`（`gateParked && !gateAPActive && !gateSummoning`）仍为真。
- 车睡着后原车 0x331 断流 >2 s，`eapNrTick()` 就会重新开窗，按 5×200 ms + 20×2 s + 15×5 s 最多 40 帧（约 116 s）
  往睡着的车总线上发 0x331 —— 板子常电时等于自己当唤醒源，车机可能被反复拉起 / 重启。
- 修复（`eap_norestart.h`）：
  - 新增 `eapNrVehicleAwake(now)`：任一 CAN 路（含第三路 `p4CanLastRxMs[p4CanBusExtra()]`）最近 1500 ms 收到过帧才算醒着；
  - `eapNrTick()` 在 P 档判定之前先判 `if (recoverySleeping || !eapNrVehicleAwake(now)) { 清窗口; return; }`，休眠/静默期间一帧不补；
    唤醒那一刻仍由 `eapNrOnVehicleWake()` 统一补 10 帧；
  - `GET /api/eap-norestart/stats` 新增 `sleeping`、`busAwake` 两个字段。
- 结构守卫：`tools/host_tests/check_can_priority.py` 增加 2 条源码级检查（门控存在、门控在 `canTxTwaiTransmit` 之前）。

### 构建与测试

- 构建：`B20261224_113322_019_9c825e602af7-rev3-c5`（app 1,629,632 B，app sha256 `a285bcb53ddfc79c28479d4e06b302ddccff7a098df86945ec20a119d40677fa`，
  merged sha256 `5e8d9660e2d3396f5d4bd76efb26be773120f95a3ef59dde4a31dc15a427d436`，elf sha256 `6fc845b939efef22ff0833f00a52783c0f4ba4c40880e0b12e536f1268876dc2`，
  ui sha256 `abdef1381487e767b856c82bb5e8861e93004a27dd03358094ae9fa1cf096545`）。
- 宿主测试：CAN scheduling guards 17/0、awaypark 195/0、blackbox 122/0、vehicle-detect 45/0、runtime 829/0、
  抓包回放 83+29+47=159/0、面板仿真 25 状态 0 失败、设置页 9 项 0 失败。
- 测试包：已用本构建重打 `release\P4-3CAN-ETH-WIFI-V2.0\` 与 `release\P4-3CAN-ETH-WIFI-V2.0.zip`（数见打包输出）。
- 待板端验证（尚未刷板）：锁车休眠后 `/api/eap-norestart/stats` 在 `sleeping=true`、`busAwake=false` 期间 `replayOk/replayFail` 不增长；
  唤醒瞬间 `wakePrimeCount` +1、`wakePrimeOk` +10；车机是否不再连续重启 2 次。另核对 `/api/service-mode/stats` 的 `txB0/1/2` 恒为 0。


## 第二十一节 · 2026-12-24 极限加固：0x331 唤醒 / 快铺 / 逐帧 / 等级

在第二十节（休眠期不补发）基础上，再把「车机启动读 0x331 时读不到补丁帧」的窗口压到代码极限：

1. **RX 入帧即唤醒**（`can_runtime.h`）：
   - 新增 `canWakeNotifySupervisor()`：`recoverySleeping && canSupervisorHandle` 时 `xTaskNotifyGive(canSupervisorHandle)`；
   - 三路 RX（`p4CanDrainExtra` / `canTaskNativeA` / `canTaskTwai`）每收到一帧调一次；
   - 监督任务收尾 `vTaskDelay(100ms)` 改 `ulTaskNotifyTake(pdTRUE, 100ms)`：休眠期来帧立刻跑下一轮，不再等 100 ms 轮询。
2. **唤醒/上电后 60 s 10 Hz 快铺**（`eap_norestart.h`）：
   - 新增 `EAP_NR_FAST_WINDOW_MS=60000` / `EAP_NR_FAST_PERIOD_MS=100` / `EAP_NR_FAST_MAX_FRAMES=600` 与 `eapNrFastUntilMs / eapNrFastSent`；
   - `eapNrBootPrime()` 与 `eapNrOnVehicleWake()` 成功补发后开启 60 s 快铺窗口；`eapNrTick()` 在休眠门控 → P 档 → `stockFresh` 让位之后，
     快铺窗口内按 100 ms 周期发缓存 0x331（≤600 帧），之后退回原 2 s / 5 s 稀疏保活；发帧抽成 `eapNrReplayOnce(now)` 共用；
   - `/api/eap-norestart/stats` 新增 `fastSent / fastLeftMs`。
3. **驻车逐帧改写，不再 0.5 s 限流**（`vehicle_logic.h` `doInjectTlsscRestore`）：
   - 删除 `TLssc_PARK_STOCK_GAP_MS / TLssc_PARK_MIN_PERIOD_MS` 限流分支：车每发一帧 0x331 立刻改一帧补发。
4. **缓存补发等级跟随「改写权益等级」**（`eapNrObserve331`）：
   - 由固定 `0x1B` 改为 `fsdHideGradeFor331()`，与 `doInjectTlsscRestore` 同源（默认 0x1B=FSD；选 0x12=EAP 时缓存一致）。

### 构建与测试

- 构建：`B20261224_115630_563_c2a4aaa2e3c7-rev3-c5`（app 1,630,032 B，app sha256 `c36d2d7061c15e46a2ce05b9eed425b50171105ca834ab54346defca4af0d2f4`，
  merged sha256 `e6c94056cc5963d4bae7269264e397a943dbe5b105ad9f278e2531c758b33ba7`，elf sha256 `eff220828003751e375943f0869c43352e39b8fd2a3b60540010c7b73fb89e6d`，
  ui sha256 `abdef1381487e767b856c82bb5e8861e93004a27dd03358094ae9fa1cf096545`）。
- 宿主测试：CAN scheduling guards 20/0、awaypark 195/0、blackbox 122/0、vehicle-detect 45/0、runtime 829/0、回放 159/0、面板仿真 25 状态 0 失败、设置页 9 项 0 失败。
- 测试包：已用本构建重打 `release\P4-3CAN-ETH-WIFI-V2.0\` 与 `release\P4-3CAN-ETH-WIFI-V2.0.zip`。
- 待板端验证（尚未刷板）：
  - 唤醒瞬间 `/api/eap-norestart/stats` 的 `wakePrimeCount` +1、`wakePrimeOk` +10；随后 `fastSent` 增长、`fastLeftMs` 从 60000 递减；
    车自己在发 0x331 时 `stockRx` 增长、快铺让位；60 s 后回到 `burst` 稀疏保活；车机是否不再连续重启。
  - 驻车时 `stockRx` 增 1 帧应对应一帧改写补发（抓包/TX 日志里 0x331 为 0x1B 补丁帧）。


## 第二十二节 · 2026-12-24 排查：转矩免打扰（NAG 扭矩回显 0x370）是否真发转矩帧

**结论：没有。当前固件在这台车（Model 3 Legacy，STANDARD_LEGACY，三路 A=BODY / B=CHASSIS / C=PARTY）上，
「NAG 提醒抑制」里的扭矩通道（方式「扭矩回显」和「扭矩+滚轮」的扭矩半边）一帧都没发出去，全部在软件层被 CAN3 发送白名单拦掉。**

**调用链（每一跳都有源码依据）**
1. `can_runtime.h:366 p4CanDrainExtra()` 读物理第三路（`p4CanBusExtra()` = `P4_PARTY`），`can_runtime.h:426` 调 `nagProcessNativeAFrame(frame)`；
   `can_runtime.h:618` 的原生 A 路（标准拓扑 = `P4_BODY`）调 `nagProcessNativeAFrame` 会在 `can_core.h:1826` 因 `rxf.bus != P4_PARTY` 直接返回。
2. `can_core.h:1824-2108` 在 Party 的 0x370 上做授权判定（`nagEligibilityReasonPure`：enabled / 开机 15 s / Party RX>1000 / 非自回声 / `ho<=1` / AP 有效且激活），
   通过后 `nagDecideInjection()` 生成 0x370 改写帧（byte2 低 4 位 + byte3 = 12 位扭矩原始值，`raw-2050` = 0.01 Nm；
   Mode A 0x8B6=+1.80 Nm，Mode B 轮换 +1.80/+1.50/−1.50/−1.80 Nm，Mode C 在 0x898~0x8B6 每 200 ms 走一步，Mode H 由人手事件引擎算；
   同时推进 byte6 低 4 位计数器、重算 byte7 校验 `sum(b0..b6)+0x73`、按需置 byte4 bit6）。
3. 发送走 `canTxNativeASend(&txf, ...)`，`txf = rxf` 保留了 `bus = P4_PARTY` → `p4_can.h:184 p4CanSendFrame()`，
   在 `p4_can.h:193-202` 命中标准拓扑（非 YL）CAN3 白名单 `p4CanPartyTxAllowedPure(false, party30a, testActive, testId, 0x370)`
   → 恒为 false（只放行 `party30a && 0x30A` 与诊断测试窗口 ID；`web_api.h:8048` 还显式拒绝测试窗口传 `0x370`）
   → 返回 `ESP_ERR_INVALID_STATE`，一帧都不进 TWAI，同时 `p4CanPartyTxBlockedCount++ / LastBlockedId=0x370`。
4. 该失败在 `can_core.h:2061-2094` 被记成 `nagTxFail++ / nagSendError++ / lastTxBlock=SEND_ERROR`，`injNm/injHo` 不会更新。

**板端实测证据（2026-12-20，文档第十四节）**：`/api/nag/config` 为 `enabled=true / method=2 (TORQUE+SCROLL) / mode=3 / targetId=0x370` 时，
`/api/nag/stats`：`txOk=19`（全部来自 TSL9 通道 `tsl9TxOk`）、`txFail=28852`、`nativeATxFailTotal=28852`、`lastTxBlock=SEND_ERROR`；
`/api/away-park/stats`：`partyTxBlocked=28852 / partyTxLastId=880 (0x370)`；系统 stats CAN3 `TxAccepted=0 / TxRejected=28852 / BusOffCount=0`。
另外 12-20 用测试接口往 CAN3 发孤立帧 0x7FE 一次即 `BUS_OFF`（第三路收发器发送通路硬件未修好），
所以即便放开白名单，当前这块 P4 3CAN 板的 CAN3 也发不出去。

**二次门控（在被白名单拦之前）**：`canUsbPassive()`（`can_usb_logger.h:18`，USB 日志被动模式）时 `can_runtime.h:426` 根本不调 torque 处理；
`canTxAdministrativeHold`（维护模式 / USB TX held）与 `nativeAReady / canTxBarrierState.freshMask` 也会让发送失败。

**哪些 NAG 通道是真发得出去的**：`method=1 TSL9` 与 `method=2` 的 TSL9 半边是可发的——
Model 3/Y Legacy 默认走 BODY 0x39B（`TSL9_LEGACY_ROUTE_DEFAULT_PURE`，`nagProcessTsl9NativeA` → BODY `canTxNativeASend` 不受 PARTY 白名单限制），
或选择 Chassis 0x399 时走 `can_runtime.h:849 nagProcessTsl9Twai399()` → `p4CanSendB`（CHASSIS，同样不受白名单限制）。
所以「扭矩回显」方式下实际什么都不发；「扭矩+滚轮」方式下只有 TSL9/0x399（或 0x39B）的拿手检测位改写与滚轮动作在发，扭矩 0x370 仍被拦。

**界面误导点**：`vehicle_profile.h:102 vehicleProfileNagTorqueSupported()` 对任何有效车型/拓扑都返回 true，
所以面板（`dashboard_source.html:2694-2697`）在这台车上照常亮着「扭矩回显」「扭矩+滚轮」按钮且 `feat.nagTorqueSupported=true`，没有任何"实际发不出去"的提示。
`/api/nag/stats` 里的 `torque` 字段是**原车 0x370 解出来的实时扭矩**（不是注入值），`injNm` 才是最近一次发送成功的注入扭矩（被拦时永远不变＝0），别被 `torque` 的非零读数误导。

**若要让它真发（未做，待决策）**：①先用 `POST /api/system/can3-tx-test` 验证 CAN3 TX 是否已修好（`result=OK` 且 `busOffDelta=0`）；
②再在 `can_party_tx_whitelist_pure.h` / `p4_can.h` 为 `0x370` 开 NAG 专用放行并带 bus-off 自动降级（参照 `awayParkParty30aDegraded` 的做法），改完需重编重测。
本轮为排查，未改任何固件/面板代码。


## 第二十三节 · 2026-12-24 NAG 扭矩回显 0x370 放行（CAN3 硬件已修复）+ bus-off 自动降级（已被第二十四节完全放开取代）

**背景**：第二十二节排查结论是标准拓扑下 NAG 扭矩回显 0x370 全部被 CAN3 发送白名单拦掉、一帧未发。用户随后确认 CAN3 发送硬件已修好，
要求改成真的发。

**改动**
1. `can_party_tx_whitelist_pure.h`：`p4CanPartyTxAllowedPure(isYl, allow30a, allowNag370, testActive, testId, stdId)`，标准拓扑新增
   `allowNag370 && stdId == 0x370u` 放行；YL 仍整体放行。
2. `p4_can.h`：新增 `p4CanPartyTxAllowNag370`（NAG 请求）/ `p4CanPartyTxNag370Degraded`（本开机降级）/ `p4CanPartyTxNag370ProbeMark` /
   `ProbeArmed` 与 `p4CanPartyTxNag370CheckDegrade() / ProbeArm()`。`p4CanSendFrame()` 在 `bus == P4_PARTY` 时：
   0x370 先 `CheckDegrade()`（armed 且 `p4CanBusOffCount[P4_PARTY]` 相对基线增长 → `Degraded=true`、disarm），
   白名单传 `p4CanPartyTxAllowNag370 && !p4CanPartyTxNag370Degraded`；通过后 0x370 调 `ProbeArm()` 记当前 busOff 基线（再交给 twai_transmit_v2）。
3. `can_core.h`：新增 `nagParty370AllowSync(const NagConfig &c)`：`want = c.enabled && nagMethodUsesTorquePure(method) && activeProfileNagTorqueSupported()`；
   want=true → `p4CanPartyTxAllowNag370 = true`；want=false → 置 false 并清 `Degraded/ProbeArmed`（下次再开扭矩允许重新探测一次）。
   调用点：`nagCfgCommit()`（所有 HTTP 配置写入都经此，含 enabled/method/mode/reset）、`nagCfgLoadSafeDefaults()`、`nagCfgLoad()` 的三个退出点。
4. `web_api.h`：`/api/nag/stats` 新增 `torquePartyAllowed / torquePartyDegraded`；`httpCan3TxTestStatus()`（GET /api/system/can3-tx-test）
   新增 `whitelistAllowNag370 / whitelistNag370Degraded`。
5. `dashboard_source.html`：`#nagTorqueOnly` 内 HANDSON 率行后新增 `<div class="kv"><span>CAN3 扭矩帧 0x370</span><b id="nagTorqueParty">—</b></div>`；
   JS 刷新处 `txt('nagTorqueParty', ns.torquePartyDegraded ? '已降级（CAN3 掉线保护）' : (ns.torquePartyAllowed ? '已放行 · 0x370' : '未启用'))`。
6. 测试：`tools/host_tests/runtime_harness.cpp` `testPartyTxWhitelistPure()` 改 6 参数并新增 3 条（allowNag370 放 0x370、不放 0x371、不借道 0x30A）；
   `tools/host_tests/check_can_priority.py` 新增 5 条守卫（白名单含 `allowNag370 && stdId == 0x370u`、传参含 `!Degraded`、CheckDegrade 在
   `p4CanPartyTxAllowedPure(` 之前、ProbeArm 在其之后、`nagParty370AllowSync(normalized);`/`(nagCfg);` 存在），守卫总数 25。

**宿主动测**：CAN guards 25/0、awaypark 195/0、blackbox 122/0、vehicle-detect 45/0、runtime 832/0、replay 83+29+47=159/0、
面板仿真 25 状态 0 失败、设置页 9 项 0 失败（日志 `build\_host_tests_nag370.log`）。

**构建**：`B20261224_175834_526_4e08732f4c30-rev3-c5`（app 1,630,608 B，app SHA-256 `f59eb9d5bd3db4437c0f726b06e17121d947a0ef398d63555f5f7e5ea16bb603`，merged SHA-256 `805dfadb5c84f1f8e5c7716136cc94d302526db577424ce630ae52cb699ffc85`，
elf SHA-256 `d66f8854319752c3eba3d26a86649b1f64e2ccddff4688542a3dd575d67d9e3c`，ui SHA-256 `dd85e4d9ac06f111415acd92d86fa271b52d109b6ac24fa54122e1e54200dab1`，source SHA-256 `4e08732f4c3039ecc387b1b3420375c65aef74c25beac1076527241421a4efe4`；日志 `build\_nag370_build.log`）。

**测试包**：`release\P4-3CAN-ETH-WIFI-V2.0\` 与 `release\P4-3CAN-ETH-WIFI-V2.0.zip`（16,117,582 字节，sha256 `d869d588286639edfbfdd934e69c93df15867d303bedd657cc6deb1d3e642a48`）；
`build/make_v2_pkg.ps1` 内「测试说明.txt」新增 `【2026-12-24 更新（NAG 扭矩回显 0x370 放行 · CAN3 硬件已修复）】`、
白名单第 3 条改写、`ETH-M 板 CAN3 发一帧即 bus-off` 已知项改为「硬件已修复」并追加 NAG 扭矩验证项。

**行为说明 / 风险**
- 放行后 0x370 由 NAG 原逻辑在每个 Party 0x370 收帧后立刻回发 1 帧（约 40 Hz，载荷按 Mode A/B/C/H 改写，含 rolling counter 与校验）。
- 因 CAN3 硬件曾出问题，保留自动降级：若 0x370 发送导致 CAN3 busOff 计数增长，下一次 0x370 发送前即停发（面板显示「已降级」，
  `partyTxBlocked`/`partyTxLastId=0x370` 重新开始计数），直到关掉/切换 NAG 方式再开（或重启）才重新探测。
- 其它 PARTY 帧仍默认拒绝（只放 0x30A/测试 ID/0x370 三类）。

**待办（板端，尚未刷板）**：刷入后用 `/api/nag/config` 确认为 `enabled=true` 且 `method=0/2`；AP 激活、`ho<=1` 时看
`/api/nag/stats`：`torquePartyAllowed=true`、`txOk` 增长、`sendError` 不涨、`lastTxBlock` 非 SEND_ERROR；
`/api/away-park/stats`：`partyTxBlocked` 不涨、`partyTxLastId` 不再是 880；`/api/system/stats`：CAN3 `TxAccepted` 增长、`BusOffCount` 不涨。


## 第二十四节 · 2026-12-24 扭矩回显 0x370 白名单完全放开（取代第二十三节）

用户要求「完全放开扭矩的白名单限制」。本轮把上一节「按 NAG 配置 + bus-off 降级」的条件放行全部撤掉，改为标准拓扑白名单无条件放行 0x370：

1. `can_party_tx_whitelist_pure.h`：`p4CanPartyTxAllowedPure(isYl, allow30a, testActive, testId, stdId)`，标准拓扑新增
   `if (stdId == 0x370u) return true;`（无 allowNag370 参数）；YL 仍整体放行；0x30A/测试窗口两条例外不变。
2. `p4_can.h`：删除 `p4CanPartyTxAllowNag370 / p4CanPartyTxNag370Degraded / p4CanPartyTxNag370ProbeMark / ProbeArmed` 与
   `p4CanPartyTxNag370CheckDegrade()/ProbeArm()`；`p4CanSendFrame()` 白名单判定恢复 5 参数调用（`bus==P4_PARTY` 时 0x370 直接过，不再记 busOff 基线/降级）。
3. `can_core.h`：删除 `nagParty370AllowSync()` 与 `nagCfgCommit`/`nagCfgLoadSafeDefaults`/`nagCfgLoad` 里的 4 处调用。
4. `web_api.h`：删除 `/api/nag/stats` 的 `torquePartyAllowed/torquePartyDegraded` 与 `httpCan3TxTestStatus` 的 `whitelistAllowNag370/whitelistNag370Degraded`。
5. `dashboard_source.html`：删除 `#nagTorqueOnly` 里的「CAN3 扭矩帧 0x370」行与对应 JS 行。
6. 测试：`runtime_harness.cpp` `testPartyTxWhitelistPure()` 改回 5 参数：YL 放行、标准拓扑 0x370 永远放行（与 party30a 无关）、0x371 仍拦、
   party30a 只管 0x30A、测试窗口只放 testId（用 0x7FD 做反例）；`check_can_priority.py` 替换为 3 条守卫
   （`if (stdId == 0x370u) return true;` 且无 `allowNag370`；p4_can 无 `p4CanPartyTxAllowNag370/p4CanPartyTxNag370Degraded`；can_core 无 `nagParty370AllowSync`），总数 23。

**宿主动测**：guards 23/0、awaypark 195/0、blackbox 122/0、vehicle-detect 45/0、runtime 830/0、replay 83+29+47=159/0、面板仿真 25 状态 0 失败、设置页 9 项 0 失败（日志 `build\_host_tests_nag370_fullopen.log`）。

**构建**：`B20261224_180715_150_3ecc7923fecf-rev3-c5`（app 1,630,032 B，app SHA-256 `f2657da98e647eb254351007db464f5c2c4cf676975669e3e66ffcd9a0e65628`，merged SHA-256 `c63de53c66218320902e88132f11537b616e37ffd0e844ddbd816b908a453e3d`，elf SHA-256 `1cce1570c9c1232ee72344eb21edcc3c9516e2bd8ccf76c4570557fd9fd31df4`，ui SHA-256 `abdef1381487e767b856c82bb5e8861e93004a27dd03358094ae9fa1cf096545`，source SHA-256 `3ecc7923fecf2ce8be167c3c0e9ba3314a460a8d7e120070b087067941effbd4`；日志 `build\_nag370_fullopen_build.log`）。

**测试包**：`release\P4-3CAN-ETH-WIFI-V2.0\` 与 `release\P4-3CAN-ETH-WIFI-V2.0.zip`（16,118,776 字节，sha256 `1ca01c4aacb74c3dd75d3b541cc51fba8926cf84b646134124d55d711f68b815`）；`build/make_v2_pkg.ps1` 的测试说明同步改为完全放开版。

**进了白名单之后还有哪些东西会挡住 0x370 发送（排查/实测对照用）**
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

**风险**：撤掉 bus-off 降级后，若 0x370 发送再次把 CAN3 打掉线不会自动停发（会持续 SEND_ERROR 并触发 CAN 恢复流程）；需要恢复保护就在面板关闭 NAG 或刷回带降级构建。

**待办（板端）**：尚未刷板。刷入后依次看 `/api/nag/stats`（txOk/sendError/lastTxBlock，及 skip* 计数判断卡在 NAG 哪个判定）、
`/api/away-park/stats`（partyTxBlocked/partyTxLastId 是否仍涨）、`/api/system/stats`（CAN3 TxAccepted/BusOffCount、can 三路 online）。


## 第二十五节 · 2026-12-24 发送限制全量清查（调查，不改固件；其中 CAN3 白名单部分已被第二十六节取消）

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

### 4. 卡在哪一层怎么查

- `/api/nag/stats`：`skip*` 定位 NAG 侧；`lastTxBlock/txFail` 定位 TX 链路（拒绝原因枚举 `NATIVE_A_TX_*` 见 `runtime_gate_pure.h:100-108`：INVALID_MSG / MUTEX_BUSY / NATIVE_A_NOT_READY / EPOCH_MISMATCH / FRESH_MASK / SEND_ERROR）。
- `/api/away-park/stats`：`partyTxBlocked` / `partyTxLastId` 看 CAN3 白名单。
- `/api/system/stats`：三路 online、TxAccepted/TxRejected/BusOffCount、控制器 LISTEN_ONLY/NORMAL。
- `/api/eap-norestart` 与各功能状态接口的 replay/skip/block 计数。


## 第二十六节 · 2026-12-25 CAN3(PARTY) 发送白名单整体删除（取代第二十四/二十五节的 CAN3 白名单部分）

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

## 第二十七节 · 2026-12-25 新增 C6 无线板固件变体 rev3（三块板兼容）

- **背景**：V2.0 仅带 `firmware\rev3-c5`（ETH-M + WIFI6-DB 的 C5 板）；用户接上 C6 芯片无线板后核对：`rev3-c5` 的
  `transport_drv_c5.o` 把 esp_hosted 期望交换成 C5（chip id 23），C6（id 13）命中不匹配分支
  （`Identified slave [esp32c6] != Expected [esp32c5]` → 断言重启），单份 `app.bin` 链接期只能选一种校验 → 需另编 `rev3`。
- **兼容性**：
  | 板型 | rev3-c5（`B20261225_091126_366_88940a95ff30-rev3-c5`） | rev3（`B20261225_100712_193_88940a95ff30-rev3`） |
  | --- | --- | --- |
  | ESP32-P4-ETH-M | ✔ | ✔ |
  | WIFI6-DB（ESP32-C5） | ✔ | ✘ |
  | 无线板（ESP32-C6） | ✘ | ✔ |
- **构建**：`build.ps1 -SiliconRevision rev3`（默认 `-HostedSlave c6`，原厂 esp_hosted，不链接 c5 补丁对象；仍带 `--wrap=esp_hosted_sdio_set_config`）
  → `build\local\rev3\`，`B20261225_100712_193_88940a95ff30-rev3`，app SHA-256 `5994f3b8126a81e75dfe0bddbbbe551eb55f349eca29f70595e47d0c919520cd`，merged SHA-256 `838afda74b8b73c379decb3a78636e7a321d29cd9d850d3b0e8e3e9e1563e492`，
  source SHA-256 `88940a95ff30fbe7c01142dd33256af46022bcc3d4ce2043e65da071e760d269`（与 rev3-c5 同源 `88940a95ff30fbe7c01142dd33256af46022bcc3d4ce2043e65da071e760d269`）。
- **打包**（`build/make_v2_pkg.ps1`）：新增 `firmware\rev3\`（app/merged/bootloader/partitions + build-info.json），校验 `*-rev3` 与 V2.0；
  `$note` 更新适用硬件（三块板）、双固件选型、一键刷机命令（`-Variant c6` / `flash.py --variant rev3`）、
  「2026-12-25 新增 C6 无线板固件 rev3」段与 C6 未实测提示；测试包 zip 重新生成（见 README 第十九节）。
- **一键刷机**（`tools/flash_auto.ps1`）：新增 `-Variant c5|c6`（默认 c5）；c6 刷 `firmware\rev3\merged.bin`；提示按变体显示 C5/C6；
  刷后提示热点名改为 `JIANG-P4-3can`。
- **验证**：rev3 变体编译成功；宿主测试同源沿用（全过）。**C6 板未上板实测**（当前电脑无 ESP32 串口设备），
  刷后核对 `[BOARD] hosted probe OK: target=esp32c6 -> WIFI-C6` 与 `/api/system/board` 的 `board=WIFI-C6`。

---

## 第二十八节 · 2026-12-25 离车泊入转为正式功能（去掉「实验」标注）

- **要求**：用户「离车泊入功能不再是试验，请改为正式的」——只去文案里的「实验」字样，逻辑不动。
- **面板**（`dashboard_source.html`，保持 CRLF 无 BOM）4 处：
  入口卡片标题与独立页标题 `离车泊入（实验）` → `离车泊入`；独立页副标题改为「独立控制页 · 自动泊车流程」；
  `aria-label="实验授权"` → `aria-label="离车泊入授权"`；`frame:'离车泊入（实验）'` → `frame:'离车泊入'`。
  页面「安全提醒：…只在封闭场地测试，人站车外…」原文保留。
- **文档**：README 第三节·五入口说明去掉「（实验）」；`build/make_v2_pkg.ps1` 的 `$note` 新增「离车泊入转为正式功能」段。
- **未改动**：`away_park` 状态机/注入/还原、`/api/away-park/*` 接口、NVS 键、默认值、安全门控（本来就无 lab 门控，只靠总开关授权）。
- **验证**：宿主测试全过（`build\_host_tests_away_formal.log`：guards 23/0、awaypark 195/0、blackbox 122/0、vehicle-detect 45/0、
  runtime 812/0、replay 159/0、面板 25 状态 0 失败、设置 9 项 0 失败）；dashboard gzip 79,600 B。
- **构建**（双变体同源 `24991d545eb3e40e1bc2b4e4493b9d4c8e0954d737b1737c4b9ac61f88acfdc8`）：
  `B20261225_160025_657_24991d545eb3-rev3-c5`（app 1,629,120 B，app SHA-256 `3c7ec1cab4e6ebd69d81577fa484b69b14542c8411865ef5ba817c0d51ab0510`，
  merged SHA-256 `7ad1369bddd5d667e197e85cba3f6710550d54a01217f301e7e1c21238a51299`）与
  `B20261225_160233_275_24991d545eb3-rev3`（app 1,629,088 B，app SHA-256 `b210c8179dd3c4a114f93b9b4ccba5d74a7bf40929d07c0db45253a61dd00aa6`，
  merged SHA-256 `486680ad0cdbfdf6d2bbf41c93cb796d4d718feca21f787d13777f926353e4ae`）。
- **测试包**：zip 重新生成（见 README 第二十节）。**未刷板**。

---

## 第二十九节 · 2026-12-25 离车泊入完成后不再自动取消授权（自动 P 档复位保留总开关）

- **要求**：用户「改成保留授权」——泊入完成 / 车辆自动挂 P 档复位不再关总开关授权。
- **代码**（`vehicle_logic.h`，保持 CRLF）：`awayParkVehicleParkedResetLocked()` 里
  `awayParkClearToIdleLocked(now, true)` → `awayParkClearToIdleLocked(now)`；原因码 13、`autoParkResetCount / autoResetCount` 计数、
  停注入、排还原、清会话状态、`triggerBlocked=false` 全部保留；`needRearm=true` 防条件未释放时立即重复触发
  （`AP_RESTORE_PENDING` 期间 `awayParkStartBlockLocked()` 返回 BUSY）。
- **不变**：失败自动复位 `awayParkFailAndResetLocked()`（原因码 5/6/7/12、ARMED 超时、连续注入失败 ≥5）仍关闭授权并落盘 `apEnabled=false`；
  `parked → DONE` 8 秒自动回 IDLE 原本就不关授权，两条正常完成路径现在行为一致（授权保留）。
- **测试**（`tools/host_tests/runtime_harness.cpp`）：`resetAll()` 清 `awayParkAutoDisablePersistPending`；
  新增 `testAutoParkResetKeepsAuthorization20261225()`：自动 P 复位后 `phase=idle / reason=13 / 计数+1 / enabled=true / 未落盘 / 注入停`，
  条件重新满足自动进下一轮 `WAIT_EXIT`；120 秒超时失败复位仍 `!awayParkEnabled` 且置落盘待处理。
- **面板**：无改动；自动 P 复位后显示「流程已自动复位 — 请重新确认车位」，总开关保持打开。
- **验证**：宿主测试全过（`build\_host_tests_away_keep_auth.log`：guards 23/0、awaypark 195/0、blackbox 122/0、vehicle-detect 45/0、
  runtime 837/0、replay 159/0、面板 25 状态 0 失败、设置 9 项 0 失败）；dashboard gzip 79,600 B。
- **构建**（双变体同源 `d87e533bc59aaa70afb0a308f07da66423aa7a7c505ecfd709662455b243922f`）：
  `B20261225_161657_525_d87e533bc59a-rev3-c5`（app 1,629,120 B，app SHA-256 `a629e1478ed8e110d6f86c4dc153cb5a92294bdd848dd2e6a64df6aaa1e706a5`，merged SHA-256 `64348bc8dee23ffa7225e8e72003a758fb360825d42564ced807fcb3494378c9`）与
  `B20261225_161925_538_d87e533bc59a-rev3`（app 1,629,088 B，app SHA-256 `a383e8d5da40a6c95aac5cfa5431efed2b04cffc33519e7d37efe708f6ec6443`，merged SHA-256 `268dbc89e1ef51e6a485dee7ac28a769f4ae19ece6969000489625f947e0186e`）。
- **测试包**：zip 重新生成（见 README 第二十一节）。**未刷板**。

---

## 第三十节 · 2026-12-25 离车泊入失败自动复位不再关闭授权（所有自动复位保留授权）· 一键刷机三选一 · 引脚保存校验

- **要求**：用户「修复离车泊入失败自动复位不再关授权，打包一份完整的 C5 及 C6 固件，用一键刷机 BAT 去兼容是刷 C5 还是 C6 还是 ETH」。
- **代码**（`vehicle_logic.h`，保持 CRLF）：`awayParkClearToIdleLocked(uint32_t now)` 去掉 `disableAuthorize` 参数与关授权分支；
  `awayParkFailAndResetLocked()` → `awayParkClearToIdleLocked(now)`；失败复位仍停注入/排还原/清状态/回 IDLE、原因码不变，
  但不再关 `awayParkEnabled`、不再置 `awayParkAutoDisablePersistPending`、不写 NVS `apEnabled=false`；置 `awayParkNeedRearm=true`
  等条件释放或用户重新确认车位/开始后再触发；只有手动关总开关（`awayParkEnabledApply(false)`）才关授权。
- **面板**（`dashboard_source.html`，CRLF）：去掉失败后「关闭授权 / 需重新授权」文案，`!enabled` 统一显示「先打开离车泊入总开关」；
  `needRearm` 文案补充「授权保持打开」。
- **测试**：`runtime_harness.cpp` 6 处失败复位断言改为保留授权（851/0，+14 条）；`_sim_ui.py` 26 状态（含失败复位保留授权的 needRearm 状态）。
- **一键刷机**：`flash_auto.ps1` 菜单选 1=C5（rev3-c5）/ 2=C6（rev3）/ 3=ETH-M（rev3），支持位置参数 c5|c6|eth、`-Variant`、`-Port`；
  `flash.py` 增 `--variant eth`（=rev3）；`make_v2_pkg.ps1` 说明同步。
- **引脚保存**：`web_api.h::httpCanGpioSet` 分项报错（重复点名两路 / 本板型不可用 / 超范围）；面板实时重复提示 + 保存拦截 +
  `allowedPins` 动态显示 + 默认值不再硬编码 C6；`tools/host_tests/check_pins.cjs` 26 项。
- **验证**：宿主测试全过（`build\_host_tests_away_fail_keep_auth.log`：guards 23/0、awaypark 195/0、blackbox 122/0、vehicle-detect 45/0、
  runtime 851/0、replay 159/0、面板 26 状态、设置 9 项、引脚 26 项）；dashboard gzip 80,165 B。
- **构建**（双变体同源 `0ff4c0c13d48f34a9813998a8e1a0506c30963e98c18bd3877116db8bd3e78bb`）：`B20261225_231416_992_0ff4c0c13d48-rev3-c5`（app 1,630,336 B，app SHA-256 `0b2c4df2b736a3992f00f1dcf6a4c560599dd013f627ccfb2f7f0d5fefc5f3c2`，merged SHA-256 `dc6fde942169f67e83ea8598792a07994b97507653de6fedbb10c57a8270a09c`）与
  `B20261225_231604_895_0ff4c0c13d48-rev3`（app 1,630,320 B，app SHA-256 `42785b5354537fb4a4defd877641fbdf7c18000a12546a8aae3f095de2a39a0f`，merged SHA-256 `34ed3e2382110cc542e5f4527e083b225fa4128dc21dce52c964d310829fc5cd`）。
- **测试包**：zip 重新生成（见 README 第二十二节）。**未刷板**。

---

## 第三十一节 · 2026-12-26 全关后倒计时可自定义（3–60 秒，默认 20 秒）· C5 Wi-Fi OTA 小升级包

- **要求**：用户「离车泊入『车门全关后倒计时』固定 20 秒太长，开放到界面自定义秒数，最低 3 秒最高 60 秒」，并要一个「可通过 Wi-Fi 直接刷入的小升级包」。
- **常量**（`away_park_pure.h`，CRLF）：`AWAY_PARK_COUNTDOWN_MIN_SEC_PURE = 3u`、`AWAY_PARK_COUNTDOWN_MAX_SEC_PURE = 60u`、
  `AWAY_PARK_COUNTDOWN_DEFAULT_SEC_PURE = 20u`、`awayParkCountdownSecValidPure(uint8_t)`；原 `AWAY_PARK_COUNTDOWN_MS_PURE = 20000u` 保留。
- **代码**（`vehicle_logic.h`，CRLF）：新增 `awayParkCountdownSec`（volatile uint8_t，默认 20）与 `awayParkCountdownSecSet(uint8_t)`
  （范围校验 → NVS `features/apCdSec` putUChar → 成功后更新内存）；`awayParkTick()` COUNTDOWN 进入时用
  `now + awayParkCountdownSec * 1000`；`featureCfgLoad()` 加载 `apCdSec`（越界忽略）。改值只影响下一次进入倒计时。
- **接口**（`web_api.h`，CRLF）：stats 新增 `countdownSec / countdownMs / countdownMinSec / countdownMaxSec`；
  `POST /api/away-park/config?countdownSec=N`：非数字/越界（允许 3–60）返回 400「倒计时秒数必须在 3-60 秒之间」、不改配置；
  NVS 保存失败 503；成功 200 + 新 stats。
- **面板**（`dashboard_source.html`，CRLF）：离车泊入页新增「全关后倒计时」区块（`apCdRange` range 3–60 + `apCdVal` 当前秒数），
  松手 change 保存；区间取自 stats；页面 4 处写死的「20 秒」文案与倒计时 `total` 改为按 `countdownSec / countdownMs` 动态显示；
  步骤条第 5 步与自动流程第 4 条改通用文案。
- **测试**：`test_away_park_pure.cpp` +10 条；`runtime_harness.cpp` +54 条（`testAwayParkCountdownConfig20261226`：默认值、stats 字段、
  9 组非法输入 400、3 秒全流程 2999/3000 边界进 BEGIN、倒计时中改值不影响本轮、60 秒上限、NVS 落盘 `g_nvsCdSec`）；
  `_sim_ui.py` 加 `countdownSec=5` / `countdownSec=60` 两状态（共 28）。
- **验证**：宿主测试全过（`build\_host_tests_away_countdown.log`：guards 23/0、awaypark 205/0、blackbox 122/0、vehicle-detect 45/0、
  runtime 905/0、replay 159/0、面板 28 状态、设置 9 项、引脚 26 项）；dashboard gzip 80,859 B。
- **构建**（仅 C5，`rev3-c5`，source `b7358f1a34cb3e725bf09c613359360f5a0c75d4a901ffd7df3fa74488c870c7`）：`B20261226_151600_082_b7358f1a34cb-rev3-c5`（app 1,631,632 B，
  app SHA-256 `8cab62d38ed09b86bd8a0043f35c06f9db0b70e7683d1312493ad4c406755e78`，merged SHA-256 `04e18cfbfd44bb3418636b27e2e5c7673b9c277b600c74f8417607ec60d25b20`）。
- **OTA 小包**：`release\P4-3CAN-OTA-C5-B20261226_151600_082_b7358f1a34cb\P4-3CAN-OTA-C5-B20261226_151600_082_b7358f1a34cb.bin`（app 分区镜像，手机连热点在设置页「固件 · OTA 更新」上传 `/update`，只刷程序区保留 NVS）。
  完整包 `P4-3CAN-ETH-WIFI-V2.0.zip` 未重打（C6 rev3 未重编）。**未刷板**。

---

## 第三十二节 · 2026-12-27 0x331 唤醒补发对齐上游（VH 屏障 / 回显成功才让位 / 独立唤醒边沿 / stats JSON 修复）

- **要求**：用户「已经插上了 C5 板子，休眠后再开机还是会重启两次」→ 对照上游 `P4can-universal-noreboot-plus/tlssc_norestart.h`
  与 `NO_REBOOT.md` 找移植缺口。
- **`vehicle_logic.h`（CRLF）**：新增 `static volatile bool tlsscRestoreLastEchoOk = false;`；`doInjectTlsscRestore()`：
  `patched0 == src.data[0]` → `EchoOk=true`；`!twaiNonSummonAdmissionOpen()` → `EchoOk=false`；
  发送由 `canTxTwaiTransmit(&out, txEpoch)`（BOTH 新鲜）改为
  `canTxTwaiTransmitWithMaskTagged(&out, txEpoch, CAN_TX_FRESH_VH, CAN_TX_TRACE_SOURCE_TLSSC)`，`EchoOk = (err == ESP_OK)`。
- **`eap_norestart.h`（CRLF）**：新增 `eapNrBusSlept` / `eapNrLastWakeMs`；`eapNrOnVehicleWake()` 顶部 1.5 s 去重
  （`eapNrLastWakeMs`）；`eapNrReplayOnce()` 同样改 `CAN_TX_FRESH_VH`；`eapNrTick()`：
  `if (!awake) eapNrBusSlept = true;`、`if (eapNrBusSlept) { eapNrBusSlept=false; eapNrOnVehicleWake(); }`、
  `if (stockFresh && tlsscRestoreLastEchoOk) {...让位}`；`eapNrJson()` 修 `"busAwake":true","stockRx"` 多引号并新增 `echoOk`。
- **测试**：宿主测试全过（`build\_host_tests_eap_wakefix.log`）：guards 23/0、awaypark 205/0、blackbox 122/0、vehicle-detect 45/0、
  runtime 905/0、replay 159/0、面板 28 状态、设置 9 项、引脚 26 项；面板/纯逻辑测试用例数不变（本轮只改 eap 链路与 TLSSC 回发）。
- **构建**（仅 C5）：`B20261226_185021_600_4273285ec990-rev3-c5`（source `4273285ec990…`，app 1,631,824 B，
  app SHA-256 `adaf5b97b9c922ba35218c7130952f8dedf2d8534a49fdb49b356a974b074c1d`，merged SHA-256 `e66ac2ce5ab01c5b1381349c4634ca77ccc90592b45aed17aa2791fc7c183101`）。
- **OTA 小包**：`release\P4-3CAN-OTA-C5-B20261226_185021_600_4273285ec990\`（只刷程序区，保留 NVS）。完整包未重打（C6 未重编）。**未刷板**。

---

## 第三十三节 · 2026-12-27 0x331 冷启动抢跑（USB 供电每次上车的首帧提前发出）

- **要求**：用户「就是冷启动的那一轮 请修复，至少从 2 次改为 1 次」。场景：车机 `2026.26.300.12`、车内 USB 口供电
  （休眠断电 → 每次上车板子与车机 MCU 同时冷启动）、板子跑 12-26 `151600` 构建，每次上车重启 2 次。
- **`eap_norestart.h`（CRLF）**：`eapNrBootPrime()` 成功分支首帧加 `if (sent == 0) bootCaptureMarkOnce(&bootCapEapPrimeMs);`；
  新增 `eapNrEarlyFeatureGate()`（profile 支持 + 只读 `features` 命名空间 `cfg3282` blob[14] bytes[2]/bytes[4] 或旧键
  `banned`/`tlRestore`，`banDefV1`/`tlRestoreDefV1` 未打标默认开启，fail-closed）与 `eapNrEarlyColdBootPrime()`
  （`eapNrBootPrimeDone` / `canTxAdministrativeHold` / `canUsbPassive()` 早退 → 门控 → `eapNrLoad()` →
  `eapNrEnabled && eapNrFrameValid && activeCanBIsChassis()` → 先落 `bannedCar=true; tlsscRestoreEnabled=true;` →
  未装则 `p4CanInstall(p4CanBusB(), canUsbPassive(), TWAI_TX_QUEUE_LEN)` → `twaiReady = p4CanOnline[p4CanBusB()]` → `eapNrBootPrime()`）。
- **`.ino`（CRLF）**：`Vehicle Profile=…` 打印后插入 `p4CanGpioLoadAtBoot(); eapNrEarlyColdBootPrime();`；三路安装循环改为
  `p4CanHandles[bus] ? p4CanOnline[bus] : p4CanInstall(...)`，避免 CAN B 已抢跑装好后重复 install 返回 false 触发
  `restartP4CanSafely()` 重启循环。保留 `eapNrBootPrime()` 仍在 `recoveryStartCanTasks()` 之前的守卫。
- **`can_core.h`（CRLF）**：`bootCapFirstVh249Ms` 后新增 `static volatile uint32_t bootCapEapPrimeMs = BOOT_CAPTURE_UNSET;`。
- **`web_api.h`（CRLF）**：`bootCaptureToCsv()` 拷贝 `eapPrime = bootCapEapPrimeMs`，在 `FIRST_CAN_B_ANY` 行后新增
  `EAP_NR_0x331_PRIME`（detail=`cached 0x331 boot replay (first frame sent)`）。
- **测试**：宿主测试全过（`build\_host_tests_eap_coldboot.log`）：guards 23/0、awaypark 205/0、blackbox 122/0、
  vehicle-detect 45/0、runtime 905/0、replay 159/0、面板 28 状态、设置 9 项、引脚 26 项；面板未改。
- **构建**（仅 C5）：`B20261226_191131_517_7fff29b7b92a-rev3-c5`（source `7fff29b7b92a…`，app 1,632,576 B，
  app SHA-256 `240ac48a2986e6640eae4c7a6fb9ea972ebc3503c719f9066711847db0bb2b8c`，
  merged SHA-256 `f90f9d44b50db5a5372c5bc9a695b9804b21cdcc16d7adceb845aca9ca4521f9`）。
- **OTA 小包**：`release\P4-3CAN-OTA-C5-B20261226_191131_517_7fff29b7b92a\`（只刷程序区，保留 NVS）。完整包未重打（C6 未重编）。**未刷板**。

---

## 第三十四节 · 2026-12-27 蓝牙独立于热点（热点失败也能 BLE 全量控制）+ 热点后台重试 + 蓝牙控制页

- **要求**：用户「1、通过蓝牙要能完全控制，现在有个问题，wifi 总是拉不起来网页，是否可以通过蓝牙解决。
  2、直接编译完整大包通过 USB 刷进去」；随后「不需要编译 C6 只需要编译 C5」。
- **`p4_network.h`（CRLF）**：新增 `static volatile uint32_t p4NetworkWifiStartedAtMs = 0;`；`p4NetworkBeginWifi()` 在
  `p4NetworkWifiStarted = true;` 后记 `p4NetworkWifiStartedAtMs = millis() ?: 1u;`；`p4NetworkAllowsBle()` 改为
  `__atomic_load_n(&p4NetworkApStarted, …) || (wifiStarted && millis()-wifiStartedAt >= 8000)`。
- **`ble_api.h`（LF）**：`p4BleApiTask` 开头等待 `p4NetworkAllowsBle()` 的循环加 15 s 兜底（超时也尝试初始化）。
- **`web_api.h`（CRLF）**：新增 `wifiApRetryTick()`（`wifiApBootDone` 门控 + 15 s 兜底；`lastRetryMs==0` 首次只记时；
  每 5 s 重试 `wifiApActivate()`；只重试初始未起 / 唤醒恢复失败，kind 1/2/3 不重试）；`wifiApBootStart` 日志改
  `web task will retry AP; BLE starts independently`；`webTask` 去掉等热点成功的阻塞：注册路由后
  `bool webServerStarted=false; p4BleApiEnsureStarted();`，循环里仅在 `!p4BoardIsWifi() || p4NetworkApStarted` 时
  `server.begin()`（`webServerStarted=true`），之后才 `handleClient()`；循环加 `wifiApRetryTick()`。
- **第一版崩溃与修正**：第一版把 `server.begin()` 提前到热点就绪之前，触发 `assert failed: tcpip_send_msg_wait_sem
  /IDF/components/lwip/lwip/src/api/tcpip.c:454 (Invalid mbox)` 循环重启（COM7 实测，ELF SHA `81d851481` = 第一版 C5）；
  第二版恢复「HTTP 等 AP 就绪再 begin」，BLE 独立提前启动，崩溃消失（刷后 COM7 0 字节 panic）。
- **测试**：宿主测试全过（`build\_host_tests_ble_control2.log`，guards/awaypark/blackbox/vehicle-detect/runtime 905/replay 159/
  面板 28 状态/设置 9/引脚 26，`ALL HOST TESTS PASSED`）；`node build\_test_ble_bridge.cjs` pass=24 fail=0。
- **构建（仅 C5，按用户要求）**：`B20261226_193413_945_d609d7ca9e6b-rev3-c5`（source `d609d7ca9e6b…`、app 1,632,864 B、
  app SHA-256 `7e5c5145dbfcb5e67855be67aa217918a8b26f4777e3424979016cfea8033e13`、
  merged SHA-256 `eaaefc7a97924645628f890ade61d6fb47aa702e01cee439a2186f934b7455b5`）。
- **USB 刷入与实测**：写 `0x10000`（app-only，保留 NVS；otadata 已指向 app0）；刷后 BLE 可扫描、配对、加密连接，
  经 BLE 读到 `/api/system/build`（上述 buildId，`boardType=WIFI-C5`）、`/api/ble/status`（ready/connected/secEncrypted）、
  `/api/wifi/status`（READY、apActive=true、autoOffMin=0、sleeping=true）。
- **完整包**：`release\P4-3CAN-ETH-WIFI-V2.0.zip`（`make_v2_pkg.ps1 -C5Only`：只含 `firmware\rev3-c5` +
  `蓝牙控制页.html` + `tools\ble_api_cli.py`；C6 变体不纳入）。
- **未验证**：Web Bluetooth 真机浏览器配对/MTU（仅 Node 模拟 24/24）；蓝牙控制页其余接口未逐条经 BLE 点测。

---

## 第三十五节 · 2026-12-27 蓝牙控制页 → 安卓 APK（原生 BLE 桥接 + WebView，折叠屏适配）

- **要求**：用户「这个蓝牙控制页面是否可以开发成安卓 apk，适配小米 18FOLD」→「开始做」。
- **架构**：WebView 载入内嵌 `assets/ble_control.html`；`window.P4Native`（`@JavascriptInterface`）→
  `BleManager`（原生 `BluetoothGatt`）走固件既有 NUS 协议（`6E400001-…` / RX `6E400002-…` 写 / TX `6E400003-…` Notify，
  一行 JSON `{id,method,path,body}`，写入 20 字节分片）；固件与页面 UI 均不改协议。
- **工程**：`android-apk\`（Java 17，Gradle 8.14.3 + AGP 8.13.0 离线，无第三方依赖）：
  - `MainActivity.java`：权限申请（API31+ SCAN neverForLocation + CONNECT；≤30 FINE_LOCATION）、
    蓝牙开启引导、edge-to-edge Insets、`resizeableActivity + configChanges`（折叠切换不重建、BLE 不断）、
    `setKeepScreenOn`、返回键先回退 WebView。
  - `BleManager.java`：扫描（服务 UUID / 名称 `JIANG-P4-3can`，5 s 最强 RSSI）→ `connectGatt(TRANSPORT_LE)` →
    `createBond()`（等绑定广播，12 s 兜底）→ `discoverServices()` → 通知 + CCCD → `requestMtu(247)` → ready；
    写队列 `WRITE_TYPE_DEFAULT` 串行，8 s 超时；断开/超时/错误回传 JS；volatile 状态快照 `getStateJson()`；GATT 回调统一主线程。
  - `NativeBridge.java`：`hasBluetooth / connect / disconnect / writeChunk / getState / setScreenOn`。
  - `build\ble_control_bridge_android.js` + `build\_make_ble_android_page.py`：同 Web 版桥接逻辑，另加
    getState 回读、首次 ready 后自动 `location.reload()`、主动断开回执抑制、首配页提示语改蓝牙说法。
- **构建/产物**：`android-apk\build_apk.ps1` → `release\P4-3CAN-BLE控制-Android-v1.0.apk`
  （111,517 B，sha256 `5f3d9bd67f1b8dc2d2b177dabb1df13f84942218481c785e7f84adb0d5ef3d79`，v2 签名可侧载，
  `com.p4can.blecontrol` 1.0，minSdk 26，targetSdk 35）。
- **验证**：`node build\_test_ble_android_bridge.cjs` pass=26 fail=0；android-35 模拟器 `p4fold`（2160×1916@400dpi）安装启动、
  渲染、点连接触发原生扫描→5 s 超时错误回显均正常；`wm size 1080x2400` 切外屏 PID 不变、页面自适应。
- **未验证**：真机（小米 18 Fold）BLE 真连接/配对/MTU/重连、HyperOS 权限与铰链/多窗口表现；APK 内 OTA 仍禁用。

---

## 第三十六节 · 2026-12-27 完整重打包（C5 + C6 + Android App + 一键刷机）

- **要求**：用户「打包一个新的 3can 固件（包含 C5 C6），含一键刷机，支持这个蓝牙 app 控制的」。
- **产物**：`release\P4-3CAN-ETH-WIFI-V2.0.zip`（18,355,973 B，sha256 `7bd4ae7418280c7459b06dc96839637a0123eb42dc0ae465517cd5fe76f9481b`）。
  - `firmware\rev3-c5\` = `B20261226_193413_945_d609d7ca9e6b-rev3-c5`（app `7e5c5145…`）；`firmware\rev3\` = `B20261226_193613_047_d609d7ca9e6b-rev3`（app `60228219…`），同源 `d609d7ca…`。
  - `一键刷机.bat` + `tools\flash_auto.ps1`（包内含 rev3 → 三选一：C5→rev3-c5 / C6→rev3 / ETH→rev3；无 rev3 时隐藏 C6、ETH 用 rev3-c5）
    + `tools\esptool.exe`、`flash.py`、`ble_api_cli.py`、`can3_tx_test.py`。
  - `Android\P4-3CAN-BLE控制-Android-v1.0.apk`（111,517 B，sha256 `5f3d9bd67f1b8dc2d2b177dabb1df13f84942218481c785e7f84adb0d5ef3d79`）；
    `蓝牙控制页.html`；`测试说明.txt` 新增【手机 App：蓝牙控制】段；`SHA256SUMS.txt` 20 项全一致。
- **未验证**：C6 板未上板；App 真机 BLE 实连未测；包内一键刷机整片刷写本轮未执行。

---

## 第三十七节 · 2026-12-26 FSD 可视化 / 注入策略 / Lane Graph 移植到 3can（LAB，默认关）

- **要求**：用户「移植到 3can 固件」——把 2can（`t2can-p4-ethm-tx`）的整组 FSD 可视化（LAB）功能搬到 3can（`P4-CAN-Universal-v3.29.3`）。
- **根因**：3can 基线（P4CAN-PureEdition v3.29.3）没有 FSD 可视化代码（2can 的 `t2can-p4-ethm-tx` 自带 `fsdLab*` + `.92/.93/.96` 的注入策略 `fsd_ap_policy_pure.h` + Lane Graph）；
  3can 原来只有方向相反的 `fsd_hide.h`「隐藏 FSD 界面」。
- **改动清单**（补丁脚本 `build/_patch_fsd_lab_3can.py`，备份 `build/_bak_fsd_lab_3can/`，幂等）：
  - 新增 `fsd_ap_policy_pure.h`（自 2can 原样拷贝）：策略 `0=始终注入 / 1=AP 优先（默认） / 2=最小注入`；AP 接管稳定 1 s 后才改写；最小注入 500 ms；
    接管后 abort(8/9) 且 3 s 内刚注入 → 疑似注入诱发 abort 锁定至人工复位（开关 FSD 视觉 / 换策略清锁）。
  - `.ino`：`#include "fsd_ap_policy_pure.h"`（75）。
  - `vehicle_logic.h`：策略状态（~392）、`handle921` 观察 DAS（3596）、fsdLab 段（~6640：`FsdLabSignal`、`fsdLabObserveStock` 6764、`fsdLabComposeLocked` 6781、`fsdLabEchoMux2` 6826、
    `fsdLabEchoLaneGraph` 6851、`tlsscTransmitWithFsd` 6868、`injectTLSSC` 6891）、`featureCfgLoad` 读回 NVS（8172-8187）。`fsdLabSupported()` = `activeCanBIsChassis()`。
    帧位：0x3FD mux0 bit46 `UI_enableFullSelfDriving`（data[5] bit6）、mux2 profile（data[7] bits4..6）、mux1 bit45 `UI_showLaneGraph`；NVS `features/fsdVisual`、`fsdPolicy`、`fsdLaneGraph`。
  - `can_runtime.h`：`invalidateDas` 时 `fsdApPolicyInvalidate(now)`（98）；`case 1021`（0x3FD）mux1 `visionControlObserveStock(f)` 后 `fsdLabEchoLaneGraph(f)`（899），`else if (mux == 2) fsdLabEchoMux2(f)`（901）。
  - `web_api.h`：`fsdLabStatsToJson`（8222）、`httpFsdLabStats`（8266）、`httpFsdLabUpdate`（8271）；路由 `GET /api/lab/fsd/stats` / `POST /api/lab/fsd/update`（8602-8603）。
    错误码：400 `Invalid FSD field, enabled or value`、409 `Requires LAB and Chassis CAN B`、503 `FSD update unavailable`。
  - `dashboard_source.html`：「更多功能 → 智驾核心 → 隐藏 FSD 界面」下方新增 `fsdVisRow`（1114）+ `fsdVisPanel`；JS `fsdVisPolicyHint`（3351）、`refreshFsdVis`（3356）。
  - `index_html.h` 重新烘焙：source 321,676 B / gzip 82,181 B / sha256 `9d71f163c68b2e838c63ca8a4acd476c14e117261b4cf25635dd1f99cda77a79`。
- **门控**：`labMenuEnabled` + `fsdLabSupported()`（CAN B 为底盘）；默认关；`enabled=1` 且 `!labMenuEnabled`（且 field 非 policy）→ 409。
- **宿主测试**：新增 `tools/host_tests/test_fsd_policy_pure.cpp`（9 场景 46 checks 0 failures），`run_host_tests.ps1` 已挂入；全量 `build/_host_tests_fsd_lab.log`：全部通过
  （CAN guards 23/0、awaypark 205/0、blackbox 122/0、vehicle-detect 45/0、fsd 46/0、runtime 905/0、replay 159/0、面板 28 状态、设置 9、引脚 26）。
- **构建**：C5 `B20261226_224243_364_52a7855dd018-rev3-c5`（app 1,638,576 B，app sha256 `5d13d4ad1dd00ec6aeceea7aa1a9be91a3dbfa39d30c85d8f532c690d533705e`）；
  C6/ETH `B20261226_224900_483_52a7855dd018-rev3`（app 1,638,464 B，app sha256 `0d1e8c44eafc2732c2dee1d4cb15d8f13784200471f659365f54d10a75747d6c`）；同源 `52a7855dd0185bd6…`。
  二进制核对：两份 app.bin 含路由串/错误串/NVS 键，内嵌面板解压 321,676 B 含 FSD 控件。
- **打包**：`P4-3CAN-BLE控制-Android-v1.0.apk` 重打（112,857 B，sha256 `95a2b9c8c730c7cd9d468c1b4406d6f1b2f9770d4d1a3bcf2fb4b1f8e35bf903`）；`release/P4-3CAN-ETH-WIFI-V2.0.zip` 重打（C5+C6 双变体 + 新 APK + 一键刷机）；`蓝牙控制页.html` 336,736 B。
- **未验证**：未实车/板测（0x3FD 各 mux 车端表现、AP 优先/最小注入、abort 锁）；未整片刷写。对非批准地区启用可能违反 Tesla 服务条款，默认关。

---

## 第三十八节 · 2026-12-27 C6 无线板固件改为 16MB Flash（32MB 版 C6 不再发布）

- **要求**：用户「C6 的那个固件改成 16mb flash 的，32mb 的不要了」。
- **原因**：C6 无线板（板载 ESP32-C6，原厂 stock ESP-Hosted）Flash 为 16MB；此前 rev3 与 rev3-c5 同用 `FlashSize=32M + app5M_fat24M_32MB`，编出的 32MB 整片镜像刷不进 16MB 板。
- **改动**：
  - `build.ps1`：`rev3-c5` → `FlashSize=32M + app5M_fat24M_32MB`（不变）；`rev3` / `legacy` → `FlashSize=16M + app3M_fat9M_16MB`（app0/app1 各 3MB、ffat 9.9MB、OTA 可用；NVS 仍 20KB）。
  - `tools/build_identity.py`：`FLASH_BYTES_BY_VARIANT` / `PARTITION_BY_VARIANT` 按变体校验 FQBN 与 merged.bin 尺寸（rev3/legacy=16MB、rev3-c5=32MB）。
  - `tools/flash_auto.ps1`：C6 → `firmware\rev3`（16MB）；ETH-M → `firmware\rev3-c5`（32MB）；`-Variant eth` = rev3-c5；刷前镜像尺寸不符给警告。
  - `tools/flash.py`：`--variant eth` → rev3-c5；菜单 1=C5 / 2=C6 / 3=ETH-M / 4=legacy。
  - `build/make_v2_pkg.ps1`：打包断言两份 merged 尺寸（32MB / 16MB）；`$note` 文案与 2026-12-27 更新段已加。
- **构建**（同源 `5ba38c05900a…`）：
  - C5 `B20261227_104205_834_5ba38c05900a-rev3-c5`：app 1,638,576 B（sha256 `1af734bdcf8b9fa02f0ef5a3aae1a5112543f97f0109781bc6f56c0a8d50e53c`），merged 33,554,432 B（`4f91f6cf…`）。
  - C6 `B20261227_104223_303_5ba38c05900a-rev3`：app 1,638,464 B（sha256 `32974179f3c2d4170b8fb7b7e8dd8ac670d258a9188ee64ec44613a7ad27d24c`），merged 16,777,216 B（`41138a919d7f22b8280bf781476a9d94a1a0359d3c7f817b4ba0c8524e629071`）。
- **镜像核对**：C6 flash 头档=4（16MB）、分区 app0/app1 各 0x300000、ffat 0x9E0000；C5 档=5（32MB）、app0/app1 各 0x480000；merged 内 app 与 app.bin 一致；app 含 `/api/lab/fsd/*`。
- **打包**：`release/P4-3CAN-ETH-WIFI-V2.0/` 与 `.zip` 重打（C5 32MB + C6 16MB + Android APK + 一键刷机）；`SHA256SUMS.txt` 全部一致。
- **未验证**：C6 16MB 实板未刷写；仅编译与镜像/分区表核对。

---

## 第三十九节 · 2026-12-27 一键刷机修复：检测后立即写 flash 报「串口忙/不存在」

- **现象**（用户 C6 16MB 板，COM3）：检测阶段正常（ESP32-P4 rev3.2、16MB Flash），随后 `write-flash` 立即报
  `Could not open COM3, the port is busy or doesn't exist (FileNotFoundError(2))`；退 460800 后脚本立刻重跑 `flash-id` 也失败，报「板子已不在线」。
- **原因**：`esptool flash-id` 默认 `--after hard_reset`，ESP32-P4 原生 USB 串口复位后短暂断开/重新枚举，紧接着打开串口写 flash 撞上端口未就绪；旧逻辑在 921600 失败后又立刻跑 flash-id 二次复位。
- **修复**（`tools/flash_auto.ps1`，包内同份）：
  - 写前轮询等串口重新出现（≤15 s，300 ms 间隔）+ 停 500 ms；3 s 内没回来打印「请现在重新插拔一次 USB 线（脚本会继续等待/自动重试，不用关窗口）」；
  - 同波特率自动重试：921600 ≤3 次、460800 ≤2 次，间隔 1.5 s；
  - 删掉 921600 失败后立即重跑 flash-id 分支；
  - 失败提示改为排查顺序（占用程序 / 重插 USB / 换口换线 / BOOT+RESET）；
  - 提示语修正：ETH-M → `firmware\rev3-c5`（32MB）、C6 → `firmware\rev3`（16MB）。
- **验证**：脚本解析通过、无串口 `-DetectOnly` 路径正常、镜像大小告警逻辑实测；**2026-12-27 用户 C6 16MB 实板（COM3）刷写成功**——第一次写 flash 时板子掉线，在脚本等待重试期间重新插拔一次 USB 后自动继续写成功并重启。
- **打包**：固件未变（C5 `B20261227_104205_834_5ba38c05900a-rev3-c5`、C6 `B20261227_104223_303_5ba38c05900a-rev3`），重打 `release/P4-3CAN-ETH-WIFI-V2.0.zip`。

## 第四十节 · 2026-12-27 离车泊入免插安全带（seatHold：0x30A 25 ms 续发 + 0x3C2 mux0 100 ms 补发）

- **要求**：用户反馈「离车泊入必须把安全带插在背后，不然开门那一瞬间就挂 P 档」；选择「直接改固件试」，要求不插安全带也能离车泊入。
- **诊断**（用 `capture\door_open_20261218_2347.csv` 实测 + `snapshot_uptime_ms - frame_age_ms` 还原时序）：
  - 0x30A（CAN3/PARTY）：校验 `d[7] = (0x0D + sum(d[0..6])) & 0xFF` 成立（帧 `09 00 01 00 00 00 30 47`）；约 20 Hz（50 ms 一帧），高半字节计数器每帧 +1；固件原逻辑只在收到原车 0x30A 时 1:1 回发一帧（byte0 → 0x09，即「占位=1 + 带扣=1」，m=7），计数器取原车值 +1，与下一帧原车同值。
  - 0x3C2 mux0（BODY/CHASSIS，opendbc `VCLEFT_switchStatus`）：开门前 `00 55 55 55 00 00 5A 45`、开门后 `10 55 55 55 00 00 5A 55` —— 除 byte6（0x5A）外 byte0 bit4（opendbc `VCLEFT_driverPresent`）0→1；0x3C2 无计数器/校验（mux0 与 mux1 的 seed 0xEC/0x02 不同，属巧合，不是校验）。固件只把 byte6 低 4 位 → 0x0A（frontBuckleSwitch=ON + frontOccupancySwitch=ON），且只 1:1 回发。
  - 结论：安全带插背后能过，是因为原车帧本身带扣=1，不依赖改写；不插时全靠改写，而「只跟原车帧回发」在开门那一瞬间供不上持续的「带扣=1 + 占位」状态（原车节奏/回发未被采信），车端就挂 P。
- **改动**：
  - `P4-CAN-Universal-v3.29.3/away_park_simulation_pure.h`：新增常量 `AWAY_PARK_SEAT_HOLD_30A_MS_PURE = 25u` 与纯函数 `awayParkSimulationEncode30aPure(d, n, m, counter)`（m&2 → byte0 低 3 位 = 1；m&1 → bits3-4 = 8；计数器写高半字节：dlc8 → d[6]、dlc4 → d[2]；重算 d[7] / d[3] 校验）。
  - `P4-CAN-Universal-v3.29.3/vehicle_logic.h`：
    - 新增 `awayParkSeatHold`（默认 true，NVS `features/apSeatHold`）、`awayParkSim30aHoldData[8]` / `HoldValid` / `HoldDlc` / `HoldBus`、计时 `awayParkSeatHold30aMs` / `3c2Ms` 与计数 `awayParkSeatHold30aTx` / `3c2Tx`（featureCfgLoad 读回 `apSeatHold`）；
    - 拆分 `awayParkSimulationEmit30a(data, dlc, now, bus, hold)`：直发 PARTY，或 seat30aAlt 时改路 BODY+CHASSIS；`hold && !ok` 只记 Tx 失败、不计 `awayParkSimFailStreak`（避免 40 Hz 下 5 次瞬时忙就触发原因码 7 自动复位）；
    - `awayParkSimulationNext30aCounter(fallback)` / `awayParkSimulationRemember30a`：1:1 回发（`awayParkSimulationSend30a`，忽略 adv）与周期补发共用同一条 +1 计数器序列（不再各自 +1）；
    - 新增 `awayParkSimulationHold30aOnce(now)`：用上一帧改写结果续写计数器 +1 再发；
    - 新增 `awayParkSimulationSeatHoldService(now)`（在 `awayParkSimulationResendTick` 里 `awayParkSimulationRetryService(now)` 之后调用）：gate 开 + `p4CanAllRunning()` 时，0x30A 每 25 ms 补发一帧；0x3C2 mux0 每 100 ms 对 `awayParkSimulationTxBusAllowed` 允许的总线（BODY/CHASSIS），只有原车 mux0 模板 3 s 内新鲜（`AWAY_PARK_SIM_TEMPLATE_FRESH_MS_PURE`）才 `awayParkSimulationSend3c2Bus(now, b)`；
    - 未改 0x3C2 byte0 bit4（`VCLEFT_driverPresent` 语义未确认）。
  - `P4-CAN-Universal-v3.29.3/web_api.h`：`POST /api/away-park/config` 新增 `seatHold=0|1`（入 no-arg 判空；非法 400 `invalid seatHold`；保存失败 503 `seatHold save failed`）；`GET /api/away-park/stats` 新增 `seatHold` / `seatHold30aTx` / `seatHold3c2Tx`。
  - 测试：`tools/host_tests/test_away_park_pure.cpp` 的 `test30a()` 追加 Encode30aPure 与 25 ms 常量断言；`tools/host_tests/runtime_harness.cpp` 的 `test3c2Loop` / `testSafetyFrameTestMode`「不周期灌帧」期望改为 seatHold 默认开下的新期望（0x3C2 补发 ≥1，`awayParkSeatHoldSet(false)` 后为 0）。
- **宿主测试**：全过 —— CAN guards 23/0、awaypark 纯逻辑 214/0、blackbox 122/0、vehicle-detect 45/0、fsd 46/0、runtime 913/0、replay 83+29+47/0、面板 28 状态、设置 9 项、引脚 26 项（日志 `build/_seathold_hosttests.log`）。
- **构建**（同源 `15e4ed9b2bab…`，日志 `build/_seathold_build_c5.log`、`build/_seathold_build_c6.log`）：
  - C5 `B20261227_115626_662_15e4ed9b2bab-rev3-c5`：app 1,639,984 B（sha256 `b25ab6f9afbd7bfad7a0a80e7516d41381e5f34dbadd6f84bda2fe385e035f73`），
    merged 33,554,432 B（32MB）sha256 `667445829f3490f959305c3c35383471e31bdc428a4fa3fc8c85746495cc3ed0`，
    elf sha256 `f3c8110311847e8df0636b9199fe03ed5062624d5e9cfd311f5e2d69619fbfd2`。
  - C6 `B20261227_115758_507_15e4ed9b2bab-rev3`：app 1,639,872 B（sha256 `07227bd04c368ec583e37cd273630d4c8ac5428e8c32cb43a4a4874a368d6e59`），
    merged 16,777,216 B（16MB）sha256 `a7b5a8fd5768628c8edfe7db73219bcee293d6c1f2c56626275e8ef1c5c13903`，
    elf sha256 `c0fb6532d5dd6b17cb39d2cff63531d752a4de30e3ff2a59e5f5e7d23705f51d`。
- **镜像核对**：两份 app.bin 都含 `apSeatHold` / `seatHold30aTx` / `seatHold3c2Tx` 字段串与构建戳 `15e4ed9b2bab`；两份 merged 的 0x10000 处 app 与 app.bin 逐字节一致；bootloader 头 flash 档 C5=5（32MB）、C6=4（16MB）。
- **开关 / 回退**：`POST /api/away-park/config?seatHold=0` 关闭（回到旧行为），`seatHold=1` 恢复（默认）；NVS `features/apSeatHold`。
- **打包**：`release/P4-3CAN-ETH-WIFI-V2.0/` 与 `.zip` 重打（C5 32MB + C6 16MB + Android APK + 一键刷机），`SHA256SUMS.txt` 全部一致。
- **未验证**：实车未验证；需上车确认不插安全带离车泊入开门不再挂 P。若仍挂 P：看 `GET /api/away-park/stats` 的 `seatHold30aTx`（约 40/秒）与 `seatHold3c2Tx`（约 10/秒）是否增长，以及 `/api/system/stats` 的 CAN3 `TxAccepted` / `BusOffCount`。

## 第四十一节 · 2026-12-27 三块板 CAN 出厂默认引脚统一为 2/20、3/21、4/22

- **要求**：用户「请把默认引脚改为 2 20 3 21 4 22 重新打包固件」，并确认 C5 与 C6 两块无线板都改（ETH-M 本来出厂默认就是这组）。
- **改动**：
  - `P4-CAN-Universal-v3.29.3/can_gpio.h`：`p4CanGpioDefaultsPure()` 去掉按板型分叉，三块板统一返回车身 TX2/RX20、底盘 TX3/RX21、扩展(PARTY) TX4/RX22（即 `CAN_BODY_TX/RX` … 宏，本来就是 2/20、3/21、4/22）。
    原先 C6 默认 20/21、22/23、26/27；C5 默认 4/5、2/3、26/27。
  - `P4-CAN-Universal-v3.29.3/pin_config.h`：顶部板型注释同步（Wi-Fi C6/C5 默认与 ETH-M 相同）。
  - `tools/make_release.py`：旧发布脚本里的板型文案同步为 `CAN 2/20 3/21 4/22`。
  - 允许引脚范围不变（`p4CanGpioPinAllowedPure`）：Wi-Fi 板仍排除 SDIO 14–19 / 54、C6 另排除 BOOT 6、USB 24/25；新默认 6 个脚在 C5、C6 两块板上都是允许脚。
  - **只改出厂默认**：NVS `p4gpio/map` 里已保存过引脚映射的板子仍以 NVS 为准；整片刷 `merged.bin` 清 NVS 后生效，或在面板设置页 CAN 引脚卡片点「恢复默认引脚」（把 `GET /api/system/can-gpio` 的 `defaults` 存进 NVS）后重启。
- **宿主测试**：全过（`build/_pins_hosttests.log`）—— CAN guards 23/0、awaypark 纯逻辑 214/0、blackbox 122/0、vehicle-detect 45/0、fsd 46/0、runtime 913/0、replay 83+29+47/0、面板 28 状态、设置 9 项、引脚 26 项（计数与上一版相同）。
- **构建**（同源 `a5f93fa1012a…`，日志 `build/_pins_build_c5.log`、`build/_pins_build_c6.log`）：
  - C5 `B20261227_134757_181_a5f93fa1012a-rev3-c5`：app 1,639,920 B（sha256 `1a1ac6e16c9a635bd05fc05233e7dc97dd24d9d6f58a54fdc4e6b98d5e7598d5`），
    merged 33,554,432 B（32MB）sha256 `4f6fade0e8e4b4ebaac60621f6e25fae24d253f5c10b34c8f32c34a63836f97f`，
    elf sha256 `82b3d604e78c7d916eda943a2dc63044ccd6e92792861fa97f590244243aab58`。
  - C6 `B20261227_134947_304_a5f93fa1012a-rev3`：app 1,639,808 B（sha256 `b06c76f0894e2750a2f44da1aa34ec0c472c48df4170f9083897ce1aca9cc50f`），
    merged 16,777,216 B（16MB）sha256 `fc0ccc77911707606aed5f5a82f264b3e3b8412594dcd9c3c6636f0814656919`，
    elf sha256 `1b6255113fba4eac7be32dc5d01b0847d7c942f9ab9eed08aa58a8c12c0361ea`。
- **打包**：`release/P4-3CAN-ETH-WIFI-V2.0/` 与 `.zip` 重打（C5 32MB + C6 16MB + Android APK + 一键刷机），`SHA256SUMS.txt` 全部一致。
- **未验证**：实车未验证；刷后 `GET /api/system/can-gpio` 的 `active` 应为 `tx [2,3,4] / rx [20,21,22]`（NVS 无旧映射时；有旧映射需整片刷清 NVS 或点「恢复默认引脚」）。

## 第四十二节 · 2026-12-27 离车泊入回退：seatHold 周期补发导致更差，默认改回关闭

- **实车反馈**（用户）：刷了第三十二节的 seatHold（当时默认开）之后，离车泊入反而比之前更差——不插安全带一下车就挂 P；就算把安全带插背后，下车也报提醒（方向盘报警）。
- **原因**：seatHold 让注入期周期补发 0x30A（每 25 ms）与 0x3C2 mux0（每 100 ms）。这与 2026-12-18 原作 README 的结论相反：
  「只在收到原车帧时改写回发一次，不周期灌帧（连续灌会被判重复帧，反而直接挂 P）」——`awayParkStockObserve3c2` 里保留着同一句注释。
  人一离座，原车 0x30A / 0x3C2 的占位、带扣位一变，改写帧就不再等原车、按 25/100 ms 高频重发，车机把重复帧判成故障 → 更早挂 P / 报提醒。
- **修复**：
  - `vehicle_logic.h`：`awayParkSeatHold` 静态默认值 `true` → `false`；`featureCfgLoad` 里 NVS `features/apSeatHold` 缺省也改 `false`；
  - `awayParkSimulationSend30a`：`awayParkSeatHold` 关闭时计数器直接用「原车计数器 + 1」（与旧版逐字节一致），打开时才走自己的连续 +1 序列
    （`awayParkSimulationNext30aCounter`）；
  - seatHold 代码 / 接口 / 统计字段保留：`POST /api/away-park/config?seatHold=1` 才启用周期补发，`?seatHold=0` 关闭并落盘；
    `GET /api/away-park/stats` 的 `seatHold` 现在默认为 `false`、`seatHold30aTx` / `seatHold3c2Tx` 默认 0；
  - `tools/host_tests/runtime_harness.cpp`：`test3c2Loop` / `testSafetyFrameTestMode` 改为断言默认关（不周期灌帧），再断言打开后 0x3C2 补发 ≥1、关闭后停发。
- **宿主测试**：全过（`build/_seat_off_hosttests.log`）—— CAN guards 23/0、awaypark 纯逻辑 214/0、blackbox 122/0、vehicle-detect 45/0、fsd 46/0、runtime 916/0、replay 83+29+47/0、面板 28 状态、设置 9 项、引脚 26 项。
- **构建**（同源 `01550d577dfd…`，日志 `build/_seatoff_build_c5.log`、`build/_seatoff_build_c6.log`）：
  - C5 `B20261227_135830_866_01550d577dfd-rev3-c5`：app 1,639,952 B（sha256 `aba0ad826012c35e2acef4fdc0f7c2cc744f000ead37b19bd3402729a8641806`），
    merged 33,554,432 B（32MB）sha256 `0ec0a027a4ce960089e79b5769602d80bc9921bcd9652e86bafa6f9f18d58d42`，
    elf sha256 `49f4996fc062c7eefdf141a28b4f167335b216d4a9237fd63fcbf749da224649`。
  - C6 `B20261227_140019_327_01550d577dfd-rev3`：app 1,639,840 B（sha256 `d78d14acc07477ba3202c51f83c5a4a39ac03d811c15e0cacfb3f8efa57f16ad`），
    merged 16,777,216 B（16MB）sha256 `57473fd61da82484a17944ce6d4eaf5c7ffa6be452832b60e9af59ee30cb8e17`，
    elf sha256 `4918b8c6f3c426bdf9a6b71b530c38fb76c1aa96ec8e04915a732bfd8d7e87f9`。
- **不重刷的验证办法**：在旧包固件上 `POST /api/away-park/config?seatHold=0`，效果与本次默认关相同（写 NVS `apSeatHold=false`）。
- **打包**：`release/P4-3CAN-ETH-WIFI-V2.0/` 与 `.zip` 重打（C5 32MB + C6 16MB + Android APK + 一键刷机），`SHA256SUMS.txt` 全部一致。
- **未验证 / 未解决**：实车未验证本次回退；「不插安全带离车泊入开门挂 P」仍未定位，需要实车数据：
  出错时的 `GET /api/away-park/stats`、`GET /api/system/stats`、`GET /api/system/can-gpio`、`GET /api/system/board` 以及门开时的抓包 CSV。

## 第四十三节 · 2026-12-27 只重编 C5 单变体 + 一键刷机加刷前自检（构建号 / SHA-256）

- **要求**（用户）：「重新生成你目前认为最正确的固件包 只需要编译C5即可，然后做好一键刷入脚本」。
- **本次选择**：不改任何固件逻辑，按当前源码（`01550d577dfd…`，与第四十二节 seatHold 默认关回退版同源）只重编 `rev3-c5`，
  出 C5 单变体包（`firmware/rev3-c5`，32MB 整片镜像；不含 C6 的 `firmware/rev3`）。
- **一键刷机脚本加固**（`tools/flash_auto.ps1`，UTF-8 BOM + CRLF；pwsh 7 与 Windows PowerShell 5.1 语法解析均 0 错误）：
  - 刷前读 `merged.bin` 的「镜像内嵌构建号」并打印，与包内 `build-info.json` 比对（不一致告警）；
    所选板型与构建号后缀（`-rev3-c5` / `-rev3`）不匹配也给警告；
  - 按包内 `SHA256SUMS.txt` 校验所选镜像的 SHA-256，不匹配直接中止刷写（退出码 1）；
  - 菜单选 2（C6 无线板）在 C5 单变体包里改为提示「本包只含 C5 固件」并重新输入，不再直接退出；
  - 删掉重复打印两遍的镜像大小检查块；
  - 刷前 / 刷完都打印构建号（刷后提示网页设置页 / `GET /api/system/build` 的 buildId 应对得上）。
- **一键刷机.bat**：`where pwsh` 命中就用 PowerShell 7，否则回落 Windows PowerShell 5.1；退出码非 0 打印 `[FAILED] exit code N`。
- **构建**（只编 C5：`-SiliconRevision rev3 -HostedSlave c5`，日志 `build/_c5only_build.log`）：
  - C5 `B20261227_145019_166_01550d577dfd-rev3-c5`：app 1,639,952 B（sha256 `39806c1ed4c7cf4d3ced9064892ffecab36e7e02036673079fe7572c5d3fae84`），
    merged 33,554,432 B（32MB）sha256 `2256aa8918533d35ed9eb5c5a9adf462fac6709bdbf8cf1f48becb045776619e`，
    elf sha256 `55323c523b30840b049c1bfed8f88bda10cec16aa7667a9765ee6cf033d3a193`。
  - C6 本包未编（不含 `firmware/rev3`）。
- **测试**：全量宿主测试重跑通过（`build/_c5only_hosttests.log`），计数与第四十二节一致：
  runtime 916/0、awaypark 纯逻辑 214/0、CAN guards 23/0、blackbox 122/0、vehicle-detect 45/0、fsd 46/0、
  replay 83+29+47/0、面板 28 状态、设置 9 项、引脚 26 项。
- **打包**：`release/P4-3CAN-ETH-WIFI-V2.0/` 与 `.zip`（C5 单变体，32MB + Android APK + 一键刷机），`SHA256SUMS.txt` 全部一致；
  包内 `tools/flash_auto.ps1` 与工程同份；`测试说明.txt` 加【2026-12-27 追加（只重编 C5 单变体 …）】段。
- **未验证**：实车未刷；「整片刷后 3 秒倒计时一到就出『大方向盘 + 请干预』」根因仍未定位——本包固件逻辑与第四十二节回退包等价，
  换包本身不改变行为，仍需实车数据：出错时 `GET /api/away-park/stats`、`GET /api/system/stats`、
  `GET /api/system/can-gpio`、`GET /api/system/build` 与门开时的抓包 CSV。

## 第四十四节 · 2026-12-27 默认值调整（Wi-Fi 热点常开 / 蓝牙开 / 离车泊入开 / 方向盘确认键开=上滑）

- **要求**（用户）：「NVS配置帮我把WIFI 默认一直开（设0），蓝牙默认打开，增强辅助默认打开，离车泊入默认打开，按键确认默认打开用上滑。」
- **实现**（改成固件出厂默认值，整片刷清 NVS 后即生效；面板手动改过会写 NVS，以 NVS 为准）：
  - `web_api.h`：`WIFI_AUTO_OFF_DEFAULT_MIN` 10 → **0**（默认一直开、不自动关热点；NVS `wifiap/autooff` 缺失时用 0）；
  - `s3xy_ble.h`：`s3xyBluetoothEnabled` 静态默认 `false` → **true**；`s3xyAutoLoadConfig()` 的 `bluetoothEnabled` 默认 false → **true**（`legacy.getBool("bt", false)` → `true`）；
  - `vehicle_logic.h`：`awayParkEnabled` / `awayParkSimulationEnabled` 静态默认 `false` → **true**（离车泊入默认开、授权常开）；
    `awayParkSwcEnabled` 默认 `false` → **true**、`awayParkSwcSource` 默认 `AWAY_PARK_SWC_LEFT_PRESS_PURE` → **`AWAY_PARK_SWC_SCROLL_UP_PURE`**（上滑 = 3）；
  - 增强辅助：本来源码就是默认开（`bannedCar = activeProfileBannedCarSupported()` 对 Model Y Legacy 等非 YL 车型为 true、`tlsscRestoreEnabled` 静态默认 true、`eapNrEnabled` 首次升级默认开），**本次未改代码**；
  - `dashboard_source.html`：Wi-Fi「上电后自动关热点」提示改为「默认 0（不自动关）」、输入框默认值 0、JS 兜底 0；「蓝牙功能」提示「默认关」→「默认开」。
- **刻意未动**：`awayParkSeatHold` 仍默认关（第三十四节实车回退）；离车泊入其它逻辑、引脚默认、FSD LAB 默认均未动。
- **宿主测试**：全过（`build/_defaults_hosttests.log`）—— CAN guards 23/0、awaypark 纯逻辑 214/0、blackbox 122/0、vehicle-detect 45/0、fsd 46/0、runtime 916/0、replay 83+29+47/0、面板 28 状态、设置 9 项、引脚 26 项（计数同上一版）。
- **构建**（只编 C5，日志 `build/_defaults_build_c5.log`）：
  - C5 `B20261227_150235_200_d3f216a0e4b5-rev3-c5`：app 1,639,808 B（sha256 `641076045ffe1eee5ad89a27b8b07184a8905bf87a04ee1daf6cfa9d31b8c136`），
    merged 33,554,432 B（32MB）sha256 `a3a6f82b7408acd6bf32bf043371fe2ac0e0a2b72c2ad76a67d3a74df1a52e20`，
    elf sha256 `0db78251cd2167d1fc7fca7170e42baa3e346fbd167ad2a0f0afcf78ad07cf8c`；源码哈希 `d3f216a0e4b5…`。
- **刷入**：整片刷 `firmware/rev3-c5/merged.bin` 清 NVS；首启仍是选车型页面（Model Y Legacy），选完自动重启后这些默认值生效。
- **核对口径**（选完车型重启后）：`GET /api/wifi/status` 的 `autoOffMin=0`；`GET /api/s3xy/stats` 的 `bluetoothEnabled=true`；
  `GET /api/features/status` 的 `banned=true`、`tlsscRestore=true`、`s3xy=true`；`GET /api/away-park/stats` 的 `enabled=true`、`swcEnabled=true`、`swcSource=3`、`seatHold=false`。
- **未验证**：实车未验证；之前遗留的「整片刷后 3 秒倒计时一到出大方向盘+请干预」仍未定位（本次未改逻辑）。

## 第四十五节 · 2026-12-27 默认车型改为 Model Y Legacy 并写入 NVS（首启自动写，不再停选车型页）

- **要求**（用户）：「车型默认model Y老款 写入NVS 重新刷一遍」。
- **为什么这么做**：整片刷（merged.bin 到 0x0）会清空 NVS，原来 NVS 里没有车型（`v3profile/univInit` 缺失）→ 启动时
  `!vehicleProfileValid(storedProfile)` 且 `!universalInitialized` → 先 `nvs_flash_erase()` + 写 bootstrap 标记，再置 `vehicleProfileSetupMode = true`，
  停下来等网页上选车型。本机没有 `esp-idf-nvs-partition-gen`（`pip show` NOT FOUND），不能离线生成 NVS 分区镜像，
  所以改成**固件首启自己把默认车型写进 NVS 并正常启动**。
- **改动**（`P4-CAN-Universal-v3.29.3.ino` 启动段，原 `vehicleProfileSetupMode = true;` 那行）：
  - NVS 中没有有效车型时，若 NVS 读取本身没报错（`!vehicleProfileNvsError`），直接
    `vehicleProfileSave(VEHICLE_MODEL_Y_LEGACY, VEHICLE_TOPOLOGY_TRIPLE_STANDARD, TURN_SIGNAL_STALK)` 再 `vehicleProfileLoadFromNvs()`，
    串口打印 `Default vehicle profile -> Model Y Legacy (written to NVS)`，**不再进入选车型模式**，按默认车型正常启动；
  - 只有写 NVS / 回读失败时才回落到原来的 `vehicleProfileSetupMode = true`（SAFE SETUP MODE）。
  - 写入的 5 个键（namespace `v3profile`）：`profile`=3（`VEHICLE_MODEL_Y_LEGACY`）、`topology`=2（`VEHICLE_TOPOLOGY_TRIPLE_STANDARD`，三路标准拓扑）、
    `turn`=1（`TURN_SIGNAL_STALK`）、`univInit`=1、`migNotice`=1（由 `vehicleProfileSave` 内部统一写）。
  - Model Y Legacy 的 spec：`tlsscRestoreSupported=true` → `bannedCarSupported=true`，所以上一节的「增强辅助默认开」在这个默认车型下成立。
- **面板文案同步**（`dashboard_source.html`）：车辆配置说明改为「换车型会自动存盘并重启。首次开机 / 重置后默认就是 Model Y Legacy（老款 Y，自动写进配置）；
  配置读取出错时才会跳选车页。」；重置设备提示改为「配置已清除，设备正在重启，默认车型 Model Y Legacy 会自动写回。」。
- **副作用（已接受）**：出厂重置（`/api/system/factory-reset` → `factoryResetAllNvs()` 后写 `vehicleProfileWriteBootstrapMarker(false)`）也会自动回 Model Y Legacy；
  用户在面板「设置 → 车辆配置 → 更改车型」仍可改，改完照旧重启生效。
- **刻意未动**：车型判定/拓扑/TLSSC 相关逻辑、`vehicleProfile*` 函数、上一节的 5 项默认值（Wi-Fi 自动关=0、蓝牙开、离车泊入开、方向盘确认键开=上滑、seatHold 关）全部保持。
- **构建**（只编 C5，日志 `build/_mydef_build_c5.log`）：C5 `B20261227_151628_358_8fd6fe0ad8c4-rev3-c5`：app 1,639,952 B
  （sha256 `396b95ae8f1d0cd5c2b1e5727a7a0851d29948336c5b7502bf95165d264d8986`），merged 33,554,432 B（32MB）sha256
  `67657a5b943386386c4a4a2cba6d8e0e2290a493e8feb67c432bb67f1ebbb262`，elf sha256 `e5b2ff7e7e78dd5c0cce6ef7fe5af94d1bd38629334c1ff4136ad4e689dad5ce`；
  源码哈希 `8fd6fe0ad8c4…`。
- **宿主测试**：全过（`build/_mydef_hosttests.log`）—— runtime 916/0、awaypark 纯逻辑 214/0、CAN guards 23/0、blackbox 122/0、
  vehicle-detect 45/0、fsd 46/0、replay 83+29+47/0、面板 28 状态、设置 9 项、引脚 26 项（计数同上一版）。
- **整片刷入**（`release/.../tools/flash_auto.ps1 -Variant c5 -Port COM7`，日志 `build/_mydef_flash.log`）：COM7（CH343 / ESP32-P4 rev v3.2 / 32MB Flash），
  Wrote 33,554,432 bytes (1009132 compressed) at 0x00000000 in 133.3 seconds → `Hash of data verified.` → `[完成] 固件写入成功并已重启。`。
- **NVS 回读实证**（刷后 `esptool read_flash 0x9000 0x5000`，产物 `build/_mydef_nvs.bin`，解析见 `build/_check_mydef_pkg.py`）：`v3profile` 命名空间下
  `profile=3`、`topology=2`、`turn=1`、`univInit=1`（`migNotice` 首写 1、读后置 0）——整片刷清空 NVS 后这些值只能来自固件首启写入。
- **注意**：本构建 `P4CAN_SERIAL_DIAGNOSTICS` 为 0（USB CDC 专用于 logger 协议，`serial_diag.h` 把 `P4CAN_SERIAL_*` 定义为空操作），
  所以上面那两句 `P4CAN_SERIAL_PRINTLN` 在出厂构建里不会输出到串口；核对请用 NVS 回读，或 `GET /api/profile/status` 的 `profileName` 为 `Model Y Legacy`（无需先在网页选车型）。
- **未验证**：实车未验证；之前遗留的「整片刷后 3 秒倒计时一到出大方向盘+请干预」仍未定位（本次未改逻辑）。

## 第四十六节 · 2026-12-29 C6 16MB 无线板（rev3）用最新源码重编并整片刷入 COM9

- **要求**（用户）：「现在已经插上了 P4C6 16M FLASH 的 3can，请帮我用最新的包刷进去」。
- **背景**：上一节的包是 C5 单变体包（只含 `firmware\rev3-c5` 32MB），不含 C6 无线板要用的 `firmware\rev3`（16MB）；`build/local/rev3` 还停在
  2026-12-27 14:02 的旧源码（源码哈希 `01550d577dfd…`）。本轮不改任何源码，用当前源码（`8fd6fe0ad8c4…`，与 rev3-c5 同源）重编 rev3
  （`build.ps1 -SiliconRevision rev3 -HostedSlave c6`），再打**完整双变体包**（`make_v2_pkg.ps1` 不带 `-C5Only`），包内同时含
  `firmware\rev3-c5`（32MB，C5 / ETH-M）与 `firmware\rev3`（16MB，C6 无线板）。
- **构建**（日志 `build/_c6_build.log`）：C6 `B20261229_151714_013_8fd6fe0ad8c4-rev3`：app 1,639,936 B
  （sha256 `1b0076338e307a8f6aae997de0f30cdca1ea44f252477e89112da6354c967279`），merged 16,777,216 B（16MB）sha256
  `f8ba005e8c2460de0c1643cca8ece8b8e0399de97fb1b0a82d4d5aba9e148bc9`，elf sha256 `006b1df6477a899eaa94673924d92785acded295ed107dbedeb798f315fcc8e4`；
  FQBN FlashSize=16M + app3M_fat9M_16MB；源码哈希 `8fd6fe0ad8c4…`（与 rev3-c5 同源，所以上一节的默认车型 / 5 项默认值同样在这个构建里）。
- **刷入**（`release/.../tools/flash_auto.ps1 -Variant c6 -Port COM9`，日志 `build/_c6_flash.log`）：
  - 板子枚举为 COM9（USB VID:PID=303A:0012，原生 USB 口）；`esptool --chip esp32p4 -p COM9 flash_id` 实测：ESP32-P4 rev v3.2、16MB Flash、MAC 80:f1:b2:d6:4f:d8；
  - 首次尝试失败（`检测到串口: （无）`，板子 USB 掉线，用户重插后 COM9 恢复）；重试时前两次 `write-flash` 因复位后 USB 重新枚举报
    `Could not open COM9 … FileNotFoundError`，脚本自动重试第 3 次成功：`Wrote 16,777,216 bytes (992745 compressed) at 0x00000000 in 48.3 seconds` →
    `Hash of data verified.` → `[完成] 固件写入成功并已重启。`；
  - 刷完板子 USB 口不再枚举（COM9 消失，该板走原生 USB-OTG 口），所以这次不能像上一节那样 `read_flash` 回读 NVS；默认车型 Model Y Legacy 与默认值
    由同一份源码编出，推断一致生效，接口核对请看 `/api/profile/status` 等。
- **未验证**：C6 板未做接口 / NVS 回读核对（本机连不上热点，扫描到的 `JIANG-P4-3can` 无法确认就是这块板）；实车未验证；
  「整片刷后 3 秒倒计时一到出大方向盘+请干预」仍未定位。

## 第四十七节 · 2026-12-30 CAN 常供电休眠/唤醒管理 — 车辆电源状态机 + 统一发送权限（编译后按用户指示刷入 COM7 C5 板，未实车）

- **要求**（用户任务书）：优化 CAN 常供电模式下的休眠与唤醒管理机制，解决 ①车辆保持 P 挡时车机可能意外重启 ②车辆休眠后再上车车机可能重启
  ③外接设备常供电后车辆锁车离开期间设备频繁自行唤醒、无法稳定休眠；建立独立车辆电源状态机，统一发送权限，休眠前清 TX 队列，
  离线测试 T01–T22 + 视频场景回归。
- **新增**：
  - `vehicle_power_fsm_pure.h`：7 状态状态机（UNKNOWN/INITIALIZING/ACTIVE/PREPARING_SLEEP/SLEEPING/WAKING/FAULT）；
    0x2E1 依据工程 `capture/ref/Model3CAN.dbc` 解析（mux1 `data[0]&0x07==1`，`data[1]&0x1F`：SLEEP={1,5,6,7}、AWAKE={2,3,4,8..16}、
    NEUTRAL={0,17}、其余 INVALID）；连续 2 帧确认（8 s 窗口、20 ms 去重）、唤醒取消 1 s 防抖、ACTIVE 10 s 无有效状态 → FAULT、
    三路 5 s 静默 → PREPARING_SLEEP → 1.5 s → SLEEPING；仅 ACTIVE 允许发送；时间比较统一无符号差值。
  - `vehicle_power_gate.h`：原子发送许可 `vehiclePowerTxAllowedNow()`、被拦截计数 `vehiclePowerBlockedTxTotal/A/B`、`activeEntrySeq` 快照。
  - `vehicle_power_runtime.h`：极短临界区锁、0x2E1 观察入口、周期推进、离开 ACTIVE 非阻塞清三路 TX 队列（`canTxBarrierMutex` try-lock，
    失败由 supervisor 重试）、黑盒 `BB_CODE_POWER=12`、`vehiclePowerJson()`。
  - `tools/host_tests/test_vehicle_power_fsm_pure.cpp`：T01–T22 + 视频场景回归 A/B/C（纯逻辑虚拟时间，无 sleep）。
- **修改**：
  - `p4_can.h`：`p4CanSendFrame()` / `p4CanSendB()` 在 `twai_transmit_v2()` 前检查 `vehiclePowerTxAllowedNow()`，被拦截返回 `ESP_ERR_INVALID_STATE`；
  - `eap_norestart.h`：删除 `eapNrEarlyFeatureGate/eapNrEarlyColdBootPrime` 冷启动抢跑与 `eapNrBusSlept` 边沿；
    `eapNrBootPrime/eapNrReplayOnce/eapNrOnVehicleWake/eapNrTick` 增加许可检查；stats 加 `powerState/sendPermit`；
  - `can_runtime.h`：nativeA / twai / extra 三路 0x2E1 喂给状态机（先观察再唤醒 supervisor）；supervisor 调用 `vehiclePowerRuntimeTick`，
    仅在 `activeEntrySeq` 变化（进入 ACTIVE）时触发首次 `eapNrBootPrime()` / 之后 `eapNrOnVehicleWake()`；删除旧唤醒分支里的直接补发调用；
  - `web_api.h`：新增 `GET /api/power/status`；`blackbox_pure.h`：新增 `BB_CODE_POWER=12`；
  - `.ino`：启动调用 `vehiclePowerRuntimeInit(millis(), bootResetReason)`，删除 `eapNrEarlyColdBootPrime()` 与 setup 的 `eapNrBootPrime()`。
- **离线测试**（`build/_power_hosttests.log`，exit 0）：全量 9069 checks / 0 失败——新增电源状态机 7387/0、CAN 结构守卫 117/0、
  runtime 916/0、awaypark 214/0、blackbox 122/0、vehicle-detect 45/0、fsd 46/0、replay 159/0、dashboard 28 状态、Settings 9、Pins 26。
- **编译**（只编译，**未刷板**；日志 `build/_power_build_c5.log`、`build/_power_build_c6.log`，源码哈希 `4c29cc1e6168…`）：
  - C5 `B20261230_100238_814_4c29cc1e6168-rev3-c5`：app 1,647,680 B，SHA-256 `7cc0a9f8355f6490b0c1bf4c8946be9dabf664474eece491e479fef20be13cfa`，
    merged SHA-256 `dd5f67fb8d8e2cd7e4a4c050828273a48a8144b993e1c04f032e014bd028ed00`；Sketch 1,646,940 B（34%），RAM 100,488 B（30%）；
  - C6 `B20261230_100418_100_4c29cc1e6168-rev3`：app 1,647,664 B，SHA-256 `08496a83526577a3587694b637d68978e45669a28ed5b35c27364fd500fbf76f`，
    merged SHA-256 `b43a107176f9481923607fb1d507e96f94ce9af4b86e64606d4d15cc0beeb465`；Sketch 1,646,922 B（52%），RAM 100,488 B（30%）。
- **未验证**：未连实车、未道路测试；0x2E1 字段/值表来自工程 DBC 公共参考，未实车核对；开机 0x331 补发时机后移需实车确认；
  上午报告 P0-1（0x331 无 Bus-Off 熔断）未修；当前构建 `P4CAN_SERIAL_DIAGNOSTICS=0`，`[PWR]` 串口日志为空操作，诊断请用 `/api/power/status`
  与黑盒 `BB_CODE_POWER`；`release/` 未重打包。完整报告见 `docs/vehicle-power-state-machine-20261230.md`。
- **刷入**（用户随后指示「固件编译好了就刷进去」，日志 `build/_power_flash.log`）：COM7（USB-Enhanced-SERIAL CH343，ESP32-P4 rev v3.2 / 32MB Flash / MAC `e8:f6:0a:eb:30:ae`）
  用包内 `tools\flash_auto.ps1 -Variant c5 -Port COM7 -Firmware E:\tesla-fsd\p4can-pure-edition-ethm\build\local\rev3-c5\P4-CAN-Universal-v3.29.3.ino.merged.bin` 整片刷入：
  `镜像内嵌构建号: B20261230_100238_814_4c29cc1e6168-rev3-c5` → `Wrote 33554432 bytes (1012175 compressed) at 0x00000000 in 133.7 seconds` →
  `Hash of data verified.` → `[完成] 固件写入成功并已重启。`（exit 0）。整片刷清空 NVS（按既有逻辑首启自动写默认车型 Model Y Legacy，未回读 NVS）；
  刷后 HTTP 访问 `192.168.77.1` / `192.168.4.1` 超时，未做接口核对；未实车验证。
