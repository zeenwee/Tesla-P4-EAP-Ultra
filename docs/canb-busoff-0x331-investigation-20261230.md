# P4C5 3CAN 实车 CAN B（底盘）反复 Bus-Off — 与 0x331 补发相关的代码彻查

- 日期：2026-12-30
- 对象：P4C5 3CAN 无线板（16MB/32MB Flash 视变体），面板「设备日志」黑盒截图（07:31–07:36，Bus-Off 累计 7 次，事件 51 条）
- 当前 C5 已刷构建：`B20261227_151628_358_8fd6fe0ad8c4-rev3-c5`（README 第三十七节，整片刷，NVS 清空）
- 性质：**只读代码彻查**。本轮未改任何固件/面板/默认值，未编译、未出包。
- 全文标注：**【实测】** = 截图/代码行号可直接核对；**【推断】** = 由代码逻辑推演、尚未有实车数据闭环。

---

## 一、结论摘要（先回答「是不是 0x331 的补发有问题」）

1. **【推断·高置信】每次 Bus-Off 的应用层触发源就是 0x331 补发。**
   Bus-Off 只可能由「发送错误累计 TEC 到 256」触发，即 CAN B 上必须有一次应用层 TX 正在被硬件不断重发失败。
   截图的 Bus-Off 时间点是 `07:31.6 → 07:32.6 → 07:33.6 → 07:36.6`（间隔 1.0 s、1.0 s、3.0 s），
   与 `eapNrTick()` 的 P 档补发计划 **前 5 帧 200 ms / 之后 2 s / 最后 5 s**（`eap_norestart.h:30-35`）的节奏量级和拐点吻合；
   在 P 档、非 AP、非召唤的状态下，CAN B 上没有其它「自发起周期发送」的路径（其它路径都要 AP/召唤/离车泊入相位/原车帧驱动）。
   最终定案只差一条数据：`GET /api/system/canb-tx.csv`（Bus-Off 时冻结的最近 64 条 CAN B 应用层 TX 记录，含 id/source/relative_ms）。

2. **【实测·代码】0x331 补发本身「不制造错误」，它的问题是「没有熔断」。**
   0x331 只往 TWAI 队列入帧（`twai_transmit_v2(..., wait=0)`，`p4_can.h:193`）；当某一帧在总线上发不出去时，
   ESP-IDF TWAI 驱动会一直重发这一帧直到 TEC 到 256 进入 Bus-Off。Bus-Off 恢复后：
   - `invalidateCanTxStateForCanBRecovery()` 在 CAN B 最近 3 s 内收过帧时会**保留 VH fresh 位**（`can_runtime.h:20-42`、`can_core.h:804`）；
   - 控制器 100 ms 轮询到 `STOPPED` 后立刻 `twai_start_v2`，`twaiReady=true`、`p4CanOnline=true`（`can_runtime.h:1014-1034`）；
   - 监督任务下一拍 `eapNrTick()` 满足条件就再次入帧（`can_runtime.h:1560`、`eap_norestart.h:357-425`）。
   于是形成「入一帧 → 约 0.8 s 重发到 Bus-Off → 约 0.2 s 恢复上线 → 再入一帧」的自持循环，与截图「上线 0.2 s 后 Bus-Off」完全对得上。

3. **【实测·代码】真正决定「为什么发不出去」的是总线/物理层或同 ID 冲突，不是 0x331 的载荷本身。**
   能导致 TEC 涨的情况只有：无人 ACK（无其它活跃节点）、位错误（TX 引脚/收发器/线束不对、或与同 ID 帧抢总线在数据段分叉）。
   截图里 `恢复 → 0.2 s 后上线` 说明恢复很快（总线空闲），且后一次 Bus-Off 前 VH fresh 仍被保留，意味着 **CAN B RX 侧是收得到帧的**
   ——若 RX 正常而 TX 必定失败，优先怀疑 **TX 侧路径**（第一嫌疑：§三十三 把三块板 CAN 默认引脚统一为 2/20、3/21、4/22，整片刷清 NVS 后生效，
   与这块 C5 板实际走线是否一致要用 `GET /api/system/can-gpio` 对照；第二嫌疑：与车端 0x331 同 ID 不同数据的撞帧，见 §四-P1）。

