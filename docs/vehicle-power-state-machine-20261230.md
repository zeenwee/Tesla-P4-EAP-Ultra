# 车辆电源状态机与统一发送权限（CAN 常供电休眠/唤醒管理）— 2026-12-30 实施记录

> 范围声明：本轮改源码、离线测试与文档，并在本机完成 **rev3-c5 / rev3（C6）两版固件编译**；随后按用户指示将 **rev3-c5 新固件整片刷入 COM7（C5 32MB 板）**。
> **未连接实车、未发送任何总线报文、未做道路测试、未提交远程、未发布固件、未重打 `release/` 包**。
> 文中「实测」均指本机离线测试/编译日志；所有与实车行为有关的结论均标为「推断 / 未实车验证」。
> 视频参考数据（393 s 休眠窗口、372 帧原车 0x331、3.6 s 4 帧、6.2 s / 7.29 s 间隔）只作为离线测试的输入模型，
> **不是本项目实车实测**。

---

## 一、原有代码问题分析

### 1.1 没有独立的车辆电源状态机，业务各自判断「醒着」

- `eap_norestart.h` 的 `eapNrVehicleAwake(now)` 只看「任意一路 CAN 最近有帧」，属于 **「收到报文 ≠ 车辆唤醒」** 的宽松口径。
  只要车身/第三路有零星配置报文，就会被当作车辆已醒（对应上午调查报告 P1-1）。
- 多个模块（`can_runtime.h` 监督任务、`eap_norestart.h`、`web_api.h` 等）各自推断车辆状态，没有唯一事实来源，
  且 `canWakeNotifySupervisor()` 会对任何 CAN 帧唤醒监督任务，导致「帧出现 → 立刻进入发送」的路径存在。

### 1.2 冷启动抢跑是死代码，还顶掉了正常的开机补发

- `eapNrEarlyFeatureGate()` / `eapNrEarlyColdBootPrime()`（`eap_norestart.h` 原 L164-205）在 `p4CanAllRunning()` 之前被调用，
  实际上发不出任何帧，却先把 `eapNrBootPrimeDone` 置为 true，使 setup 后续正常的 `eapNrBootPrime()` 直接返回（上午报告 P0-2）。
- 同时 setup（`.ino`）直接调用 `eapNrBootPrime()`，发送时机未经过任何车辆电源状态判断。

### 1.3 没有统一发送权限门，休眠期间业务/定时器/旧任务可绕过

- 业务层有 17 处直接调用 `p4CanSendFrame()` / `p4CanSendB()`，底层 `twai_transmit_v2()` 只有 `p4_can.h` 两处入队点。
  修改前底层不检查任何车辆电源状态，定时器回调、旧任务、补发逻辑只要调用就会入队。
- 进入休眠前没有清理 TWAI 发送队列残留的机制，已入队但尚未发出的帧可能在休眠中继续上总线。
- `eapNrOnVehicleWake()` 在监督任务的多个分支被调用（唤醒边沿 / 冷启动重试耗尽），触发条件来自总线帧边沿或盲定时，
  不是车辆电源状态确认，06/07/08 抖动时容易重复补发 0x331（推断与「保持 P 挡重启 / 休眠后再上车重启 / 锁车后频繁自唤醒」相关）。

### 1.4 时间与诊断

- 超时判断直接比较 `millis()` 数值，没有统一采用无符号差值，计数器回绕时存在误判风险。
- 没有车辆电源状态切换记录、被拦截发送计数、队列清理次数等可观测字段，出问题无法从接口/日志判断状态机处于哪一步。

### 1.5 已知但本轮未修的问题

- 上午调查报告 P0-1：`eapNrTick()` 在 0x331 补发时没有 Bus-Off 熔断/退避，仍可能形成自持重试循环。
  该项不在「车辆电源状态机 + 统一发送权限」任务范围内，**本轮未修**，风险见第七节。

---

## 二、新机制设计

### 2.1 0x2E1 解码（工程 DBC 口径）

依据工程自带 `capture/ref/Model3CAN.dbc`（`BO_ 737 ID2E1VCFRONT_status`）：

- 只接受标准帧、非 RTR、ID = `0x2E1`（`vehiclePowerIsStatusFramePure`），设备自身发出的 0x331/0x399/0x3FD 等不会误判（T21）。
- `data[0] & 0x07` 为 `VCFRONT_statusIndex`，仅 `== 1` 为电源状态页（mux1）；其它页忽略。
- `data[1] & 0x1F` 为 `VCFRONT_vehicleStatusDBG`，分类：
  - `SLEEP` = {1 LOW_POWER_STANDBY, 5 SLEEP_SHUTDOWN, 6 SLEEP_STANDBY, 7 LV_SHUTDOWN}
  - `AWAKE` = {2 SILENT_WAKE, 3 BATTERY_POST_WAKE, 4 SYSTEM_CHECKS, 8 LV_AWAKE, 9..16}
  - `NEUTRAL` = {0 INIT, 17 RESET}（过渡值，清空半截确认，不触发切换）
  - 其它值 = `INVALID` → 立即进入 FAULT（`INVALID_STATUS`）
