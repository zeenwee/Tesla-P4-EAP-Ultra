# -*- coding: utf-8 -*-
"""离车泊入（away park）状态机模拟验证（纯 Python 复刻当前固件逻辑）。

用途：不依赖板子，对 on-device 逻辑做场景回归：
  - 持续条件放宽（ready 抖动 / 车位失效宽限 3.5s）
  - B1 自动流程 happy path（开门→关门→500ms 去抖→20s→BEGIN→PARKING→DONE）
  - 手动开始：无车位被拒 / ARMED→BEGIN / ARMED 30s 超时
  - 0x24E 无效帧清车位（全零立即清 / 其它无效 300ms 清）
  - 0x293 计数器单调递增 + 校验和（实车帧）
  - 0x3A1 种子识别 / 编码链 / 0x30A 还原推进计数器
输出：各断言 PASS/FAIL。
"""
import sys

SLOT_FRESH_MS = 1500
STOCK_FRESH_MS = 1200
STOCK_LOST_FAULT_MS = 2000
DAS_FRESH_MS = 1500
ARM_WINDOW_MS = 30000
RUN_TIMEOUT_MS = 120000
ABORT_HOLD_MS = 1000
FAULT_FALLBACK_MS = 8000
COUNTDOWN_MS = 20000
SESSION_TIMEOUT_MS = 120000
DOOR_FRESH_MS = 2000
DOOR_DEBOUNCE_MS = 500
GRACE_MS = 3500