4. **【实测·代码】12-27 的 §二十四/§二十五 让 0x331 补发更容易「顶上去」。**
   - §二十四把 0x331 的 TX 屏障从「CAN A + CAN B 都新鲜」（`CAN_TX_FRESH_BOTH`）放宽为「只要 VH（CAN B）新鲜」（`eap_norestart.h:338-342`、`vehicle_logic.h:6732-6736`）；
   - 让位条件从「原车 2 s 内发过 0x331 就让位」改成「原车在发 **且** 上一次回发入队成功（`tlsscRestoreLastEchoOk`）才让位」（`eap_norestart.h:390-400`）；
   - §二十五的「冷启动抢跑」在本构建里 **一帧也发不出去**（见 §四-P0-2），还顺手把 `eapNrBootPrimeDone` 置 true，把 setup 里正常的 `eapNrBootPrime()` 也顶掉了。
   - 0x331 补发代码在 §三十五 / §三十六 / §三十七 三个构建之间 **完全相同**；差异只在默认值/默认车型（见 §五）。

5. **【实测·代码】另一个 §三十六 新默认带来的 CAN B 周期发送源要一并排除：离车泊入（SWC 上滑默认开）。**
   `awayParkSwcEnabled=true`、`awayParkSwcSource=SCROLL_UP`（`vehicle_logic.h:1245-1246`），
   方向盘上滑会把 `awayParkManualSlot` 置 true（`vehicle_logic.h:4626-4632`），
   行车/非 P 时 `autoFlowTrigger` 即可成立（`vehicle_logic.h:5841-5847`），进入 WAIT_EXIT 注入会话，
   熄火前 `awayParkResendTick()` 还会 1 s 一帧补 0x293（`vehicle_logic.h:4166-4192`）。
   它不碰 0x331（`vehicle_logic.h:5477` 明确拒绝），但同样会往 CAN B 发帧。是否触发过看 `GET /api/away-park/stats` 的 `phase/swcHits/manualSlot`。

---

## 二、0x331 的 4 条发送路径（全量）

| # | 入口 | 触发 | 发送函数 | 门控 | 位置 |
|---|------|------|----------|------|------|
| 1 | `eapNrBootPrime()` | setup 最优先 | `canTxTwaiBootTransmit` ×10，间隔 20 ms | `eapNrEnabled && eapNrFrameValid && bannedCar && tlsscRestoreEnabled && activeCanBIsChassis() && twaiReady && !hold && !passive` | `eap_norestart.h:126-162` |
| 2 | `eapNrEarlyColdBootPrime()` | `.ino` 配置加载前 | 先只装 CAN B → 再调 #1 | profile 支持 + NVS `features/cfg3282` 或旧键门控 + 缓存帧有效 | `eap_norestart.h:187-205`，`.ino:326-327` |
| 3 | `eapNrOnVehicleWake()` | 监督任务唤醒边沿 / `eapNrTick` 独立唤醒边沿 | `canTxTwaiBootTransmit` ×10，间隔 20 ms，**阻塞 `delay(20)`** | 同上 + 1.5 s 去重 | `eap_norestart.h:213-257`，`can_runtime.h:1468-1477` |
| 4 | `eapNrTick()` | 监督任务每 100 ms | `eapNrReplayOnce` → `canTxTwaiTransmitWithMaskTagged(&out, epoch, CAN_TX_FRESH_VH, TLSSC)` | `enabled/prereq/chassis/twaiReady/!hold/!passive` → `awake` → `parkedIdle` → 非 `stockFresh&&echoOk` | `eap_norestart.h:329-425`，`can_runtime.h:1560` |
| 5 | `doInjectTlsscRestore()`（被动回发） | CAN B 每收到一帧原车 0x331 | 同上（VH 屏障） | 收到原车帧、`patched0 != src.data[0]`、`twaiNonSummonAdmissionOpen()` | `vehicle_logic.h:6712-6738`，`can_runtime.h:868-871` |

发送节奏（`eap_norestart.h:27-42`）：
- 快铺窗口：boot/wake prime **只要发出 ≥1 帧**就开 60 s、10 Hz、最多 600 帧（`eap_norestart.h:154-161`、`249-256`、`403-409`）。
- P 档窗口（原车 0x331 断流 >2 s 才进）：第 1–5 帧 200 ms，第 6–25 帧 2 s，第 26–40 帧 5 s，总窗口 120 s，最多 40 帧（`:410-425`）。
- 原车 0x331 2 s 内有帧且 `tlsscRestoreLastEchoOk=true` → 让位并清 `armedMs/burst/lastReplayMs`（`:390-400`）。

屏障与物理发送（`can_core.h:375-394` → `p4_can.h:189-197`）：
- `canTxTwaiTransmitWithMaskTagged` 只查 `canTxAdministrativeHold`、`twaiReady`、`canTxBarrierAllowsMaskedPure(epoch, mask)`（`p4can_core_state.h:40-45`）；
- 真正入队还要过 `p4CanSendB()` 里的 **`p4CanAllRunning()`**（`p4_can.h:50-52, 192`）= `p4CanOnline[0] && p4CanOnline[1] && p4CanOnline[2] && p4CanExtraFresh`；
  其中 `p4CanOnline[b]` 在 `p4CanInstall()` 成功时直接置 true（不看有没有收到帧，`p4_can.h:84`），
  `p4CanExtraFresh` 只有在 CAN 3 收到过帧后置 true（`can_runtime.h:422`），且在 `p4CanInstall(extra)` 时清零（`p4_can.h:82`）。
