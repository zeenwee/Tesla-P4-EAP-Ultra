// 2026-12-27：Android 原生桥接版蓝牙控制桥（build/ble_control_bridge_android.js）纯逻辑自测
// Node 模拟 window.P4Native（原生 BLE GATT 行为）+ 固件 JSON 行协议
const fs = require('fs');
const path = require('path');
const vm = require('vm');

const js = fs.readFileSync(path.join(__dirname, 'ble_control_bridge_android.js'), 'utf8');

let pass = 0, fail = 0;
function check(cond, name) {
  if (cond) { pass++; console.log('  ok  ' + name); }
  else { fail++; console.log('  FAIL ' + name); }
}

// ── 模拟固件 BLE 协议 ──────────────────────────────────────────────
const stats = {
  bytes: [],
  requests: [],
  chunks: [],          // 每次 writeChunk 解码后的字节数
  writeCalls: 0,
  notifyChunks: []
};
let screenOn = false;

function toB64(bytes) { return Buffer.from(bytes).toString('base64'); }

function deliverResponse(line) {
  const bytes = new TextEncoder().encode(line + '\n');
  for (let off = 0; off < bytes.length; off += 23) {
    const chunk = bytes.slice(off, off + 23);
    stats.notifyChunks.push(chunk.length);
    const b64 = toB64(chunk);
    setTimeout(() => {
      if (windowMock.__p4bleNativeOnEvent) {
        windowMock.__p4bleNativeOnEvent('data', JSON.stringify({ b64 }));
      }
    }, 1);
  }
}

function onBytesWritten(chunk) {
  for (const b of chunk) {
    stats.bytes.push(b);
    if (b === 0x0a) {
      const line = new TextDecoder('utf-8').decode(new Uint8Array(stats.bytes));
      stats.bytes = [];
      const msg = JSON.parse(line);
      stats.requests.push(msg);
      let body = { ok: true, path: msg.path, method: msg.method };
      if (msg.path === '/api/system/build') body = { buildId: 'B-android-test', note: '中文测试·安卓蓝牙' };
      if (msg.path.indexOf('/api/wifi/apply') === 0) body = { ok: true, got: msg.body || '' };
      deliverResponse(JSON.stringify({ id: msg.id, ok: true, status: 200, body }));
    }
  }
}

function wireOnBytes(chunk) {
  // 所有写入统一带响应（Android 原生实现固定 WRITE_TYPE_DEFAULT）
  stats.writeCalls++;
  stats.chunks.push(chunk.length);
  onBytesWritten(chunk);
}

// ── 最小 DOM 模拟 ─────────────────────────────────────────────────
function makeEl(tag) {
  return {
    tagName: tag, id: '', className: '', textContent: '', disabled: false, dataset: {}, children: [],
    appendChild(c) { this.children.push(c); return c; },
    addEventListener() {}, cloneNode() { return makeEl(tag); }, parentNode: null
  };
}
const bodyEl = makeEl('body');
const headEl = makeEl('head');
const documentMock = {
  readyState: 'complete',
  body: bodyEl,
  head: headEl,
  documentElement: headEl,
  createElement: (tag) => makeEl(tag),
  addEventListener() {},
  getElementById: () => null
};

const origFetchCalls = [];
const origFetch = async (input, init) => { origFetchCalls.push(String(input)); return { original: true }; };
const winListeners = {};
const windowMock = {
  fetch: origFetch,
  XMLHttpRequest: function () {},
  addEventListener(t, fn) { (winListeners[t] = winListeners[t] || []).push(fn); },
  dispatchEvent() {}
};
windowMock.XMLHttpRequest.prototype = { open() {}, send() {} };

let connectMode = 'ready'; // 'ready' | 'error'
let connectCount = 0;
const nativeMock = {
  hasBluetooth: () => true,
  connect() {
    connectCount++;
    if (connectMode === 'error') {
      setTimeout(() => {
        windowMock.__p4bleNativeOnEvent('state', JSON.stringify({ state: 'error', message: '未发现 JIANG-P4-3can' }));
      }, 5);
      return;
    }
    setTimeout(() => windowMock.__p4bleNativeOnEvent('state', JSON.stringify({ state: 'scanning', message: '正在扫描 JIANG-P4-3can…' })), 1);
    setTimeout(() => windowMock.__p4bleNativeOnEvent('state', JSON.stringify({ state: 'connecting', message: '连接中…' })), 3);
    setTimeout(() => windowMock.__p4bleNativeOnEvent('state', JSON.stringify({ state: 'ready', name: 'JIANG-P4-3can', mtu: 247 })), 8);
  },
  disconnect() {
    setTimeout(() => windowMock.__p4bleNativeOnEvent('state', JSON.stringify({ state: 'disconnected' })), 1);
  },
  writeChunk(ws, b64, withResp) {
    const buf = Buffer.from(b64, 'base64');
    setTimeout(() => {
      wireOnBytes(new Uint8Array(buf));
      windowMock.__p4bleNativeOnWrite(ws, true, '');
    }, 1);
  },
  setScreenOn(on) { screenOn = !!on; }
};
windowMock.P4Native = nativeMock;

const sandbox = {
  window: windowMock, document: documentMock,
  TextEncoder, TextDecoder, URL, URLSearchParams, Response, Event,
  atob: (s) => Buffer.from(s, 'base64').toString('binary'),
  btoa: (s) => Buffer.from(s, 'binary').toString('base64'),
  setTimeout, clearTimeout, Promise, JSON, Uint8Array, Object, Array, Number, String, Error, console
};
vm.createContext(sandbox);
vm.runInContext(js, sandbox);