- 指针为空或 DLC ≠ 8 → `malformed`，忽略且不越界读（T12）。
- 视频中出现的 06 休眠待机 / 07 低压关闭 / 08 低压已唤醒与该表一致；**DBC 为公共参考，实车兼容性未验证**。

### 2.2 状态机（7 状态）

`UNKNOWN / INITIALIZING / ACTIVE / PREPARING_SLEEP / SLEEPING / WAKING / FAULT`

启动：仅 `ESP_RST_POWERON` / `ESP_RST_DEEPSLEEP` 视为正常复位 → `INITIALIZING`；其余复位原因（SW / PANIC / WDT / BROWNOUT / EXT / UNKNOWN 等）→ 直接 `FAULT / ABNORMAL_RESET`。
初始化完成后 `INITIALIZING → UNKNOWN`（`INIT_DONE`）。`INITIALIZING` 期间丢弃所有电源样本（T02）。

关键参数（`vehicle_power_fsm_pure.h`）：

| 常量 | 值 | 作用 |
|---|---|---|
| `VEH_PWR_WAKE_CONFIRM_FRAMES` | 2 | 唤醒需连续 2 帧 AWAKE |
| `VEH_PWR_WAKE_CONFIRM_WINDOW_MS` | 8000 | 唤醒确认窗口 |
| `VEH_PWR_SLEEP_CONFIRM_FRAMES` | 2 | 休眠需连续 2 帧 SLEEP |
| `VEH_PWR_CONFIRM_MAX_GAP_MS` | 8000 | 连续确认最大间隔（超时重新计） |
| `VEH_PWR_CONFIRM_DEDUPE_MS` | 20 | 同一次广播的双路副本/重复帧去重（不重复计数） |
| `VEH_PWR_PREPARE_TO_SLEEP_MS` | 1500 | 准备休眠收尾时间，之后落 SLEEPING |
| `VEH_PWR_STATUS_STALE_MS` | 10000 | ACTIVE 下 0x2E1 无有效更新 → FAULT |
| `VEH_PWR_BUS_SILENT_MS` | 5000 | 三路总线均无帧 → PREPARING_SLEEP |
| `VEH_PWR_WAKE_RETRY_HOLD_MS` | 1000 | 唤醒取消/超时后的防抖保持 |

主要转移：

- `UNKNOWN / SLEEPING / FAULT` 收到首个有效 AWAKE（过防抖）→ `WAKING`（记录 `wakeFromState`，`wakeAttempts++`）；
  8 s 窗口内第 2 帧 AWAKE → `ACTIVE`（`AWAKE_CONFIRMED`，`wakeConfirms++`，`activeEntrySeq++`）。
- `WAKING` 窗口内收到 SLEEP（取消）或 tick 超时 → 回到 `wakeFromState`，`wakeRetryAfterMs = now + 1000`，`wakeCancels++`。
- `ACTIVE` 连续 2 帧 SLEEP → `PREPARING_SLEEP`（`SLEEP_CONFIRMED`）；或 tick 检测到三路总线静默 5 s → `PREPARING_SLEEP`（`BUS_SILENT`）。
- `PREPARING_SLEEP` 连续 2 帧 AWAKE → 回到 `ACTIVE`（`WAKE_CANCELLED`，重新打开发送并触发补发边沿）；1.5 s 到期 → `SLEEPING`（`PREPARE_DONE`）。
- `ACTIVE` 下 0x2E1 超过 10 s 无有效更新 → `FAULT / STATUS_STALE`；收到值不在值表 → `FAULT / INVALID_STATUS`；
  `!canHealthy`（nativeA/twai 未同时就绪）→ `FAULT / CAN_UNHEALTHY`。
- `ACTIVE` 下 AWAKE 帧也会推进连续确认类别，因此 SLEEP/AWAKE 交替无法拼成「连续 2 帧 SLEEP」（T15）。
- `FAULT` 不自动恢复，必须等到真实且经确认的 AWAKE 才会经 `WAKING → ACTIVE` 重新开放。

### 2.3 统一发送权限（可接收 ≠ 可发送；保持供电 ≠ 持续通信）

- 纯逻辑：`vehiclePowerIsSendPermittedPure(f)` **仅 `state == ACTIVE` 返回 true**；`vehiclePowerCacheUsablePure(f, cacheValid)` 仅在 ACTIVE 且缓存有效时可用（T10）。
- 门控放在**所有发送的最终入队点**：`p4_can.h` 的 `p4CanSendFrame()` 与 `p4CanSendB()`，在 `twai_transmit_v2()` 之前：
  ```cpp
  if (!vehiclePowerTxAllowedNow()) { vehiclePowerNoteTxBlocked(bus == p4CanBusB()); return ESP_ERR_INVALID_STATE; }
  ```
  `vehicle_power_gate.h` 用 `__atomic_load_n` 读 `vehiclePowerTxPermit`，用 `__atomic_add_fetch` 累加
  `vehiclePowerBlockedTxTotal / A / B`。业务层不需要逐个改造，任何未走底层两函数的直接 `twai_transmit_v2` 调用已由守卫测试禁止。