- `twai_transmit_v2(handle, &f, 0)` 返回 `ESP_OK` 只代表 **进了 TX 队列**（`wait=0`，非阻塞），不代表总线上发成功。

---

## 三、截图逐条解读与 Bus-Off 状态机

截图（新→旧）：`07:36.6 恢复 7` / `07:36.6 Bus-Off 7` / `07:33.8 上线` / `07:33.6 恢复 6` / `07:33.6 Bus-Off 6` / `07:33.6 离线` /
`07:32.8 上线` / `07:32.6 恢复 5` / `07:32.6 Bus-Off 5` / `07:32.6 离线` / `07:31.8 上线` / `07:31.6 恢复 4`（更早 3 次在屏幕下方）。

按时间正序还原：
- 07:31.6（同拍）：离线 → Bus-Off #4 → 恢复 #4（后两条被截屏下边缘截断，只显示恢复）
- 07:31.8 上线（= 恢复 #4 后 0.2 s）
- 07:32.6 离线 → Bus-Off #5 → 恢复 #5
- 07:32.8 上线
- 07:33.6 离线 → Bus-Off #6 → 恢复 #6
- 07:33.8 上线
- 07:36.6 Bus-Off #7 → 恢复 #7（这次 250 ms 黑盒轮询没抓到「离线」瞬间，见下）

事件来源（`web_api.h:1187-1247`，250 ms 轮询一次）：
- 「上线/离线」= `p4CanOnline[bus]` 变化（`BB_CODE_CAN_LINK`），**是控制器状态，不是 RX 帧新鲜度**；
- 「Bus-Off · 累计 N」= `p4CanBusOffCount[bus]` 变化；「恢复 · 累计 N」= `p4CanRecoveries[bus]` 变化。

状态机（`can_runtime.h:957-1039`，CAN B 任务每 100 ms 查 `twai_get_status_info_v2`）：
1. `TWAI_STATE_BUS_OFF` → `twaiReady=false`、`p4CanOnline[B]=false`（离线）、`canTwaiBusOffCount++`、`p4CanBusOffCount[B]++`（Bus-Off）、
   冻结 TX 追踪/快照、`invalidateCanTxStateForCanBRecovery()`、`twai_initiate_recovery_v2()` 成功则 `p4CanRecoveries[B]++`（恢复）。
2. `TWAI_STATE_STOPPED` → `twai_start_v2()` 成功 → `twaiReady=true`、`p4CanOnline[B]=true`（上线）。
3. 其它（RECOVERING 等）→ `twaiReady=false; p4CanOnline=false`。

为什么 `离线` 有时看不到：Bus-Off 检测（100 ms 拍）到 `STOPPED` 重启（下一 100 ms 拍）之间的 online=false 窗口约 100 ms，
250 ms 的黑盒轮询可能正好错过；但 Bus-Off/恢复两个计数器是同步 +1 的，所以一定成对出现。

0.2 s 恢复、0.8 s 再掉线的时间结构（【推断】）：
- 每帧向 TWAI 队列入队后，发送失败由驱动自动重发；TEC 每失败一次 +8，需 32 次（≈0.8 s，受总线负载影响）进入 Bus-Off；
- 恢复在总线空闲时很快（128×11 位隐性，几 ms～几十 ms），每 100 ms 拍一次，所以「恢复→上线」约 0.2 s；
- 上线后监督任务（每 100 ms）的 `eapNrTick()` 在期就到点入下一帧 → 下一个约 1 s 周期；
- 当 `eapNrBurst` 到 5 之后周期由 200 ms 变 2 s，所以出现 `33.6 → 36.6`（3.0 s）的长间隔。

---

## 四、代码问题清单（按严重度）

### P0-1 `eapNrTick` 没有任何 Bus-Off 熔断 / 退避，形成自持循环
- 证据：`eapNrTick()`（`eap_norestart.h:357-425`）只看开关、`twaiReady`、`awake`、`parkedIdle`、`stockFresh&&echoOk`，**不看 Bus-Off 次数、不看重试失败、不看 TEC**。
- Bus-Off 恢复保留 VH fresh：`invalidateCanTxStateForCanBRecovery` → `invalidateCanTxStateInternal(SUMMON_BUS_B)`（`can_runtime.h:213-220, 31-42`）；
  `canPhysicalFreshMaskNow` 只看 `lastCanBFrameMs` 是否在 `RECOVERY_BUS_FRESH_MS=3000 ms` 内（`can_core.h:804`），是就保留 VH 位。