const P4Ble = windowMock.P4Ble;
const wfetch = windowMock.fetch;

(async () => {
  console.log('— bridge exposed');
  check(!!P4Ble && typeof P4Ble.connect === 'function', 'window.P4Ble 暴露 connect/request');
  check(P4Ble.hasBluetooth === true, '检测到原生蓝牙桥（P4Native）');

  console.log('— 未连接时拒绝 /api，非 /api 透传');
  let rejected = false;
  try { await wfetch('/api/system/build'); } catch (e) { rejected = /蓝牙未连接/.test(e.message); }
  check(rejected, '未连接时 /api 请求报「蓝牙未连接」');
  const ofr = await wfetch('/fonts/geist-lab.woff2');
  check(ofr && ofr.original === true && origFetchCalls.length === 1, '非 /api 请求走原生 fetch');

  console.log('— 连接');
  await P4Ble.connect();
  check(P4Ble.isConnected() === true, 'connect() 后 isConnected=true');
  check(connectCount === 1, '调用原生 P4Native.connect()');
  check(screenOn === true, '连接后请求保持亮屏');
  check(!!windowMock.__p4bleNativeOnEvent && !!windowMock.__p4bleNativeOnWrite, '原生回调挂载');

  console.log('— 第一个 GET');
  const r1 = await wfetch('/api/system/build', { cache: 'no-store' });
  const j1 = await r1.json();
  check(r1.ok === true && r1.status === 200, '响应 ok/status=200');
  check(j1.buildId === 'B-android-test' && j1.note === '中文测试·安卓蓝牙', '响应 JSON 完整（跨分片 UTF-8 中文正确）');
  check(stats.requests[0].method === 'GET' && stats.requests[0].path === '/api/system/build', '设备收到的请求行正确');
  check(stats.requests[0].body === undefined, '空 body 不附带 body 字段');
  check(stats.chunks.every((n) => n > 0 && n <= 20), '每次写入分片 <= 20 字节（共 ' + stats.chunks.length + ' 片）');

  console.log('— 第二个请求');
  const r2 = await wfetch('/api/system/build');
  await r2.json();
  check(stats.notifyChunks.length > 2, '响应按 23 字节多片通知分片发送并重组');

  console.log('— POST 表单 body');
  const r3 = await wfetch('/api/wifi/apply', {
    method: 'POST', body: new URLSearchParams({ ssid: 'JIANG-P4-3can', password: '12345678' })
  });
  const j3 = await r3.json();
  check(j3.got === 'ssid=JIANG-P4-3can&password=12345678', 'POST URLSearchParams body 原样传给设备');
  const lastReq = stats.requests[stats.requests.length - 1];
  check(lastReq.method === 'POST' && lastReq.body === 'ssid=JIANG-P4-3can&password=12345678', 'POST method/body 字段正确');

  console.log('— 并发排队 + 相同 GET 合并且顺序执行');
  const reqsBefore = stats.requests.length;
  const c1 = wfetch('/api/eap-norestart/stats');
  const c2 = wfetch('/api/eap-norestart/stats');
  const c3 = wfetch('/api/wifi/status');
  const [x1, x2, x3] = await Promise.all([c1, c2, c3]);
  check((await x1.json()).path === '/api/eap-norestart/stats' && (await x3.json()).path === '/api/wifi/status', '并发请求各自拿到正确响应');
  check(stats.requests.length - reqsBefore === 2, '并发同路径 GET 合并为 1 次设备请求（共 2 次）');

  console.log('— 绝对 URL 也走 BLE；/update 不被拦截');
  const r4 = await wfetch('http://192.168.4.1/api/system/build');
  check((await r4.json()).buildId === 'B-android-test', 'http://host/api/... 提取路径后走 BLE');
  const ofr2 = await wfetch('/update', { method: 'POST', body: 'x' });
  check(ofr2 && ofr2.original === true && origFetchCalls.length === 2, '/update 不被 BLE 桥拦截');

  console.log('— 断开：挂起请求失败');
  const pPending = wfetch('/api/system/build');
  P4Ble.disconnect();
  let rej3 = false;
  try { await pPending; } catch (e) { rej3 = /断开|未连接/.test(e.message); }
  check(rej3, '断开时挂起请求立即失败');
  check(P4Ble.isConnected() === false, '断开后 isConnected=false');

  console.log('— 重连');
  await P4Ble.connect();
  check(P4Ble.isConnected() === true, '重连成功');
  stats.requests = [];
  const r5 = await wfetch('/api/system/build');
  check((await r5.json()).buildId === 'B-android-test', '重连后请求正常');

  console.log('— 连接失败路径');
  P4Ble.disconnect();
  await new Promise((r) => setTimeout(r, 20));
  connectMode = 'error';
  let rej4 = false;
  try { await P4Ble.connect(); } catch (e) { rej4 = /未发现/.test(e.message); }
  check(rej4, '原生报错时 connect() reject 且带原因');
  check(P4Ble.isConnected() === false, '失败后保持未连接');

  console.log(`\nRESULT pass=${pass} fail=${fail}`);
  process.exitCode = fail ? 1 : 0;
})().catch((e) => { console.error('UNEXPECTED', e); process.exitCode = 2; });