- `vehiclePowerSyncPermit(now)` 在锁内把许可原子写为 `state==ACTIVE`；1→0 时记录 `permitClosedMs` / `permitCloseCount++`，
  0→1 时 `activeEntryTotal++`。离开 ACTIVE 的同一帧内许可即关闭，不存在「状态已变但还允许发送」的窗口。
- 发送侧在入队前再次独立检查许可（先读许可再入队），与状态切换并发时最坏结果是被拦截（计数器 +1），不会越权发送（T17）。
- 既有业务层 hold / freshness 闸门保持不变。

### 2.4 进入休眠前清理 TX 队列残留

- `vehicle_power_runtime.h` 的 `vehiclePowerTryFlushTxQueues(now)`：
  - 只在 `vehiclePowerPermitClosedPending`（离开 ACTIVE 的边沿）且 supervisor 侧调用；
  - 以 `xSemaphoreTake(canTxBarrierMutex, 0)` **非阻塞**尝试，拿到锁后对每路 `p4CanHandles[bus] && p4CanOnline[bus]` 调用
    `twai_clear_transmit_queue_v2()`；失败不阻塞、不重入，留给 supervisor 下一拍重试（`FlushAttempts++`，成功 `QueueFlushCount++`、`FlushedCloseCount=closeCount`）。
- 许可关闭后即使队列里还有残留帧，发送任务/业务再次调用 `p4CanSendFrame/B` 也会被门控拦截（T16）。

### 2.5 开机 / 唤醒补发统一由状态机进入 ACTIVE 触发

- 删除 `eapNrEarlyFeatureGate()` / `eapNrEarlyColdBootPrime()`（冷启动抢跑）以及 `eapNrBusSlept` 总线静默边沿分支；
  删除 `.ino` setup 里直接调用 `eapNrBootPrime()` 与 `eapNrTick()` 里的旁路。
- `can_runtime.h` 监督任务每拍（约 100 ms）在 `!canSubsystemBusy` 块内：
  1. 调用 `vehiclePowerRuntimeTick(now, nativeAReady && twaiReady)`（推进超时/静默判定、同步许可、必要时触发队列清理与状态切换日志）；
  2. 读取 `vehiclePowerActiveEntrySnapshot()`（`activeEntrySeq`），**一旦变化**（进入 ACTIVE）：
     - 首次（`!eapNrBootPrimeDone`）调用 `eapNrBootPrime()`（开机 0x331 补发）；
     - 之后调用 `eapNrOnVehicleWake()`（唤醒补发，保留其 1.5 s 多路去重）。
- `eap_norestart.h` 补齐第二道保险：
  - `eapNrBootPrime()` 在 `!vehiclePowerTxAllowedNow()` 时直接返回且**不置** `eapNrBootPrimeDone`；
  - `eapNrReplayOnce()` / `eapNrOnVehicleWake()` 顶部检查许可，未开放直接返回（`eapNrReplaySkip++`）；
  - `eapNrTick()` 顶部最先检查 `!vehiclePowerTxAllowedNow()` → 清空 `eapNrArmedMs / eapNrBurst / eapNrLastReplayMs / eapNrFastUntilMs` 并返回，休眠期间不累计定时任务。
- 0x2E1 观察顺序：nativeA / twai 接收任务先调用 `vehiclePowerObserve2e1*()` 再 `canWakeNotifySupervisor()`，确保监督任务醒来时已能看到最新电源状态。

### 2.6 时间管理

- 所有时间比较转为无符号差值（`(uint32_t)(now - deadline)` / `vpBeforeDeadline`）；`vpNormTime(0) = 1` 避免 0 与未初始化混淆；支持 `millis()` 32 位回绕（T18）。

### 2.7 诊断日志与接口

- **接口**：新增 `GET /api/power/status`（`httpPowerStatus`，`Cache-Control: no-store`），返回 `vehiclePowerJson()`：
  - 顶层：`state / prev / sendPermit / stateAgeMs / transitionCount / activeEntrySeq / lastReason / faultReason / lastClass / lastRaw`
  - `status`：0x2E1 收帧/状态页/接受/异常/非法值/非 mux1 计数、最后帧/状态页时间戳
  - `counters`：`blockedTxTotal/A/B`、`extra331Tx`（replay + boot + wakePrime）、`stock331Rx`、replay ok/fail/busy/skip、boot ok/fail、wakePrime count/ok/fail、wakeAttempts/Confirms/Cancels、faultCount、invalidSamples、ignoredFrames、queueFlushCount、flushAttempts、permitCloseCount、permitClosedAgeMs、sleepEnterAgeMs、wakeConfirmAgeMs、sleepTransitions
  - `policy`：当前生效参数；`boot`：复位原因/复位码/启动次数/掉电次数；`can`：健康状态、native/TWAI 就绪、A/B Bus-Off、recoverySleeping、序列计数。