class Sim:
    def __init__(self, use_new=True):
        self.use_new = use_new
        self.enabled = True
        self.simulationEnabled = True
        self.phase = 'idle'
        self.restoreDone = True
        self.triggerBlocked = False
        self.session = 0
        self.sessionStartMs = 0
        self.deadlineMs = 0
        self.armMs = 0
        self.phaseMs = 0
        self.conditionsLostSinceMs = 0
        self.doorOpenSeen = False
        self.doorClosedSinceMs = 0
        self.countdownDeadlineMs = 0
        self.request = 0          # 0 none / 12 begin / 7 abort
        self.lastTxMs = 0
        self.lastTxOkMs = 0
        self.consecFail = 0
        self.lastReason = 0
        self.beginCount = 0
        self.faultCount = 0
        self.abortUntilMs = 0
        self.txStall = False
        # inputs
        self.dasMs = 0
        self.dasReady = False
        self.dasParked = False
        self.stockMs = 0
        self.slotMs = 0
        self.slotType = 0xFF
        self.raw102Closed = True
        self.raw102Ms = 0
        self.raw2e1Closed = True
        self.raw2e1Ms = 0
        self.lastFaultReason = 0

    # --- derived ---
    def das_fresh(self, now):
        return self.dasMs != 0 and (now - self.dasMs) <= DAS_FRESH_MS

    def stock_fresh(self, now):
        return self.stockMs != 0 and (now - self.stockMs) <= STOCK_FRESH_MS

    def slot_fresh(self, now):
        return self.slotMs != 0 and (now - self.slotMs) <= SLOT_FRESH_MS

    def doors(self, now):
        seen102 = self.raw102Ms != 0 and (now - self.raw102Ms) <= DOOR_FRESH_MS
        seen2e1 = self.raw2e1Ms != 0 and (now - self.raw2e1Ms) <= DOOR_FRESH_MS
        all_closed = seen102 and self.raw102Closed and ((not seen2e1) or self.raw2e1Closed)
        any_open = (seen102 and not self.raw102Closed) or (seen2e1 and not self.raw2e1Closed)
        return seen102, seen2e1, all_closed, any_open

    def gate(self):
        inj = self.phase in ('wait_exit', 'countdown', 'armed', 'begin', 'parking', 'aborting')
        return self.enabled and self.simulationEnabled and inj and (not self.restoreDone)

    def raw_trigger(self, now):
        return (self.enabled and self.das_fresh(now) and self.dasReady and
                (not self.dasParked) and self.stock_fresh(now) and
                self.slot_fresh(now) and self.slotType <= 3)

    def sustain(self, now):
        base = (self.enabled and (not self.dasParked) and self.stock_fresh(now) and
                self.slot_fresh(now) and self.slotType <= 3)
        if self.use_new:
            return base
        return base and self.das_fresh(now) and self.dasReady  # 旧逻辑：rawTrigger 同款（含 ready）

    def grace_ms(self):
        return GRACE_MS if self.use_new else 1000

    def set_phase(self, ph, now):
        self.phase = ph
        self.phaseMs = now
        if ph in ('armed', 'begin'):
            self.restoreDone = False

    def cancel_fault(self, reason, now):
        self.request = 0
        self.abortUntilMs = 0
        self.lastReason = reason
        self.lastFaultReason = reason
        self.triggerBlocked = True
        self.doorClosedSinceMs = 0
        self.countdownDeadlineMs = 0
        self.conditionsLostSinceMs = 0
        self.faultCount += 1
        self.set_phase('fault', now)

    def begin_locked(self, now, slot_required):
        if not self.enabled or self.dasParked or not self.stock_fresh(now):
            return False
        if slot_required and not (self.slot_fresh(now) and self.slotType <= 3):
            return False
        if self.phase in ('begin', 'parking', 'aborting'):
            return False
        self.session += 1
        self.armMs = now
        self.deadlineMs = now + RUN_TIMEOUT_MS
        self.abortUntilMs = 0
        self.beginCount += 1
        self.lastTxMs = 0
        self.lastTxOkMs = 0
        self.consecFail = 0
        self.restoreDone = False
        self.triggerBlocked = False
        self.conditionsLostSinceMs = 0
        self.countdownDeadlineMs = 0
        if self.das_fresh(now) and self.dasReady:
            self.request = 12
            self.set_phase('begin', now)
            self.lastReason = 2
        else:
            self.request = 0
            self.set_phase('armed', now)
            self.lastReason = 1
        return True

    def tick(self, now):
        """主循环（在 CAN B 任务里每 ~1ms 调一次；模拟里按事件步进调用）。"""
        seen102, seen2e1, all_closed, any_open = self.doors(now)
        das_fresh = self.das_fresh(now)
        stock_fresh = self.stock_fresh(now)
        parked = self.dasParked
        raw_trigger = self.raw_trigger(now)
        sustain = self.sustain(now)
        restore = False
        send_abort = False
        abort_to_idle = False
        ph = self.phase

        if ph == 'idle':
            if self.triggerBlocked and not raw_trigger:
                self.triggerBlocked = False
            if raw_trigger and (not self.triggerBlocked) and self.enabled and self.simulationEnabled:
                self.session += 1
                self.sessionStartMs = now
                self.doorOpenSeen = False
                self.doorClosedSinceMs = 0
                self.countdownDeadlineMs = 0
                self.conditionsLostSinceMs = 0
                self.request = 0
                self.deadlineMs = 0
                self.abortUntilMs = 0
                self.restoreDone = False
                self.lastReason = 10
                self.set_phase('wait_exit', now)
        elif ph in ('wait_exit', 'countdown'):
            if not sustain:
                if self.conditionsLostSinceMs == 0:
                    self.conditionsLostSinceMs = now
            else:
                self.conditionsLostSinceMs = 0
            session_timeout = (self.sessionStartMs != 0 and
                               (now - self.sessionStartMs) >= SESSION_TIMEOUT_MS)
            cond_lost = (self.conditionsLostSinceMs != 0 and
                         (now - self.conditionsLostSinceMs) >= self.grace_ms())
            if session_timeout:
                self.cancel_fault(9, now)
            elif cond_lost:
                self.cancel_fault(12, now)
            elif ph == 'wait_exit':
                if any_open:
                    self.doorOpenSeen = True
                if self.doorOpenSeen:
                    if all_closed:
                        if self.doorClosedSinceMs == 0:
                            self.doorClosedSinceMs = now
                        elif (now - self.doorClosedSinceMs) >= DOOR_DEBOUNCE_MS:
                            self.countdownDeadlineMs = now + COUNTDOWN_MS
                            self.lastReason = 11
                            self.set_phase('countdown', now)
                    else:
                        self.doorClosedSinceMs = 0
                else:
                    self.doorClosedSinceMs = 0
            else:  # countdown
                if not all_closed:
                    if any_open:
                        self.doorOpenSeen = True
                    self.doorClosedSinceMs = 0
                    self.countdownDeadlineMs = 0
                    self.lastReason = 10
                    self.set_phase('wait_exit', now)
                elif now >= self.countdownDeadlineMs:
                    if not self.begin_locked(now, True):
                        self.cancel_fault(12, now)
        elif ph == 'armed':
            if (now - self.armMs) > ARM_WINDOW_MS:
                self.cancel_fault(5, now)
            elif das_fresh and self.dasReady and stock_fresh:
                self.request = 12
                self.lastReason = 2
                self.lastTxMs = 0
                self.lastTxOkMs = 0
                self.consecFail = 0
                self.set_phase('begin', now)
        elif ph in ('begin', 'parking'):
            if parked:
                self.request = 0
                self.lastReason = 3
                self.triggerBlocked = True
                self.set_phase('done', now)
            elif now >= self.deadlineMs:
                send_abort = True
                self.cancel_fault(5, now)
            elif (not stock_fresh and
                  (self.stockMs == 0 or (now - self.stockMs) > STOCK_LOST_FAULT_MS)):
                send_abort = True
                self.cancel_fault(6, now)
            elif (ph == 'begin' and stock_fresh and self.lastTxOkMs != 0 and
                  (now - self.phaseMs) >= 1500):
                self.lastReason = 2
                self.set_phase('parking', now)
        elif ph == 'aborting':
            if self.abortUntilMs == 0 or now >= self.abortUntilMs:
                self.request = 0
                self.lastReason = 4
                self.triggerBlocked = True
                if parked:
                    self.set_phase('done', now)
                else:
                    self.set_phase('idle', now)
                    abort_to_idle = True
        elif ph in ('done', 'fault'):
            self.request = 0
            if (now - self.phaseMs) >= FAULT_FALLBACK_MS:
                self.phase = 'idle'
                self.phaseMs = now

        ph = self.phase
        if (ph in ('begin', 'parking') and self.request == 12 and
                stock_fresh and
                (now - (self.lastTxOkMs if self.lastTxOkMs != 0 else self.phaseMs)) > 1500):
            send_abort = True
            self.cancel_fault(7, now)
            ph = self.phase
        terminal_restore = (ph in ('done', 'fault')) and (not self.restoreDone)
        if terminal_restore or abort_to_idle:
            restore = True
        if restore:
            self.restoreDone = True

    # --- 发送记录（模拟 0x293 begin 发射成功，用于 BEGIN->PARKING 与停滞检测）---
    def tx_tick(self, now):
        """模拟 awayParkResendTick：BEGIN/PARKING 且 request=12 每 100ms 成功发一次 0x293。"""
        if (self.phase in ('begin', 'parking') and self.request == 12 and
                (now - self.lastTxMs) >= 100):
            self.lastTxMs = now
            self.lastTxOkMs = now
            self.consecFail = 0