- 后果：CAN B RX 仍在收帧（或刚收过）时，每次 Bus-Off 重启后 `eapNrTick` 可以立刻再发 0x331，直到 40 帧窗口耗尽或被 `stockFresh&&echoOk` 清窗后再次开窗。
- 同类设计前例：`vehicle_logic.h:5575-5577` 注释记载 12-19「往 PARTY 回发 0x30A → CAN3 每轮掉线 1 次，实测 7 次还原 7 次 bus-off」——同一个「发送失败 → 驱动重发 → Bus-Off」机制。

### P0-2 「冷启动抢跑」实为死代码，还顶掉了正常的 `eapNrBootPrime()`，60 s 快铺窗口永远不开
- 证据 1：`.ino:326-327` 在**三路 CAN 安装循环（`.ino:409-421`）之前**调 `eapNrEarlyColdBootPrime()`；
  该函数只装 CAN B（`eap_norestart.h:197-201`）→ 此时 `p4CanOnline[0]=false`、`p4CanOnline[2]=false`、`p4CanExtraFresh=false`
  → `p4CanSendB()` 里的 `p4CanAllRunning()` 直接返回 false → `twai_transmit_v2` 根本不会被调用，10 帧全部 `ESP_ERR_INVALID_STATE`（`eap_norestart.h:141-153`）。
- 证据 2：`eapNrBootPrime()` 第一行就置 `eapNrBootPrimeDone = true`（`eap_norestart.h:128`）——早读路径一旦进门，后面 `.ino:427` 的正常 `eapNrBootPrime()` 立刻 return。
- 证据 3：就算早读路径没进门，`.ino:427` 的 `eapNrBootPrime()` 同样过不了 `p4CanAllRunning()`：此时 CAN 任务还没创建（`.ino:431`），`p4CanExtraFresh` 必为 false（刚在 `p4CanInstall(extra)` 里被清，`p4_can.h:82`），CAN 3 一帧都还没收过。
- 后果：
  - 开机 10 帧 0x331 实际**一帧都没发出去**（`bootOk=0`，`bootFail=10` 或 0；`bootCaptureMarkOnce(&bootCapEapPrimeMs)` 永不触发）；
  - `sent==0` → 不设 `eapNrFastUntilMs`（`eap_norestart.h:154-161`）→ **开机后没有 60 s 10 Hz 快铺**，直接落进 P 档 5 帧 200 ms / 2 s / 5 s 窗口；
  - §二十五「冷启动抢跑」在实车上没有生效（README 第三十七节 NVS 回读只能证明默认车型写入了，不能证明 0x331 发了）。
- 验证点：`GET /api/eap-norestart/stats` 的 `bootOk` 应为 0、`bootFail>0`、`bootPrimeDone=true`、`fastSent=0`、`fastLeftMs=0`。

### P1-1 `awake` 门是「任意一路有帧」，不是「CAN B 有帧」
- `eapNrVehicleAwake()`（`eap_norestart.h:319-325`）只要 CAN A / CAN B / CAN C 任意一路 1.5 s 内有帧就返回 true；
  真正限制发送的只有屏障里的 VH fresh（CAN B 收过帧）。
- 风险场景：车身（A）/第三路（C）有周期帧、底盘（B）静默或在唤醒过渡期时，P 档窗口仍会往底盘灌 0x331；
  底盘当时若没有其它活跃节点 ACK（或收发器/线束未就绪），TEC 立刻从 0 涨到 256 → Bus-Off 循环。
  （本截图循环里 VH fresh 被保留说明当时 CAN B 收得到帧，所以此条是并列风险，不是本案唯一解释。）

### P1-2 `tlsscRestoreLastEchoOk` 以「入队成功」为准，而不是「发出成功」
- `doInjectTlsscRestore()` 里 `tlsscRestoreLastEchoOk = (err == ESP_OK)`（`vehicle_logic.h:6737`），而 `err` 是 `twai_transmit_v2(..., 0)` 的返回值——
  只表示进了队列。物理发送失败、驱动重发、Bus-Off 时，`echoOk` 仍然是 true。
- 连锁反应：`eapNrTick()` 的让位条件是 `stockFresh && echoOk`（`eap_norestart.h:395`），`echoOk=true` 会让主动补发退让；
  但 `echoOk=false`（入队失败/被闸门挡）时又不清窗，继续 10 Hz/P 窗口重放——两头都不反映真实发送结果。