- `/api/eap-norestart/stats` 增加 `"powerState"` 与 `"sendPermit"` 字段。
- **黑盒日志**：`blackbox_pure.h` 新增 `BB_CODE_POWER = 12`（arg0 = 车辆电源状态，arg1 = (reason<<8)|faultReason），每次状态切换写一条（`vehiclePowerLogTransition`）。
- **串口日志**：`[PWR] boot reset=... state=... tx=...` 与 `[PWR] A -> B reason=... fault=... at ... ms tx=...`。
  **注意**：当前发布构建 `P4CAN_SERIAL_DIAGNOSTICS=0`（`serial_diag.h` 把 `P4CAN_SERIAL_PRINTF` 定义为空操作），
  因此 USB CDC 串口默认看不到这两类日志，请以 `/api/power/status` 和黑盒回读为准；需要串口日志时须以 `-DP4CAN_SERIAL_DIAGNOSTICS=1` 重新编译。

### 2.8 并发保护

- `portMUX_TYPE vehiclePowerMux` 极短临界区（`portENTER_CRITICAL` / `portEXIT_CRITICAL`）只保护 FSM 标量更新与原子许可同步，
  临界区内不调用黑盒、日志、信号量、队列操作；所有日志/JSON/清队列都在锁外执行。

---

## 三、修改文件清单

| 文件 | 类型 | 改动摘要 | 行数 / 换行 |
|---|---|---|---|
| `P4-CAN-Universal-v3.29.3/vehicle_power_fsm_pure.h` | 新增 | 纯逻辑 0x2E1 解码、7 状态 FSM、确认/去重/超时/防抖、发送许可判定、名称函数 | 484 / CRLF 无 BOM |
| `P4-CAN-Universal-v3.29.3/vehicle_power_gate.h` | 新增 | 全局 FSM 实例、原子发送许可、被拦截计数、状态快照 | 57 / CRLF 无 BOM |
| `P4-CAN-Universal-v3.29.3/vehicle_power_runtime.h` | 新增 | 初始化、锁封装、0x2E1 观察、周期推进、非阻塞清 TX 队列、切换日志、`/api/power/status` JSON | 324 / CRLF 无 BOM |
| `P4-CAN-Universal-v3.29.3/p4_can.h` | 修改 | 包含 gate；`p4CanSendFrame()` 与 `p4CanSendB()` 在 `twai_transmit_v2()` 前统一检查 `vehiclePowerTxAllowedNow()`，被拦截返回 `ESP_ERR_INVALID_STATE` | 209 / CRLF 无 BOM |
| `P4-CAN-Universal-v3.29.3/eap_norestart.h` | 修改 | 删除冷启动抢跑与 `eapNrBusSlept` 边沿；`eapNrTick / BootPrime / ReplayOnce / OnVehicleWake` 增加许可检查；stats 加 `powerState` / `sendPermit` | 461 / CRLF 无 BOM |
| `P4-CAN-Universal-v3.29.3/can_runtime.h` | 修改 | nativeA / twai / extra 三路 0x2E1 喂给状态机；`canWakeNotifySupervisor` 按状态机需求唤醒；supervisor 调用 `vehiclePowerRuntimeTick` 并在 `activeEntrySeq` 变化时触发 bootPrime / wake 补发；移除旧 `eapNrOnVehicleWake` 调用点 | 1586 / CRLF 无 BOM |
| `P4-CAN-Universal-v3.29.3/web_api.h` | 修改 | 包含 runtime；新增 `GET /api/power/status` | 8719 / CRLF 无 BOM |
| `P4-CAN-Universal-v3.29.3/blackbox_pure.h` | 修改 | 新增 `BB_CODE_POWER = 12` | 92 / LF 无 BOM（保持原样） |
| `P4-CAN-Universal-v3.29.3/P4-CAN-Universal-v3.29.3.ino` | 修改 | 包含 runtime；启动时调用 `vehiclePowerRuntimeInit(millis(), bootResetReason)`；删除 `eapNrEarlyColdBootPrime()` 与 setup 的 `eapNrBootPrime()` 直接调用 | 544 / CRLF 无 BOM |
| `tools/host_tests/test_vehicle_power_fsm_pure.cpp` | 新增 | T01–T22 + 视频场景回归 A/B/C，虚拟时间无 sleep | 848 / CRLF 无 BOM |
| `tools/host_tests/run_host_tests.ps1` | 修改 | 接入 `test_vehicle_power_fsm_pure.cpp` | 58 / LF 无 BOM |
| `tools/host_tests/check_can_priority.py` | 修改 | 新增发送许可/观察点/单入口/启动顺序结构守卫（117 项） | 91 / LF 无 BOM |
| `docs/vehicle-power-state-machine-20261230.md` | 新增 | 本文档 | LF 无 BOM |
| `README.md` | 修改 | 追加「三十九」节 | 追加 |
| `docs/away-park-upstream-baseline.md` | 修改 | 追加「第四十七节」 | 追加 |
| `build/make_v2_pkg.ps1` | 修改 | 更新 `$note`（2026-12-30 说明段，未运行打包） | 仅文案 |