# ── 场景 ────────────────────────────────────────────────────────────
class Runner:
    def __init__(self, sim):
        self.sim = sim
        self.t = 0
        self.fails = []
        self.notes = []

    def ok(self, cond, msg):
        if not cond:
            self.fails.append(msg)
            print("   FAIL:", msg)
        return cond

    def feed(self, now):
        """按周期喂输入：0x399(2Hz, 带 ready 波形), 0x293(2Hz), 0x24E(2Hz 合法车位), 0x102 关门。"""
        s = self.sim
        if now % 500 == 0 and now >= 0:
            # das
            ready_pattern = self.ready_fn(now) if self.ready_fn else False
            s.dasMs = now
            s.dasReady = ready_pattern
            s.dasParked = self.parked_fn(now) if self.parked_fn else False
            # stock 0x293
            if self.stock_on(now):
                s.stockMs = now
            # slot 0x24E
            if self.slot_on(now):
                s.slotMs = now
                s.slotType = self.slot_type
            # door raw 0x102（关门）
            s.raw102Ms = now
            s.raw102Closed = self.door_closed_fn(now)
            s.raw2e1Ms = now
            s.raw2e1Closed = True

    def run(self, until, ready_fn=None, parked_fn=None, stock_on=None, slot_on=None,
            slot_type=3, door_closed_fn=None):
        self.ready_fn = ready_fn
        self.parked_fn = parked_fn
        self.stock_on = stock_on or (lambda t: True)
        self.slot_on = slot_on or (lambda t: True)
        self.door_closed_fn = door_closed_fn or (lambda t: True)
        self.slot_type = slot_type
        s = self.sim
        for now in range(0, until + 1, 10):
            self.t = now
            self.feed(now)
            s.tick(now)
            s.tx_tick(now)