- 另外 `echoOk` 初值 false（`vehicle_logic.h:6706`），开机后到第一帧原车 0x331 回发成功前，`stockFresh` 为真也不会让位。

### P1-3 12-27 §二十四 放宽 0x331 屏障到 VH-only：唤醒早期 CAN A 没帧时也会发
- `eapNrReplayOnce` 与 `doInjectTlsscRestore` 由 `canTxTwaiTransmit()`（BOTH，CAN A+B 都新鲜）改成 `CAN_TX_FRESH_VH`（`eap_norestart.h:338-342`、`vehicle_logic.h:6732-6736`）。
- 旧版（`build/_bak_eap_wakefix/eap_norestart.h` 12-26 18:49 备份）里：`eapNrReplayOnce` 用 `canTxTwaiTransmit(&out, epoch)`（BOTH）；
  `eapNrTick` 只要 `stockFresh` 就让位；没有 `eapNrBusSlept` 独立唤醒边沿、没有冷启动抢跑；60 s 快铺窗口已有。
- 影响：整车唤醒早期（CAN A 还没来帧、只有 CAN B 零星帧）补发更激进，撞上「底盘尚未完全起来」的概率更大。

### P1-4 与车端 0x331 同 ID、载荷故意不同 → 撞帧会互相打位错误
- 0x331 是车端 DAS 自己也在发的帧；我们回发/重放的载荷 `data[0]` 低 6 位被改成 FSD 等级（默认 0x1B，`vehicle_logic.h:6719-6729`、`eap_norestart.h:302-303`）。
- 两节点同 ID 同时发、数据分叉：在数据段第一个不同位，发隐性位的一方检测到位错误 → TEC+8 并主动发错误帧；对方帧被打断同样报错。
  若两边都自动重发且间隔相同，会连续对撞直至 Bus-Off（【推断】；取决于车端 0x331 实际周期是否与补发窗口对上）。
- 让位条件改严（§二十四）后，`echoOk=false` 时快铺/P 窗口不会退让，同 ID 共存时间变长，撞帧面变大。
- 缓解现状：原车 0x331 2 s 内有帧且 `echoOk=true` 时 `eapNrTick` 不回发；`doInjectTlsscRestore` 仅在收到原车帧后立刻回发（1:1）。
- 12-24 已取消「驻车 0.5 s 限流」（`vehicle_logic.h:6699-6701`），车每来一帧 0x331 就立刻回一帧。

### P2-1 §三十六 新默认「离车泊入开 + 方向盘确认键开=上滑」新增 CAN B/BODY 发送面
- 默认值：`awayParkEnabled=true`、`awayParkSimulationEnabled=true`、`awayParkSwcEnabled=true`、`awayParkSwcSource=AWAY_PARK_SWC_SCROLL_UP_PURE(3)`（`vehicle_logic.h:1176-1177, 1245-1246`）。
- `awayParkSwcObserve()` 在任意 0x3C2 mux1 帧上命中 `awayParkSwcConfirmPure` 就置 `awayParkManualSlot=true`（`vehicle_logic.h:4626-4632`）。
- `awayParkTick()` 的 `autoFlowTrigger = enabled && !parked && stockFresh && (manualSlot || rawTrigger)`（`vehicle_logic.h:5841-5847`）——非 P 档即可进 WAIT_EXIT（`:5865-5873`）。
- 注入会话里会发 0x293（1 s 兜底重发，`:4166-4192`）、0x30A/0x3C2/0x102/0x2E1/0x3A1（原车帧回发/还原，`:5473-5600`）；都走 `p4CanSendFrame`/`p4CanSendB`，不碰 0x331（`:5477`）。
- 这个改动在 §三十五 及以前默认是关的，是 §三十六 起新增的行为；它与 bus-off 的直接因果关系未证，**但必须用 `/api/away-park/stats` 排除**：
  看 `phase`（是否非 IDLE）、`swcHits`（上滑命中次数）、`manualSlot`。

### P2-2 0x331 被 `p4CanAllRunning()` 绑死三路
- `p4CanSendB` 要求三路 `p4CanOnline` 全 true 且 `p4CanExtraFresh`（`p4_can.h:50-52, 192`）；`p4CanOnline` 只是「驱动装上了」，不代表有帧。
- 这既是 P0-2 的根因，也意味着：三路任一条 `p4CanOnline=false`（例如 CAN A/C 正在初始化、或某路停过），0x331 就一条都发不出去；
  反过来只要三路驱动装上且 CAN 3 曾收过一帧，即使底盘总线完全无 ACK，0x331 也会往底盘灌帧。