未改动：任何业务策略逻辑、硬件引脚/配置格式、`release/` 下已有发布包、`tools/flash_auto.ps1`。

---

## 四、新旧逻辑对比

| 维度 | 修改前 | 修改后 |
|---|---|---|
| 车辆醒/睡依据 | 业务各自判断；「任意一路 CAN 最近有帧」即视为醒 | 唯一 FSM：仅 0x2E1 mux1 有效值参与，连续确认 + 去重 |
| 冷启动发送 | 无状态门；冷启动抢跑死代码顶掉 bootPrime | 冷启动 `INITIALIZING → UNKNOWN`，默认禁止发送；异常复位直接 `FAULT` |
| 发送权限 | 无统一门，定时器/旧任务可发 | 底层 `p4CanSendFrame / p4CanSendB` 统一检查，仅 `ACTIVE` 开放；`eapNrTick` 第二道保险 |
| 休眠中收到报文 | 可触发唤醒边沿并恢复补发 | 普通帧不唤醒；SLEEP 维持受限，AWAKE 需 2 帧确认 + 1 s 防抖 |
| 进入休眠动作 | 无队列清理 | 离开 ACTIVE 立即关许可并尝试非阻塞清三路 TWAI TX 队列，失败由 supervisor 重试 |
| 开机/唤醒 0x331 补发 | setup 直接发 / 多分支帧边沿触发 | 统一由 supervisor 观察 `activeEntrySeq` 变化触发：首次 `eapNrBootPrime()`，之后 `eapNrOnVehicleWake()` |
| 总线静默判断 | 旧 `eapNrBusSlept` 单独边沿 | 三路 5 s 静默 → `PREPARING_SLEEP` → 1.5 s → `SLEEPING` |
| 时间比较 | 直接比较 millis 数值 | 统一无符号差值，支持回绕 |
| 诊断可观测性 | 无状态/拦截/清理计数 | `/api/power/status`、`/api/eap-norestart/stats` 新字段、黑盒 `BB_CODE_POWER` |

---

## 五、状态机流程图

```mermaid
stateDiagram-v2
    [*] --> INITIALIZING : 正常复位(INIT)
    [*] --> FAULT : 异常复位(ABNORMAL_RESET)
    INITIALIZING --> UNKNOWN : 初始化完成(INIT_DONE)
    UNKNOWN --> WAKING : 0x2E1 mux1 AWAKE 首帧(AWAKE_OBSERVED)
    SLEEPING --> WAKING : AWAKE 首帧(AWAKE_OBSERVED)
    FAULT --> WAKING : AWAKE 首帧(AWAKE_OBSERVED)
    WAKING --> ACTIVE : 8s内第2帧AWAKE(AWAKE_CONFIRMED)
    WAKING --> UNKNOWN : 超时/收到SLEEP(WAKES回退+1s防抖)
    ACTIVE --> PREPARING_SLEEP : 连续2帧SLEEP(SLEEP_CONFIRMED)
    ACTIVE --> PREPARING_SLEEP : 三路5s无帧(BUS_SILENT)
    PREPARING_SLEEP --> ACTIVE : 连续2帧AWAKE(WAKE_CANCELLED)
    PREPARING_SLEEP --> SLEEPING : 1.5s到期(PREPARE_DONE)
    ACTIVE --> FAULT : 0x2E1 10s无有效更新(STATUS_STALE)
    UNKNOWN --> FAULT : INVALID / CAN_UNHEALTHY
    SLEEPING --> FAULT : INVALID / CAN_UNHEALTHY
    WAKING --> FAULT : INVALID / CAN_UNHEALTHY
    PREPARING_SLEEP --> FAULT : INVALID / CAN_UNHEALTHY
    ACTIVE --> FAULT : INVALID / CAN_UNHEALTHY
    FAULT --> FAULT : 保持受限直至确认AWAKE
```

> 说明：`WAKING` 超时/取消时按 `wakeFromState` 回到 `UNKNOWN / SLEEPING / PREPARING_SLEEP / FAULT` 之一并设 1 s 防抖；
> 上图为可读性只画了回到 `UNKNOWN` 的路径。仅 `ACTIVE` 允许额外发送（`sendPermit=true`）。