def auto_happy_scenario(use_new):
    """B1 自动流程：ready 抖动(含 2s 断档) → WAIT_EXIT → 开门(8~10s) → 关门→500ms 去抖→20s→BEGIN→PARKING→DONE"""
    s = Sim(use_new=use_new)

    def ready(t):
        if 2000 <= t < 2500: return True
        if 2500 <= t < 4500: return False   # 2s 断档（实车抓包最大断档级别）
        if 4500 <= t < 5500: return True
        if 5500 <= t < 5700: return False
        if t >= 5700: return True
        return False

    def door_closed(t):
        return not (8000 <= t < 10000)      # 8.0~10.0s 开门

    r = Runner(s)
    log = []
    prev_phase = None
    for now in range(0, 41001, 10):
        r.t = now
        r.feed(now) if False else None
        # feed
        if now % 500 == 0:
            s.dasMs = now; s.dasReady = ready(now); s.dasParked = (now >= 36500)
            s.stockMs = now
            s.slotMs = now; s.slotType = 3
            s.raw102Ms = now; s.raw102Closed = door_closed(now)
            s.raw2e1Ms = now; s.raw2e1Closed = True
        s.tick(now); s.tx_tick(now)
        if s.phase != prev_phase:
            log.append((now, s.phase))
            prev_phase = s.phase
    return s, log


def manual_scenarios():
    out = {}

    # A. 无合法车位 → begin 被拒
    s = Sim(use_new=True)
    for now in range(0, 3001, 10):
        if now % 500 == 0:
            s.dasMs = now; s.dasReady = True; s.stockMs = now
            s.raw102Ms = now; s.raw102Closed = True
            s.raw2e1Ms = now; s.raw2e1Closed = True
            # 无 0x24E 合法帧
        s.tick(now); s.tx_tick(now)
    ok_noslot = not s.begin_locked(3010, True)
    out['no_slot_rejected'] = (ok_noslot, s.phase)

    # B. 有车位、ready=false → ARMED；ready 变 true 后 → BEGIN → PARKING → DONE
    s = Sim(use_new=True)
    for now in range(0, 3001, 10):
        if now % 500 == 0:
            s.dasMs = now; s.dasReady = False; s.stockMs = now; s.slotMs = now; s.slotType = 2
            s.raw102Ms = now; s.raw102Closed = True
            s.raw2e1Ms = now; s.raw2e1Closed = True
        s.tick(now); s.tx_tick(now)
    ok_begin = s.begin_locked(3010, True)
    phase_after_begin = s.phase
    saw_begin = saw_parking = saw_done = False
    for now in range(3020, 30120, 10):
        if now % 500 == 0:
            s.dasMs = now; s.dasReady = True; s.stockMs = now; s.slotMs = now; s.slotType = 2
            s.dasParked = (now >= 15000)
            s.raw102Ms = now; s.raw102Closed = True
            s.raw2e1Ms = now; s.raw2e1Closed = True
        s.tick(now); s.tx_tick(now)
        if s.phase == 'begin':
            saw_begin = True
        if s.phase == 'parking':
            saw_parking = True
        if s.phase == 'done':
            saw_done = True
    out['manual_armed_to_begin'] = (ok_begin, phase_after_begin, saw_begin, saw_parking, saw_done)

    # C. ARMED 30s 超时 → FAULT(5)
    s = Sim(use_new=True)
    for now in range(0, 3001, 10):
        if now % 500 == 0:
            s.dasMs = now; s.dasReady = False; s.stockMs = now; s.slotMs = now; s.slotType = 2
            s.raw102Ms = now; s.raw102Closed = True
            s.raw2e1Ms = now; s.raw2e1Closed = True
        s.tick(now); s.tx_tick(now)
    s.begin_locked(3010, True)
    fault_at = None
    for now in range(3020, 40000, 10):
        if now % 500 == 0:
            s.dasMs = now; s.dasReady = False; s.stockMs = now; s.slotMs = now; s.slotType = 2
            s.raw102Ms = now; s.raw102Closed = True
            s.raw2e1Ms = now; s.raw2e1Closed = True
        s.tick(now); s.tx_tick(now)
        if s.phase == 'fault' and fault_at is None:
            fault_at = now
    out['armed_timeout'] = (fault_at, s.lastFaultReason, s.phase)
    return out


