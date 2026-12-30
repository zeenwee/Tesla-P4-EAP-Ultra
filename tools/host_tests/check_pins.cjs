// Exercise the real pin-editor helpers from dashboard_source.html, plus firmware save-API guard checks.
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');
const html = fs.readFileSync(path.join(__dirname, '../../P4-CAN-Universal-v3.29.3/dashboard_source.html'),'utf8');
const web = fs.readFileSync(path.join(__dirname, '../../P4-CAN-Universal-v3.29.3/web_api.h'),'utf8');
let checks = 0;
function ok(cond, msg) { assert(cond, msg); ++checks; }

const hStart = html.indexOf('  function pinRangesText(list) {');
const hEnd = html.indexOf('  function fillPins(p) {');
ok(hStart > 0 && hEnd > hStart, 'pin helper block present');
const pStart = html.indexOf('  function pinParams(map) {');
const pEnd = html.indexOf('  let pwrSaved=null');
ok(pStart > 0 && pEnd > pStart, 'pinParams/readPins block present');
const src = html.slice(hStart, hEnd) + '\n' + html.slice(pStart, pEnd);

const nodes = {};
const $ = k => nodes[k] ||= { textContent: '', hidden: false, className: '', classList: { toggle() {}, add() {}, remove() {} } };
let selects = [];
const document = { querySelectorAll(sel) { return sel === '.pinSel' ? selects : []; } };
const txt = (id, x) => { $(id).textContent = x; };
const api = new Function('$', 'document', 'txt',
  src + '\nreturn { pinRangesText, pinDuplicateMessage, pinAllowedTextOf, updatePinCheck, readPins, pinParams };')($, document, txt);

function selectsFor(tx, rx) {
  const out = [];
  for (let bus = 1; bus <= 3; bus++) {
    for (const kind of ['tx', 'rx']) {
      const v = kind === 'tx' ? tx[bus - 1] : rx[bus - 1];
      out.push({ dataset: { bus: String(bus), kind }, value: String(v), options: [], addEventListener() {} });
    }
  }
  return out;
}

// 1) 重复引脚识别：截图里的实际组合（CAN 2 RX 与 CAN 3 RX 都是 22）必须点名指出
ok(api.pinDuplicateMessage({ tx: [2, 3, 4], rx: [20, 22, 22] }) ===
  '引脚重复：CAN 2 RX 与 CAN 3 RX 都是 GPIO 22（TX 与 RX 不能同脚，三路也不能复用）', 'duplicate RX message');
ok(api.pinDuplicateMessage({ tx: [20, 3, 26], rx: [20, 23, 27] }) ===
  '引脚重复：CAN 1 TX 与 CAN 1 RX 都是 GPIO 20（TX 与 RX 不能同脚，三路也不能复用）', 'duplicate TX/RX message');
ok(api.pinDuplicateMessage({ tx: [2, 3, 4], rx: [20, 21, 22] }) === '', 'valid ETH-M pinout passes');
ok(api.pinDuplicateMessage({ tx: [4, 2, 26], rx: [5, 3, 27] }) === '', 'valid C5 default pinout passes');
ok(api.pinDuplicateMessage({}) === '', 'empty map does not throw');

// 2) 允许引脚范围按板型动态生成（C5 含 6，C6 不含 6）
const c5Allowed = [0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 20, 21, 22, 23, 26, 27, 28, 29, 30, 31, 32, 33, 34, 35, 36, 37, 38, 39, 40, 41, 42, 43, 44, 45, 46, 47, 48, 49, 50, 51, 52, 53];
const c6Allowed = c5Allowed.filter(p => p !== 6);
ok(api.pinRangesText(c5Allowed) === '0–13、20–23、26–53', 'C5 ranges');
ok(api.pinRangesText(c6Allowed) === '0–5、7–13、20–23、26–53', 'C6 ranges');
ok(api.pinRangesText([]) === '' && api.pinAllowedTextOf({}) === '由固件按板型决定', 'missing allowedPins fallback');
ok(api.pinAllowedTextOf({ allowedPins: c5Allowed }) === '0–13、20–23、26–53', 'pinAllowedTextOf');

// 3) readPins / updatePinCheck / pinParams 走真实 DOM 查询路径
nodes.pinCheck = { textContent: '', hidden: true, classList: { toggle() {} } };
selects = selectsFor([2, 3, 4], [20, 22, 22]);
const badMap = api.readPins();
ok(badMap.tx.join(',') === '2,3,4' && badMap.rx.join(',') === '20,22,22', 'readPins reads selects');
ok(api.pinParams(badMap).toString() === 'tx1=2&rx1=20&tx2=3&rx2=22&tx3=4&rx3=22', 'pinParams order');
ok(api.updatePinCheck().indexOf('CAN 2 RX 与 CAN 3 RX 都是 GPIO 22') >= 0, 'updatePinCheck returns message');
ok(nodes.pinCheck.hidden === false && nodes.pinCheck.textContent.startsWith('⚠ 引脚重复：'), 'inline warning shown');
selects = selectsFor([4, 2, 26], [5, 3, 27]);
ok(api.updatePinCheck() === '', 'valid selection clears warning');
ok(nodes.pinCheck.hidden === true && nodes.pinCheck.textContent === '', 'inline warning hidden');

// 4) 源码守卫：保存前先拦截重复（在确认弹窗之前）；恢复默认不再硬编码 C6 默认值
const saveSeg = html.slice(html.indexOf("const pinSave = $('pinSave');"), html.indexOf("const pinDefault = $('pinDefault');"));
ok(saveSeg.indexOf('updatePinCheck()') > 0 && saveSeg.indexOf('updatePinCheck()') < saveSeg.indexOf('askConfirm('),
  'pinSave blocks duplicates before confirm');
const defSeg = html.slice(html.indexOf("const pinDefault = $('pinDefault');"), html.indexOf('  function initTheme()'));
ok(!defSeg.includes('[20, 22, 26]') && defSeg.includes('还没读到板端引脚'), 'pinDefault no hardcoded C6 fallback');
ok(html.includes('id="pinAllowedText"') && html.includes('id="pinCheck"'), 'dynamic allowed note + warning element present');
ok(!html.includes('能选的引脚由固件定（0–5、7–13、20–23、26–53）'), 'hardcoded allowed list removed');

// 5) 固件 httpCanGpioSet：重复 / 被占用 / 超范围分开报清楚，旧的笼统错误已移除
const setFn = web.slice(web.indexOf('static void httpCanGpioSet() {'), web.indexOf('static void webTask('));
ok(setFn.includes('引脚重复：') && setFn.includes(' 与 ') && setFn.includes('都是 GPIO '), 'firmware duplicate message present');
ok(setFn.indexOf('引脚重复：') < setFn.indexOf('p4CanGpioWriteSaved(candidate)'), 'duplicate check before NVS write');
ok(setFn.includes('在本板型不可用') && setFn.indexOf('在本板型不可用') < setFn.indexOf('p4CanGpioWriteSaved(candidate)'),
  'disallowed pin message before NVS write');
ok(setFn.includes('超出范围') && setFn.includes('p4CanGpioPinAllowedPure(pins[i])'), 'range + allowed checks present');
ok(!web.includes('请使用 0–54 之间的六个不重复引脚'), 'vague legacy error removed');

console.log(`Pins: ${checks} pin-editor + firmware-save checks, failures=0 skipped=0`);