发送门控与观察路径：

```mermaid
flowchart LR
    A["业务调用 p4CanSendFrame / p4CanSendB"] --> B{"vehiclePowerTxAllowedNow()"}
    B -- 否 --> C["vehiclePowerNoteTxBlocked(busB)<br/>返回 ESP_ERR_INVALID_STATE"]
    B -- 是 --> D["twai_transmit_v2 入队"]
    E["三路 CAN RX 收到 0x2E1"] --> F["vehiclePowerObserve2e1*()"]
    F --> G["锁内：FSM 更新 + SyncPermit"]
    G -- "离开 ACTIVE (1→0)" --> H["permit=0 + permitCloseCount++"]
    H --> I["锁外：非阻塞清三路 TWAI TX 队列"]
    G -- "进入 ACTIVE (0→1)" --> J["activeEntrySeq++"]
    J --> K["supervisor: 首次 bootPrime / 之后 OnVehicleWake"]
```

---

## 六、编译与测试结果（本机实测）

### 6.1 编译环境与命令

- 工具链：`E:\tesla-fsd\toolchain`（arduino-cli 1.6.0 / ESP32 Core 3.3.12），PowerShell 7。
- 命令（两次构建均 exit 0，源码哈希 `4c29cc1e6168f2c96f750e79ef73f72642bac82cf122536791f8b99024221125`）：
  ```powershell
  Set-Location 'E:\tesla-fsd\p4can-pure-edition-ethm'
  pwsh -NoProfile -ExecutionPolicy Bypass -File 'E:\tesla-fsd\p4can-pure-edition-ethm\build.ps1' -SiliconRevision rev3 -HostedSlave c5
  pwsh -NoProfile -ExecutionPolicy Bypass -File 'E:\tesla-fsd\p4can-pure-edition-ethm\build.ps1' -SiliconRevision rev3 -HostedSlave c6
  ```
  日志：`build/_power_build_c5.log`、`build/_power_build_c6.log`。

### 6.2 构建产物与资源占用

| 变体 | 构建号 | appBytes | Sketch Flash | 全局变量 RAM | 余量 | app SHA-256 | merged SHA-256 |
|---|---|---|---|---|---|---|---|
| rev3-c5 | `B20261230_100238_814_4c29cc1e6168-rev3-c5` | 1,647,680 B | 1,646,940 B（34%，max 4,718,592） | 100,488 B（30%） | 227,192 / 327,680 B | `7cc0a9f8355f6490b0c1bf4c8946be9dabf664474eece491e479fef20be13cfa` | `dd5f67fb8d8e2cd7e4a4c050828273a48a8144b993e1c04f032e014bd028ed00` |
| rev3（C6） | `B20261230_100418_100_4c29cc1e6168-rev3` | 1,647,664 B | 1,646,922 B（52%，max 3,145,728） | 100,488 B（30%） | 227,192 / 327,680 B | `08496a83526577a3587694b637d68978e45669a28ed5b35c27364fd500fbf76f` | `b43a107176f9481923607fb1d507e96f94ce9af4b86e64606d4d15cc0beeb465` |

- elf SHA-256：C5 `43f13c45268fa65ff0853ee1d2f3ab7b02d03ab293972b530a7a86ef717a7414`；C6 `f9ffed70cb4d3fed03a98022c329936fcd14ddb590170b5f44615bdc24b7f984`。
- 相对上一版（C5 `B20261227_151628_358_8fd6fe0ad8c4-rev3-c5`）：Flash +7,732 B，静态 RAM +208 B（C5）/ +200 B（C6）。

### 6.3 宿主离线测试（exit 0，日志 `build/_power_hosttests.log`）

命令：
```powershell
pwsh -NoProfile -ExecutionPolicy Bypass -File 'E:\tesla-fsd\p4can-pure-edition-ethm\tools\host_tests\run_host_tests.ps1'
```

| 测试项 | 结果（通过 checks / 失败） |
|---|---|
| CAN 结构守卫 `check_can_priority.py` | 117 / 0（skipped 0） |
| `test_vehicle_power_fsm_pure.cpp`（新增） | 7387 / 0 |
| `test_away_park_pure.cpp` | 214 / 0 |
| `test_blackbox_pure.cpp` | 122 / 0 |
| `test_vehicle_detect_pure.cpp` | 45 / 0 |
| `test_fsd_policy_pure.cpp` | 46 / 0 |
| `runtime_harness.cpp` | 916 / 0 |
| replay（door_open / live_autopark / live_p_to_d） | 83/0、29/0、47/0（合计 159 / 0） |
| dashboard | 28 状态 / 0 |
| Settings | 9 项 / 0 |
| Pins | 26 项 / 0 |
| **合计** | **9069 / 0，`ALL HOST TESTS PASSED`** |

T01–T22 覆盖（`test_vehicle_power_fsm_pure.cpp`，虚拟时间推进，无 sleep/delay）：