def sustain_lost_scenario():
    """WAIT_EXIT 中车位消失（sustain 失效）→ 宽限 3.5s 后 FAULT(12)。"""
    s = Sim(use_new=True)
    entered = None
    fault_at = None
    for now in range(0, 20001, 10):
        if now % 500 == 0:
            s.dasMs = now; s.dasReady = True; s.stockMs = now
            # 车位帧在 4000ms 后停止
            if now < 4000:
                s.slotMs = now; s.slotType = 3
            s.raw102Ms = now; s.raw102Closed = True
            s.raw2e1Ms = now; s.raw2e1Closed = True
        s.tick(now); s.tx_tick(now)
        if s.phase == 'wait_exit' and entered is None:
            entered = now
        if s.phase == 'fault' and fault_at is None:
            fault_at = now
    return entered, fault_at, s.lastFaultReason, s.phase


# ── 纯逻辑/编码链校验（实车帧） ───────────────────────────────────────
def checksum(d, seed):
    return (seed + sum(d[0:7])) & 0xFF


def seed_match(d):
    for sd in (0x14, 0xC0):
        if checksum(d, sd) == d[7]:
            return sd
    return 0xFF


def encode3a1(d, m, adv, seed):
    d = list(d)
    if m & 2: d[0] |= 0x80
    if m & 1:
        d[1] &= 0xDF; d[3] |= 0x40; d[3] &= 0xEF; d[4] &= 0xFC
    if m & 4: d[3] |= 0x80
    if adv: d[6] = (d[6] & 0x0F) | ((((d[6] >> 4) + 1) & 15) << 4)
    d[7] = checksum(d, seed)
    return d


def logic_checks():
    res = {}
    # 3A1: 真实帧种子=0x14，连续补发 3 次（adv）计数器递增、校验保持
    base = [int(x, 16) for x in "E8 4F 00 8A 05 78 C2 14".split()]
    res['3a1_seed'] = seed_match(base)
    cur = base
    ok = True
    prev_ctr = base[6] >> 4
    for _ in range(3):
        cur = encode3a1(cur, 7, True, 0x14)
        ok = ok and seed_match(cur) == 0x14 and (cur[6] & 0x0F) == 2 and (cur[6] >> 4) == ((prev_ctr + 1) & 0xF)
        prev_ctr = cur[6] >> 4
    res['3a1_chain_ok'] = ok
    # mux1 页 (d6&15)!=2：apply gate 拒绝
    mux1 = [int(x, 16) for x in "29 A6 3C 65 3E 00 90 52".split()]
    res['3a1_mux1_gate_rejects'] = (mux1[6] & 15) != 2
    # 30A 还原推进：0x01 保持 occupancy，字节6计数+1，校验 seed 0x0D
    d30 = [int(x, 16) for x in "01 00 01 00 00 00 C0 CF".split()]
    res['30a_seed_ok'] = checksum(d30, 0x0D) == d30[7]
    d30b = list(d30)
    d30b[6] = (d30b[6] & 0x0F) | ((((d30b[6] >> 4) + 1) & 15) << 4)
    d30b[7] = checksum(d30b, 0x0D)
    res['30a_restore_adv_ok'] = checksum(d30b, 0x0D) == d30b[7] and (d30b[6] >> 4) == ((d30[6] >> 4) + 1) % 16
    # 0x293: 应用 begin(12) → 计数器单调 +1 + 校验 seed 0x95
    s293 = [int(x, 16) for x in "00 0C 55 91 55 14 F4 E4".split()]
    res['293_seed_ok'] = checksum(s293, 0x95) == s293[7]
    # 模拟 awayParkFinalize293Counter：初次 lastValid=false → stock+1；之后单调 +1
    last = None; valid = False; oks = []
    prev = None
    for _ in range(4):
        nxt = ((last + 1) & 0xF) if valid else (((s293[6] >> 4) + 1) & 0xF)
        last = nxt; valid = True
        d = list(s293)
        d[3] = (d[3] & 0x0F) | (12 << 4)   # request begin（direction 为 0 时用 12）
        d[6] = (d[6] & 0x0F) | (nxt << 4)
        d[7] = checksum(d, 0x95)
        oks.append(checksum(d, 0x95) == d[7] and (d[6] >> 4) == nxt)
        if prev is not None and nxt != ((prev + 1) & 0xF):
            oks.append(False)
        prev = nxt
    res['293_counter_monotonic_ok'] = all(oks)
    return res