### P2-3 `parkedIdle` 依赖的 `gateParked` 在信号失效时会回落「假设 P 档」
- `tlsscParkedIdleNow() = gateParked && !gateAPActive && !gateSummoning`（`vehicle_logic.h:6708-6710`）；
  恢复失效时 `gateParked = true`（`can_runtime.h:62-66`）。车机没上电/没有档位帧时，`parkedIdle` 仍可能为真，
  叠加 P1-1 的「任意一路 awake」就会在底盘未就绪时发 0x331。

---

## 五、与「上一个版本」的差异对照（按用户说的可能是哪一版）

当前 C5 板上是 §三十七 的 `B20261227_151628_358_8fd6fe0ad8c4-rev3-c5`；0x331 补发代码与 §三十六（`B20261227_150235_200`）、
§三十五（`B20261227_145019_166`、`01550d577dfd…`）**完全一致**。差异只在别的部分：

| 「上一个版本」 | 与当前版本的差异 | 与 Bus-Off 的关系 |
|---|---|---|
| §三十六 `B20261227_150235_200`（C5 单包） | `.ino` 多了「首启把默认车型 Model Y Legacy 写 NVS」+ dashboard 文案 | **整片刷后 §三十六 会停在选车型页（`SAFE SETUP MODE`，`.ino:313-314` 直接 return，CAN 全部不安装、不发帧）**；§三十七 不停那一页、自动进正常模式，于是 0x331 补发、离车泊入等全部开始工作。若上一版当时没点选车型/没重启，就「看不到 bus-off」——这是最可能的「上一版没出现」解释之一 |
| §三十五 `B20261227_145019_166` / §三十四 `01550d577dfd…` | 1) §三十六 五项默认值（Wi-Fi autooff=0、蓝牙开、离车泊入开/注入开、SWC 上滑默认开）；2) §三十七 默认车型自动写 NVS | 0x331 代码不变；新增离车泊入默认开（P2-1）与「不再停选车型页」 |
| 12-26 及更早（`_bak_eap_wakefix` 之前，例如 12-24 两轮后的包） | §二十四（VH-only 屏障 / echoOk 让位 / 独立唤醒边沿）、§二十五（冷启动抢跑，实为死代码） | **若「上一个版本」是这一档，0x331 补发就是唯一相关大改**：发送条件更宽、让位更不敏感、唤醒可另起 10 帧 |

12-27 之前的 0x331 备份对照（都在 `build/`）：
- `_bak_eap_hardening/eap_norestart.h`（12-24 11:55）：无 60 s 快铺窗口；`eapNrReplayOnce` 用 `canTxTwaiTransmit`（BOTH）；`if (stockFresh)` 就让位。
- `_bak_eap_wakefix/eap_norestart.h`（12-26 18:49，§二十四 改动前）：有 60 s 快铺窗口、有唤醒补发，但仍是 BOTH 屏障 + `if (stockFresh)` 让位 + 无独立唤醒边沿 + 无冷启动抢跑。
- `_bak_eap_coldboot/eap_norestart.h`（12-26 19:10，§二十五 改动前）：已含 §二十四 的 VH-only + `eapNrBusSlept`。

---

## 六、给实车取证用的字段对照（一次抓齐即可定案）

板子热点 `JIANG-P4-3can` / `12345678`，手机连上后浏览器打开 `http://192.168.4.1`：

1. **`GET /api/system/canb-tx.csv`（最关键）**：Bus-Off 时冻结的最近 64 条 CAN B 应用层 TX 记录。
   列：`seq,relative_ms,uptime_ms,id,source,dlc,result,result_name,raw`（`web_api.h:1789-1830`）。
   判读：
   - 末尾（`relative_ms` 接近 0 / 负值）是 `0x331`、`source=TLSSC`（枚举 4，`can_core.h:208-220`）→ 确认是 0x331 补发触发；
   - 记录之间的 `relative_ms` 间隔看是 200 ms / 2 s（主动 P 窗口）还是紧跟原车帧（回发）；
   - 若出现 `0x293 / 0x30A / 0x3C2 / 0x102 / 0x2E1 / 0x3A1 / 0x3F8 / 0x3FD` 等 → 另有发送源（离车泊入 / R79 / 其它），按 source 与 `relative_ms` 区分；
   - `result_name` 若为 `OK`（入队成功）但随后 Bus-Off → 说明硬件层发送失败，不是门控拒发。