| 编号 | 场景 | 编号 | 场景 |
|---|---|---|---|
| T01 | 冷启动车辆状态未知 → 默认禁止发送 | T12 | DLC 异常 → 不越界、不误切 |
| T02 | 初始化期间收到普通报文 → 不进入活动 | T13 | 电源报文丢失/失效 → 安全受限 |
| T03 | 正常工作状态 → 保持已有行为 | T14 | 休眠期间设备重启 → 不默认恢复发送 |
| T04 | 进入准备休眠 → 主动停止额外发送 | T15 | 状态反复抖动 → 不频繁切换 |
| T05 | 低压关闭后 3.6 s 4 帧配置报文 → 额外发送 0 | T16 | 发送队列残留 → 休眠后不继续发送 |
| T06 | 休眠期间零星报文 → 保持休眠监听 | T17 | 定时器与休眠同时触发 → 无竞态发送 |
| T07 | 休眠期间持续配置报文 → 不恢复发送 | T18 | 时间计数器溢出 → 超时判断正确 |
| T08 | 连续 32 分钟总线静默 → 无主动通信 | T19 | CAN 异常及恢复 → 不错误开放权限 |
| T09 | 明确有效电源恢复 → 正确进入唤醒确认 | T20 | 长期常供电反复休眠/唤醒回归（详见第七节说明） |
| T10 | 唤醒前后缓存无效 → 不使用无效缓存 | T21 | 设备自身报文回环 → 不误判 |
| T11 | 电源状态值异常 → 保持受限 | T22 | 连续多次休眠唤醒 → 无状态泄漏 |

视频场景回归（作为测试输入模型，**非本项目实车实测**）：

- **A**：393 s 休眠窗口内出现 372 帧 0x331，采样 3931 次发送尝试全部被拦截（`allowed=0`，`blocked≥3930`），状态保持受限。
- **B**：LV_SHUTDOWN 后 3.6 s 收到 4 帧 0x331，额外发送 = 0。
- **C**：6.2 s / 7.29 s 间隔：确认按第二帧到达时刻切换；8.1 s 超窗不拼帧；唤醒确认时间戳与 `lastTransitionMs` 绑定。

### 6.4 结构守卫（`tools/host_tests/check_can_priority.py`，117 项全过）

- `eapNrBootPrime();` 不再出现在 `.ino` 启动路径，启动改为 `vehiclePowerRuntimeInit(`；
- supervisor 内存在 `vehiclePowerRuntimeTick(` 与 `eapNrTick();`；
- `eapNrTick` / `eapNrOnVehicleWake` 内含 `vehiclePowerTxAllowedNow()` 且 `eapNrTick` 检查位于 `eapNrReplayOnce(` 前；
- `p4CanSendFrame` 与 `p4CanSendB` 函数体内 `vehiclePowerTxAllowedNow()` 位于 `twai_transmit_v2(` 之前；
- 除 `p4_can.h` 外所有 `.h/.ino` 不得出现 `twai_transmit_v2(`（保证底层单入口门控）；
- `can_runtime.h` 中 `vehiclePowerObserve2e1` 观察点 ≥ 3 处（nativeA / twai / extra）。

### 6.5 刷入记录（2026-12-30，按用户指示）