def main():
    print("== 1) 自动 B1 流程（ready 抖动 2s 断档）==")
    for label, new in (("新逻辑(当前固件)", True), ("旧逻辑(仅对比)", False)):
        s, log = auto_happy_scenario(new)
        print(" %s phase 迁移:" % label, log)
        if new:
            phases = [p for _, p in log]
            asserts = [
                ("idle->wait_exit 在 ready&slot 就绪时", phases[1] == 'wait_exit' and log[1][0] <= 2050),
                ("ready 2s 断档不打断注入（没有 fault）", 'fault' not in phases),
                ("开门→关门 500ms 去抖后进 countdown", 'countdown' in phases),
                ("20s 倒计时到点进 begin", 'begin' in phases),
                ("BEGIN 后 1.5s 进 parking", 'parking' in phases),
                ("parked 后进 done", 'done' in phases),
                ("DONE 后还原（restoreDone）", s.restoreDone is True),
            ]
            for m, c in asserts:
                print((" PASS: " if c else " FAIL: ") + m)
                if not c:
                    sys.exit(1)
        else:
            phases = [p for _, p in log]
            print("   旧逻辑在 ready 断档后是否 FAULT:", 'fault' in phases, "-> 预期 True（说明修复生效）")

    print("== 2) 手动开始 ==")
    m = manual_scenarios()
    a = m['no_slot_rejected']; print("  无车位 begin 返回 false:", a[0], "phase:", a[1]); assert a[0]
    b = m['manual_armed_to_begin']; print("  有车位 ready=false → begin:", b[0], "phase:", b[1], "saw begin/parking/done:", b[2:]); assert b[0] and b[1] == 'armed' and all(b[2:])
    c = m['armed_timeout']; print("  ARMED 30s 超时 faultAt/reason/phase:", c); assert c[0] is not None and c[1] == 5 and c[2] in ('fault', 'idle')

    print("== 3) 持续条件（车位消失）==")
    e, fa, reason, ph = sustain_lost_scenario()
    print("  wait_exit 进入:", e, "FAULT 时刻:", fa, "reason:", reason, "phase:", ph)
    # 车位帧最后一帧 3500ms，slotFresh 1500ms 到期=5000ms，宽限 3500ms → FAULT ≈ 8510ms
    assert e == 500 and fa is not None and reason == 12 and 8450 <= fa <= 8600, (e, fa, reason)
    print("  PASS: 车位失效后经 3.5s 宽限才取消（FAULT 12），此前保持注入")

    print("== 4) 编码链 / 计数 / 校验（实车帧）==")
    lc = logic_checks()
    for k, v in lc.items():
        ok = v if isinstance(v, bool) else (v == 0x14)
        print(("  PASS: " if ok else "  FAIL: ") + "%s = %s" % (k, v))
        assert ok
    print("ALL SIM CHECKS PASSED")


if __name__ == '__main__':
    main()
