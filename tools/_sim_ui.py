# -*- coding: utf-8 -*-
"""Exercise the actual dashboard flow renderer (board read/write mode) without a device."""
from pathlib import Path
import subprocess

root = Path(__file__).resolve().parents[1]
html = (root / 'P4-CAN-Universal-v3.29.3' / 'dashboard_source.html').read_text(encoding='utf-8')
view = html[html.index('  const AP_PHASES ='):html.index('  function renderMoreFast()')]
for forbidden in ('现在可以开门', '现在可以开车门', '已复位并还原', '已挂 P 挡 ·', '安全带扣在背后'):
    if forbidden in html:
        raise SystemExit('unsafe legacy UI instruction: ' + forbidden)
# 2026-12-22：已按方案删除上游基线流程 / 逐步手动测试 / 手动开始，页面不得再引用这些控件
for removed in ('apNextStepBtn', 'apStepModeBtn', 'apStepHint', 'apEngineBadge', 'apEngineSec', 'apSecStep', 'apBegin'):
    if removed in html:
        raise SystemExit('removed legacy UI control still present: ' + removed)
pre = r'''
const assert = require('node:assert/strict');
const S = {}, nodes = {}, timers = [], events = {};
let ms = 100;
const performance = {now:()=>ms};
const $ = k => nodes[k] ||= {style:{}, dataset:{}, classList:{toggle(){},add(){},remove(){}}};
const document = {hidden:false, getElementById:$, addEventListener:(k,fn)=>events[k]=fn};
const window = {addEventListener:(k,fn)=>events[k]=fn};
const setInterval = fn => timers.push(fn);
const txt = (k,v)=>$(k).textContent=v;
const setSw = (k,v)=>$(k).value=v;
const setDisabled = (k,v)=>$(k).disabled=!!v;
'''
checks = r'''
const base = {monitorOnly:false, supported:true, enabled:true, restoreStatus:'none', phase:'idle',
  triggerBlocked:false, needRearm:false, autoResetCount:0,
  simRetryPending:0, simRetryOk:0, simRetryFail:0, simRetryDropped:0, safetyTest:false,
  dasFresh:true, ready:true, stockFresh:true, slotFresh:true, slotType:1,
  door102Fresh:true, door2e1Fresh:true, doorAllClosed:true, doorAnyOpen:false, doorOpenSeen:false,
  rewriting:false, simulationTxOk:0, simulationTxFail:0, roundTxAccepted:0, roundTxFailed:0,
  roundLastAccepted:false, roundLastOkAgeMs:4294967295, conditionsLostMs:0, sessionRemainMs:0,
  countdownRemainMs:0, armRemainMs:0, remainingMs:0, lastTxErrText:'',
  countdownSec:20, countdownMs:20000, countdownMinSec:3, countdownMaxSec:60};
let cases = 0;
function test(patch, expected) {
  ms += 500;
  apAccept({...base, sampleMs:ms, ...patch}, ++apRequestVersion);
  const h = nodes.apHeroTitle.textContent, b = nodes.apDoorTitle.textContent, steps = nodes.apSteps.innerHTML;
  if (expected.hero && !h.includes(expected.hero)) throw new Error(JSON.stringify({hero:h, expected}));
  if (expected.banner && !b.includes(expected.banner)) throw new Error(JSON.stringify({banner:b, expected}));
  if (expected.step && !nodes.apStepNo.textContent.includes(expected.step)) throw new Error(JSON.stringify({step:nodes.apStepNo.textContent, expected}));
  if (expected.timer !== undefined && apTimerModel.mode !== expected.timer) throw new Error(JSON.stringify({timer:apTimerModel.mode, expected}));
  if (expected.hasStep && !steps.includes(expected.hasStep)) throw new Error(JSON.stringify({steps, expected}));
  ++cases;
  return {h, b, steps};
}
test({enabled:false}, {hero:'先打开「离车泊入」总开关', step:'第 1 / 6 步', timer:'none', hasStep:'打开总开关（授权）'});
test({enabled:false, autoResetCount:2}, {hero:'先打开「离车泊入」总开关', banner:'总开关未打开', step:'第 1 / 6 步', timer:'none'});
test({}, {hero:'在车机上选好车位', step:'第 2 / 6 步', timer:'none', hasStep:'板端注入安全状态帧'});
test({triggerBlocked:true}, {hero:'需要重新授权', banner:'重新授权'});
test({needRearm:true}, {hero:'流程已自动复位', banner:'自动复位'});
test({needRearm:true, autoResetCount:1, reason:5}, {hero:'流程已自动复位', banner:'自动复位'});
test({safetyTest:true}, {hero:'安全帧测试中', banner:'安全帧测试中'});
const sf = test({safetyTest:true, phase:'wait_exit', rewriting:true, sessionRemainMs:100000}, {hero:'板端注入中', banner:'板端注入中'});
if (nodes.apSimBtn.textContent !== '安全帧测试：开') throw new Error('safety test toggle label missing');
if (!sf.steps.includes('板端注入安全状态帧')) throw new Error('auto flow hidden while safetyTest on');
// 2026-12-18 实车：本车无 0x24E 车位帧（slotFresh=false/slotType=255），板端 slotOk 由 DAS_autoparkReady 回退。
const rf = test({slotFresh:false, slotType:255, slotOk:true, ready:true}, {hero:'在车机上选好车位'});
if (!rf.steps.includes('车辆已就绪')) throw new Error('ready fallback label missing: '+rf.steps);
if (rf.steps.includes('未选好')) throw new Error('ready fallback still shows unselected: '+rf.steps);
if (nodes.apSlotBtn.disabled) throw new Error('slot confirm button should be enabled when writable');
if (nodes.apSlotBtn.textContent !== '已选好车位') throw new Error('slot confirm label: '+nodes.apSlotBtn.textContent);
const rn = test({slotFresh:false, slotType:255, slotOk:false, ready:false}, {hero:'在车机上选好车位'});
if (!rn.steps.includes('未选好')) throw new Error('not-ready should show unselected: '+rn.steps);
const w0 = test({phase:'wait_exit', rewriting:true, sessionRemainMs:100000}, {hero:'板端注入中', banner:'板端注入中', step:'第 4 / 6 步', timer:'mmss'});
test({phase:'wait_exit', rewriting:true, sessionRemainMs:100000, roundTxAccepted:5, roundLastAccepted:true, roundLastOkAgeMs:120},
  {hero:'板端注入中', banner:'板端注入中', step:'第 4 / 6 步', timer:'mmss', hasStep:'打开车门 → 下车关好全部车门'});
if (w0.b.includes('可以开门') || w0.h.includes('可以开门')) throw new Error('false safe-to-exit claim');
test({phase:'wait_exit', rewriting:true, sessionRemainMs:90000, roundTxAccepted:5, roundLastAccepted:true,
  roundLastOkAgeMs:120, doorOpenSeen:true, doorAnyOpen:true, doorAllClosed:false},
  {hero:'已检测到开门', banner:'检测到开门', step:'第 4 / 6 步'});
test({phase:'countdown', rewriting:true, sessionRemainMs:90000, countdownRemainMs:18000, roundTxAccepted:5,
  roundLastAccepted:true, roundLastOkAgeMs:120}, {hero:'20 秒倒计时', banner:'倒计时', step:'第 5 / 6 步', timer:'ss'});
// 2026-12-26：倒计时秒数可配（3~60 秒），Hero/标签/滑条按板端配置显示
test({phase:'countdown', rewriting:true, sessionRemainMs:90000, countdownRemainMs:5000, countdownSec:5, countdownMs:5000, roundTxAccepted:5,
  roundLastAccepted:true, roundLastOkAgeMs:120}, {hero:'5 秒倒计时', banner:'倒计时', step:'第 5 / 6 步', timer:'ss'});
if (nodes.apCdRange.value !== '5' || nodes.apCdVal.textContent !== '5 秒') throw new Error('countdown slider not synced: '+nodes.apCdRange.value+'/'+nodes.apCdVal.textContent);
if (apTimerModel.total !== 5000) throw new Error('countdown timer total not from board config: '+apTimerModel.total);
test({phase:'countdown', rewriting:true, countdownSec:60, countdownMs:60000, countdownRemainMs:59000},
  {hero:'60 秒倒计时', banner:'倒计时', step:'第 5 / 6 步', timer:'ss'});
test({phase:'countdown', rewriting:true, countdownRemainMs:18000, conditionsLostMs:1200},
  {hero:'条件暂时丢失', banner:'条件暂时丢失', timer:'grace'});
test({phase:'armed', armRemainMs:25000}, {hero:'等待车辆就绪', banner:'等待车辆就绪', timer:'mmss'});
test({phase:'begin', remainingMs:100000, rewriting:true, roundTxAccepted:2, roundLastAccepted:true, roundLastOkAgeMs:100},
  {hero:'已发送开始泊车请求', banner:'泊车请求已发送', step:'第 6 / 6 步', timer:'mmss'});
test({phase:'done', restoreStatus:'unconfirmed', restoreAccepted:3, restoreAttempts:3},
  {hero:'还原未确认', banner:'还原未确认', step:'第 6 / 6 步', timer:'none'});
test({phase:'done'}, {hero:'流程结束', banner:'流程结束', timer:'none'});
test({phase:'fault', reason:12, lastTxErrText:'前置条件失效'},
  {hero:'流程已停止', banner:'流程已停止', timer:'none'});
// 2026-12-22：离车泊入自动 P 档复位（原因码 13）文案
test({phase:'fault', reason:13, lastTxErrText:''},
  {hero:'检测到车机自动 P 档 · 已复位', banner:'流程已停止', timer:'none'});
if (nodes.apResetBtn.textContent !== '复位回第一步') throw new Error('reset label not rearm: '+nodes.apResetBtn.textContent);
test({phase:'aborting'}, {hero:'正在中止', banner:'正在中止', timer:'none'});
test({monitorOnly:true, supported:false, enabled:false}, {hero:'车辆信号监测', banner:'只读监测', timer:'none'});

const req = apRequestVersion;
ms += 3990; timers.forEach(fn=>fn());
if (S.ap === null) throw new Error('snapshot expired too early');
ms += 20; timers.forEach(fn=>fn());
if (S.ap !== null) throw new Error('stale snapshot retained');
if (apTimerModel.mode !== 'none') throw new Error('stale timer retained');
if (!nodes.apDoorTitle.textContent.includes('通信中断')) throw new Error('stale banner missing');
apAccept({...base,sampleMs:ms},req); if (S.ap !== null) throw new Error('stale response accepted');
// 慢请求完成后按“收到时刻”计龄：请求耗时不能把刚拿到的数据当成过期。
ms += 2000; apAccept({...base,sampleMs:ms}, ++apRequestVersion);
if (S.ap === null) throw new Error('late response should be accepted on receipt');
ms += 1000; timers.forEach(fn=>fn()); if (S.ap === null) throw new Error('freshly received snapshot expired early');
const old = S.ap; ms += 1000; apAccept(old,++apRequestVersion);
ms += 3001; timers.forEach(fn=>fn()); if (S.ap !== null) throw new Error('duplicate snapshot extended lifetime');
test({}, {hero:'在车机上选好车位'}); events.offline(); if (S.ap !== null) throw new Error('offline retained');
test({}, {hero:'在车机上选好车位'}); document.hidden = true; events.visibilitychange(); if (S.ap !== null) throw new Error('hidden retained');
document.hidden = false; test({}, {hero:'在车机上选好车位'});
apAccept({...base,sampleMs:ms-1},++apRequestVersion); if (S.ap !== null) throw new Error('out-of-order sample accepted');
console.log('AP dashboard: '+cases+' write/read-only flow states + auto-P reason + stale/out-of-order/duplicate/delayed/hidden/offline checks, failures=0 skipped=0');
'''
subprocess.run(['node', '-'], input=pre+view+checks, encoding='utf-8', check=True, cwd=root)