2. **`GET /api/system/stats`**（`web_api.h:1526-1584`）：
   - `twaiBusOffSnapshotTxErr`（应≈256）、`twaiBusOffSnapshotRxErr`、`twaiBusOffSnapshotTxFailed`、`twaiBusOffSnapshotArbLost`、`twaiBusOffSnapshotBusError`、
     `twaiBusOffSnapshotAlertSeenMask/BatchMask`（是否出现过 TX_FAILED / ERR_PASS / BUS_ERROR 告警）、`twaiBusOffSnapshotRxGapMs`（Bus-Off 前 CAN B 最近一帧距今 ms——判断 RX 是否活跃）；
   - `canBLastRxGapMs / canBMaxRxGapMs`、`twaiTrafficOnline / twaiTrafficAgeMs`、`twaiReady`、`twaiTxErrorCounter`、`twaiBusOffCount/twaiStoppedCount/twaiRestartOkCount`；
   - 若 `twaiBusOffSnapshotRxGapMs` 很小（几十 ms）→ RX 活着；`twaiBusOffSnapshotBusError` 远大于 0 → 位/格式错误（TX 路径或撞帧）；几乎为 0 而 `TxFailed` 涨 → 无 ACK。
3. **`GET /api/eap-norestart/stats`**（`eap_norestart.h:438-489`）：
   - 判「是谁发的」：`replayOk/replayFail/replayBusy` 增长 → 主动补发；`stockRx` 增长而 `replayOk` 不动、`echoOk=true` → 被动回发；
   - 判 P0-2：`bootOk`、`bootFail`、`bootPrimeDone`、`fastSent`、`fastLeftMs`；
   - 判状态：`enabled/prereq/banned/restore/parkIdle/stockFresh/echoOk/sleeping/busAwake/cacheValid/cacheHex/burst/windowLeftMs/lastErrName`。
4. **`GET /api/system/can-gpio`**：`active` 的 `tx [2,3,4] / rx [20,21,22]` 与 `defaults`、`saved` 是否一致；对照 C5 板丝印/实际接线。
5. **`GET /api/away-park/stats`**：`phase`（IDLE？）、`swcHits`、`manualSlot`、注入/发送计数。
6. **`GET /api/system/events.csv`**：完整黑盒事件（含被截屏切掉的 #1–#3 时间点与离车泊入/网络类事件，`web_api.h:1251+`）。
7. **`GET /api/system/board`**、**`GET /api/system/build`**：确认板型和构建号（`buildId` 应为 `B20261227_151628_358_8fd6fe0ad8c4-rev3-c5`）。

---

## 七、修复建议（本轮只出方案，未改代码）

按优先级：
1. **给 0x331 补发加 Bus-Off 熔断/退避**（P0-1）：在 `eapNrReplayOnce` 入队后若 300 ms～1 s 内 `canTwaiBusOffCount` 增长
   → 置 `eapNrCooldownUntilMs = now + N 分钟`（或直到收到原车 0x331/整车重新唤醒）并跳过主动补发；连续 2 次直接停整个窗口。
   注意封面：其它电源/配置恢复路径里没有重置该计数器的地方，以 `p4CanBusOffCount[p4CanBusB()]` 为准。
2. **修冷启动抢跑与 boot prime**（P0-2）：
   - `eapNrEarlyColdBootPrime()` 在「只有 CAN B 已安装」时不可能发出去（`p4CanAllRunning` 必 false）——要么等三路安装完再 prime，要么让 boot 路径不要求 `p4CanExtraFresh`（仅 CAN B 在线 + epoch 校验即可），
   - `eapNrBootPrimeDone` 在真正发出 ≥1 帧（或至少尝试完成）之后才置 true，避免顶掉 `.ino:427` 的正常 prime；
   - 若保留早期抢跑，明确它发不出去时不要设 `eapNrBootPrimeDone`。
3. **把 `awake` 门收紧为「CAN B 有新鲜帧」**（P1-1）：与 VH 屏障一致，避免车身/第三路有帧但底盘静默时往底盘灌 0x331。
4. **回发成功判定改用真实发送结果**（P1-2）：用 `TWAI_ALERT_TX_FAILED / tx_failed_count` 变化或 `twai_status_info_t` 判断，而不是 `twai_transmit_v2` 返回值。
5. **物理层核对（最可能解释「为什么发不出去」）**（P1-4/§三十三）：
   - 用 `/api/system/can-gpio` 对照这块 C5 板实际 CAN 接线；
   - 若 C5 硬件仍走旧脚（旧默认是车身 4/5、底盘 2/3、扩展 26/27），整片刷后 NVS 清空会启用了新默认 2/20、3/21、4/22——
     可在面板「设置 → CAN 引脚 → 恢复默认引脚」不对时应改回实际引脚（写 NVS `p4gpio/map`）验证；
   - 若引脚正确，则查底盘收发器/线束/终端电阻，以及是否与车端 0x331 撞帧（用 canb-tx.csv 的 relative_ms 与原车帧周期对照）。