- 板子：COM7（USB-Enhanced-SERIAL CH343），ESP32-P4 rev v3.2 / 32MB Flash / MAC `e8:f6:0a:eb:30:ae`，对应 rev3-c5 变体。
- 命令（工作目录 `release\P4-3CAN-ETH-WIFI-V2.0`）：
  ```powershell
  pwsh -NoProfile -ExecutionPolicy Bypass -File tools\flash_auto.ps1 -Variant c5 -Port COM7 `
    -Firmware 'E:\tesla-fsd\p4can-pure-edition-ethm\build\local\rev3-c5\P4-CAN-Universal-v3.29.3.ino.merged.bin'
  ```
  日志：`build/_power_flash.log`。
- 结果（exit 0）：`镜像内嵌构建号: B20261230_100238_814_4c29cc1e6168-rev3-c5` →
  `Wrote 33554432 bytes (1012175 compressed) at 0x00000000 in 133.7 seconds` → `Hash of data verified.` → `[完成] 固件写入成功并已重启。`
- 说明：整片刷写会清空 NVS（按 2026-12-27 逻辑首启自动写默认车型 Model Y Legacy，**未回读 NVS**）；
  刷机脚本提示「镜像内嵌构建号与包内 build-info.json 不一致」属预期（本轮未重打 `release/` 包，脚本内旧包仍是 2026-12-29 构建）。
- 刷后尝试访问 `192.168.77.1` / `192.168.4.1` 的 `/api/system/build` 均超时（本机未连板子网络），**未做接口核对**；未实车验证。

---

## 七、风险及待验证事项

1. **0x2E1 口径未实车验证**：mux 页 `data[0]&0x07==1` 与 `vehicleStatusDBG=data[1]&0x1F` 来自工程内公共参考 DBC（`Model3CAN.dbc`），
   若实车不发 mux1 页或值不在 0..17 值表内，FSM 会停留 `UNKNOWN/FAULT` → 不开放额外发送（安全，但 0x331 补发与策略帧不会发）。
   排查请先看 `/api/power/status` 的 `status.frames / statusPages / lastRaw / lastReason / faultReason`。
2. **开机 0x331 补发时机后移**：现在必须等到 2 帧 0x2E1 AWAKE 确认进入 ACTIVE 后才执行 `eapNrBootPrime()`，
   可能晚于车机 MCU 首次锁存 DAS 配置（原冷启动抢跑已删除）。需实车确认开机流程是否仍正常。
3. **P0-1 未修**：上午报告指出 0x331 补发缺少 Bus-Off 熔断/退避的自持循环风险，本轮电源状态机不覆盖该问题，仍需后续处理。
4. **运行时层未主机模拟**：真实 TWAI 队列清理（`twai_clear_transmit_queue_v2` / `canTxBarrierMutex` 竞争）、FreeRTOS 任务并发、
   临界区时序只通过固件编译与结构守卫验证，未在主机运行真实 RTOS 环境。
5. **时间尺度测试为虚拟时间**：32 分钟静默、393 s 窗口、长期休眠循环由纯逻辑虚拟时间覆盖，真机长时间功耗/时序未测。
6. **未实车 / 未整车功耗验证**：已按用户指示刷入 COM7 的 C5 板（32MB），但未装车/未连车；车机重启（①、②）根因未验证，不能用本轮离线结果宣称根因已解决。
7. **串口日志默认不可见**：当前构建 `P4CAN_SERIAL_DIAGNOSTICS=0`，`[PWR]` 串口打印为空操作；请用 `/api/power/status`、`/api/eap-norestart/stats`、黑盒 `BB_CODE_POWER` 排查。
8. **T20 手套箱模式**：代码中没有名为「手套箱供电模式」的独立分支（全局搜索无结果），T20 按「长期常供电反复休眠/唤醒 + 不改 power_mode / 硬件配置」做回归验证。
9. **未重打包**：`release/P4-3CAN-ETH-WIFI-V2.0.zip` 仍是 2026-12-29 构建（18,387,221 B，sha256 `76420f0d…`），本轮未改 `release/`，也**不要**把旧包当作包含本改动的固件。
10. **FAULT 恢复口径**：异常复位（`ABNORMAL_RESET`）后不会自动恢复，必须收到并确认 AWAKE 才经 `WAKING → ACTIVE`；如果实车场景长时间等不到确认，将保持禁止发送（安全优先）。

---

## 八、回滚方案

本工程不是 git 仓库，本轮也未创建 `.bak` 备份。按以下两种方式回滚：

1. **固件回滚（设备侧）**：刷回 `release/P4-3CAN-ETH-WIFI-V2.0/` 内的旧固件（2026-12-29 构建：rev3-c5 merged SHA-256 `67657a5b943386386c4a4a2cba6d8e0e2290a493e8feb67c432bb67f1ebbb262`；
   rev3 merged SHA-256 `f8ba005e8c2460de0c1643cca8ece8b8e0399de97fb1b0a82d4d5aba9e148bc9`）。本轮已把新固件整片刷入 COM7 的 C5 板
   （当前运行 `B20261230_100238_814_4c29cc1e6168-rev3-c5`），设备侧回滚需按此刷回旧固件。
2. **源码回滚**：
   - 删除新增文件：`vehicle_power_fsm_pure.h`、`vehicle_power_gate.h`、`vehicle_power_runtime.h`、`tools/host_tests/test_vehicle_power_fsm_pure.cpp`、本文件；
   - 还原 6 个固件文件：`p4_can.h`、`eap_norestart.h`、`can_runtime.h`、`web_api.h`、`blackbox_pure.h`、`P4-CAN-Universal-v3.29.3.ino`；
   - 还原测试接线：`tools/host_tests/run_host_tests.ps1`、`tools/host_tests/check_can_priority.py`；
   - 回滚后重新编译两版并按旧测试集回归（预期回到 2026-12-27 的 916/214/122/45/46/159 等基线）。

---

## 九、结论

本轮完成了独立车辆电源状态机、底层统一发送权限、休眠前 TX 队列清理、诊断接口/黑盒日志、T01–T22 与视频场景离线回归测试，
并成功编译 rev3-c5 与 rev3 两版固件；随后按用户指示将 rev3-c5 新固件整片刷入 COM7 的 C5 板（`Hash of data verified.`）。离线测试全过（9069 checks，0 失败），
但**未装车、所有实车结论仍待实车验证**；下一步建议连上设备后先看 `/api/power/status` 的 0x2E1 字段与状态迁移，再上实车验证。