6. **临时规避**：面板关闭「TLSSC 免重启（0x331 补发）」开关（写 NVS `features/eapNrOn=false`，`eapNrDefV1=1`），观察 Bus-Off 是否消失——这能直接验证因果。
7. **§二十四/§二十五 是否回退**：如果验证是「VH-only 放宽 + echoOk 让位」带来的，可先回退这两点（恢复 BOTH 屏障 + `stockFresh` 单独让位），保留其余。

---

## 八、关键代码定位索引

| 主题 | 文件:行 |
|---|---|
| 0x331 常量与节奏（200 ms×5 / 2 s×25 / 5 s×40 / 60 s 快铺） | `P4-CAN-Universal-v3.29.3/eap_norestart.h:27-42` |
| `eapNrBootPrime`（早置 done / bootOk / fast 窗口） | `eap_norestart.h:126-162` |
| 冷启动抢跑（只装 CAN B → 调 bootPrime） | `eap_norestart.h:170-205`，`.ino:322-327` |
| 唤醒补发（10 帧×20 ms，阻塞） | `eap_norestart.h:213-257`，`can_runtime.h:1468-1477` |
| `eapNrReplayOnce`（VH 屏障 / `CAN_TX_FRESH_VH`） | `eap_norestart.h:329-353` |
| `eapNrTick`（awake / parkedIdle / 让位 / 快铺 / P 窗） | `eap_norestart.h:357-426` |
| `eapNrJson` 统计字段 | `eap_norestart.h:438-489` |
| 被动回发 `doInjectTlsscRestore`（无条件限流 + echoOk） | `vehicle_logic.h:6694-6738` |
| `tlsscParkedIdleNow` | `vehicle_logic.h:6708-6710` |
| `tlsscRestoreLastEchoOk` 定义 | `vehicle_logic.h:6706` |
| `p4CanSendB` / `p4CanAllRunning` / `p4CanInstall` | `p4_can.h:50-52, 63-89, 189-197` |
| `p4CanInstall(extra)` 清 extraFresh、CAN3 收帧置 extraFresh | `p4_can.h:82`，`can_runtime.h:422` |
| 屏障判定 / epoch 失效保留 fresh 位 | `p4can_core_state.h:11-57` |
| `CAN_TX_FRESH_VH=0x02` 与 CAN B 新鲜标记 | `p4can_core_state.h:12`，`can_runtime.h:800` |
| Bus-Off 处理（离线/Bus-Off/恢复/重启/上线） | `can_runtime.h:957-1039` |
| `canTwaiHandleAlerts`（Bus-Off 冻结 TX 追踪/快照） | `can_runtime.h:349-364` |
| `canBTraceFreezeBusOff`（64 条） | `can_runtime.h:294-305`，`can_core.h` 的 `CAN_B_TX_TRACE_CAPACITY=64` |
| 恢复失效保留 physical fresh（3 s） | `can_runtime.h:20-42`，`can_core.h:804` |
| 监督任务唤醒边沿 / 100 ms 调 `eapNrTick` | `can_runtime.h:1432-1540, 1560-1562` |
| 0x331 接收分发（`eapNrObserve331` + 回发） | `can_runtime.h:868-871` |
| 离车泊入默认开 / SWC 上滑 / 自动触发 / 0x331 禁发 | `vehicle_logic.h:1176-1177, 1245-1246, 4626-4632, 5841-5873, 5477` |
| 离车泊入 0x293 1 s 兜底重发 | `vehicle_logic.h:4166-4215` |
| 黑盒事件（上线/离线/Bus-Off/恢复，250 ms 轮询） | `web_api.h:1187-1247` |
| stats 字段（TWAI 计数、Bus-Off 快照、RX gap） | `web_api.h:1526-1584` |
| canb-tx.csv 导出（64 条，含 relative_ms） | `web_api.h:1789-1830` |
| 默认引脚统一（2/20, 3/21, 4/22）与 NVS 优先 | `pin_config.h:20-26`，`can_gpio.h:20-28, 146`，README §三十三 |
| 默认值调整（awayPark/SWC/WiFi/BT）与默认车型 | README §三十六、§三十七 |

---

## 九、待用户提供 / 待确认

1. 「上一个版本」具体是哪个包/构建号（§三十六 C5 单包？§三十五？12-26 那版？）——决定 §五 的对照结论。
2. 第六节的 1~6 号接口数据（至少 `canb-tx.csv` + `stats` + `eap-norestart/stats` + `can-gpio`）。
3. 复现时车辆状态：是冷启动上电瞬间（07:31 前）、停车 P 档、还是行驶/开 AP；是否插着底盘 CAN 线、板子实际引脚与接线。
4. 关闭 0x331 补发开关后是否仍会 Bus-Off（最直接因果验证）。
