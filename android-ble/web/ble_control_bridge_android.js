/* ==========================================================================
 * 2CAN 蓝牙控制桥 · Android 原生版（原生 BLE GATT → 固件 BLE API）
 * 与 ble_control_bridge.js 同一套协议：把页面里所有 /api/ 的 fetch 请求改成
 * 一行 JSON {id,method,path,body}，经 window.T2Native（Android @JavascriptInterface）
 * 走原生 BluetoothGatt：服务 6E400001-…，RX 写 / TX 通知，响应同为一行 JSON。
 * 原生 → JS 回调：
 *   window.__t2bleNativeOnEvent(type, payloadJson)  type = 'state' | 'data'
 *   window.__t2bleNativeOnWrite(seq, ok, err)
 * ========================================================================== */
(function () {
  'use strict';

  var REQ_TIMEOUT_MS = 30000;
  var WRITE_TIMEOUT_MS = 8000;
  var CHUNK = 20;

  var encoder = new TextEncoder();
  var decoder = new TextDecoder('utf-8');
  var nat = (typeof window !== 'undefined' && window.T2Native) ? window.T2Native : null;
  var hasBT = false;
  try { hasBT = !!(nat && typeof nat.connect === 'function' && nat.hasBluetooth()); } catch (_) { hasBT = false; }

  var connected = false, connecting = false, everConnected = false;
  var seq = 0, lineBuf = '';
  var pending = {};
  var queueTail = Promise.resolve();
  var inFlightGet = {};
  var writeSeq = 0, writePending = {};
  var devName = 'JIANG-2CAN';
  var connectResolve = null, connectReject = null;
  var selfDisconnectPending = 0;   // 本端主动断开后原生会回一次 disconnected，用于区分“自己断开”和“意外掉线”
  var autoReconnectTimer = null, autoReconnectTries = 0, AUTO_RECONNECT_MAX = 15;

  // 板子重启（保存车型/重启/恢复出厂）后 BLE 会断开：自动重连几次，重连成功后页面自动刷新回到面板。
  function scheduleAutoReconnect(delayMs) {
    if (!hasBT || !everConnected) return;
    if (connected || connecting || autoReconnectTimer) return;
    if (autoReconnectTries >= AUTO_RECONNECT_MAX) return;
    autoReconnectTimer = setTimeout(function () {
      autoReconnectTimer = null;
      if (connected || connecting) return;
      autoReconnectTries++;
      connect().catch(function () { scheduleAutoReconnect(2500); });
    }, delayMs || 1200);
  }

  // 页面刷新/重建后（原生连接不受 WebView 刷新影响）：回读原生当前状态，已连接则直接置为已连接
  try {
    if (hasBT && typeof nat.getState === 'function') {
      var st0 = JSON.parse(nat.getState() || '{}');
      if (st0 && st0.state === 'ready') {
        connected = true;
        everConnected = true;
        if (st0.name) devName = String(st0.name);
      }
    }
  } catch (_) {}
  var barEl = null, dotEl = null, txtEl = null, btnEl = null;

  function ui(state, text) {
    if (!barEl) return;
    barEl.className = 'bleBar' + (state ? ' ' + state : '');
    if (txtEl && text != null) txtEl.textContent = text;
    if (btnEl) {
      btnEl.textContent = connected ? '断开' : (connecting ? '连接中…' : (everConnected ? '重连' : '连接蓝牙'));
      btnEl.disabled = !!connecting;
    }
  }

  function buildBar() {
    if (!document.body || barEl) return;
    barEl = document.createElement('div');
    barEl.id = 'bleBar';
    barEl.className = 'bleBar';
    dotEl = document.createElement('span');
    dotEl.className = 'bleDot';
    txtEl = document.createElement('span');
    txtEl.className = 'bleTxt';
    txtEl.textContent = hasBT ? (connected ? ('蓝牙已连接 · ' + devName) : '蓝牙未连接（点击连接）') : '此设备不支持蓝牙';
    btnEl = document.createElement('button');
    btnEl.type = 'button';
    btnEl.textContent = connected ? '断开' : '连接蓝牙';
    btnEl.addEventListener('click', function () {
      if (connected) disconnect(); else connect();
    });
    barEl.appendChild(dotEl);
    barEl.appendChild(txtEl);
    barEl.appendChild(btnEl);
    document.body.appendChild(barEl);
    if (!hasBT) barEl.className = 'bleBar err';
    else if (connected) barEl.className = 'bleBar ok';
  }

  function setScreenOn(on) {
    try { if (nat && typeof nat.setScreenOn === 'function') nat.setScreenOn(!!on); } catch (_) {}
  }

  function failAllPending(reason) {
    var keys = Object.keys(pending);
    keys.forEach(function (k) {
      var p = pending[k];
      delete pending[k];
      try { clearTimeout(p.timer); } catch (_) {}
      try { p.reject(new Error(reason)); } catch (_) {}
    });
    var wkeys = Object.keys(writePending);
    wkeys.forEach(function (k) {
      var w = writePending[k];
      delete writePending[k];
      try { clearTimeout(w.timer); } catch (_) {}
      try { w.reject(new Error(reason)); } catch (_) {}
    });
    lineBuf = '';
  }

  function finishConnectError(msg) {
    connecting = false;
    connected = false;
    ui('err', '连接失败：' + msg);
    var rj = connectReject;
    connectResolve = connectReject = null;
    if (rj) rj(new Error(msg));
  }

  function onState(p) {
    var st = p && p.state;
    if (st === 'scanning') {
      ui('', p.message || ('正在扫描 ' + devName + '…'));
    } else if (st === 'connecting') {
      ui('', p.message || '连接中…（首次请在系统弹窗点配对/允许）');
    } else if (st === 'ready') {
      var wasConnected = connected;
      if (p.name) devName = String(p.name);
      connected = true;
      everConnected = true;
      connecting = false;
      autoReconnectTries = 0;
      if (autoReconnectTimer) { clearTimeout(autoReconnectTimer); autoReconnectTimer = null; }
      ui('ok', '蓝牙已连接 · ' + devName);
      setScreenOn(true);
      var res = connectResolve;
      connectResolve = connectReject = null;
      if (res) res();
      try { window.dispatchEvent(new Event('t2ble-connected')); } catch (_) {}
      // 首次连上：整页刷新一次，让面板用真实数据重新渲染（原生 BLE 连接不随页面刷新断开）
      if (!wasConnected && typeof location !== 'undefined' && location && typeof location.reload === 'function') {
        setTimeout(function () { try { location.reload(); } catch (_) {} }, 350);
      }
    } else if (st === 'disconnected') {
      var selfDisc = selfDisconnectPending > 0;
      if (selfDisc) {
        selfDisconnectPending = 0;
        // 本端主动断开后的回执：若已重新发起连接则忽略迟到事件；否则按“已断开”收尾
        if (connecting) return;
        connected = false;
        connecting = false;
        failAllPending('蓝牙已断开');
        setScreenOn(false);
        ui('', '蓝牙已断开');
        return;
      }
      var wasConnecting = connecting;
      connected = false;
      connecting = false;
      failAllPending(everConnected ? '蓝牙连接已断开' : '蓝牙未连接');
      ui(everConnected ? 'err' : '', everConnected ? '蓝牙已断开（设备可能重启），点「重连」' : '蓝牙未连接');
      setScreenOn(false);
      var rj = connectReject;
      connectResolve = connectReject = null;
      if (wasConnecting && rj) rj(new Error((p && p.message) || '连接已断开'));
      scheduleAutoReconnect(1200);
    } else if (st === 'error') {
      finishConnectError((p && p.message) || '蓝牙错误');
      setScreenOn(false);
      scheduleAutoReconnect(2500);
    }
  }

  function b64ToBytes(s) {
    var bin = atob(s || '');
    var out = new Uint8Array(bin.length);
    for (var i = 0; i < bin.length; i++) out[i] = bin.charCodeAt(i);
    return out;
  }

  function bytesToB64(bytes) {
    var s = '';
    for (var i = 0; i < bytes.length; i++) s += String.fromCharCode(bytes[i]);
    return btoa(s);
  }

  function onData(p) {
    try {
      lineBuf += decoder.decode(b64ToBytes(p && p.b64), { stream: true });
    } catch (_) { return; }
    var idx;
    while ((idx = lineBuf.indexOf('\n')) >= 0) {
      var line = lineBuf.slice(0, idx);
      lineBuf = lineBuf.slice(idx + 1);
      if (line) handleLine(line);
    }
    if (lineBuf.length > 2000000) lineBuf = '';
  }

  function handleLine(line) {
    var msg;
    try { msg = JSON.parse(line); } catch (_) { return; }
    if (!msg || msg.id == null) return;
    var key = String(msg.id);
    var p = pending[key];
    if (!p) return;
    delete pending[key];
    clearTimeout(p.timer);
    var bodyText;
    if (typeof msg.body === 'string') bodyText = msg.body;
    else if (msg.body == null) bodyText = '';
    else bodyText = JSON.stringify(msg.body);
    var status = Number(msg.status);
    if (!Number.isFinite(status) || status <= 0) status = msg.ok ? 200 : 500;
    p.resolve({ ok: !!msg.ok, status: status, text: bodyText });
  }

  function nativeWriteChunk(b64) {
    return new Promise(function (resolve, reject) {
      if (!connected) { reject(new Error('蓝牙未连接')); return; }
      var ws = ++writeSeq;
      var key = String(ws);
      var timer = setTimeout(function () {
        if (writePending[key]) { delete writePending[key]; }
        reject(new Error('write timeout'));
      }, WRITE_TIMEOUT_MS);
      writePending[key] = { resolve: resolve, reject: reject, timer: timer };
      try {
        nat.writeChunk(ws, b64, true);
      } catch (e) {
        clearTimeout(timer);
        delete writePending[key];
        reject(new Error('write call failed: ' + ((e && e.message) || e)));
      }
    });
  }

  async function writeLine(line) {
    var bytes = encoder.encode(line);
    for (var off = 0; off < bytes.length; off += CHUNK) {
      var chunk = bytes.slice(off, Math.min(off + CHUNK, bytes.length));
      await nativeWriteChunk(bytesToB64(chunk));
    }
  }

  function rawRequest(method, path, bodyText) {
    return new Promise(function (resolve, reject) {
      if (!connected) { reject(new Error('蓝牙未连接')); return; }
      var id = ++seq;
      var payload = { id: id, method: method, path: path };
      if (bodyText) payload.body = bodyText;
      var line = JSON.stringify(payload) + '\n';
      var key = String(id);
      var timer = setTimeout(function () {
        if (pending[key]) { delete pending[key]; }
        reject(new Error('timeout'));
      }, REQ_TIMEOUT_MS);
      pending[key] = { resolve: resolve, reject: reject, timer: timer };
      writeLine(line).catch(function (err) {
        var p = pending[key];
        if (p) { clearTimeout(p.timer); delete pending[key]; }
        reject(err);
      });
    });
  }

  function bleRequest(method, path, bodyText) {
    var run = function () { return rawRequest(method, path, bodyText); };
    var p = queueTail.then(run, run);
    queueTail = p.then(function () {}, function () {});
    return p;
  }

  function connect() {
    if (connecting || connected) return Promise.resolve();
    if (!hasBT) {
      ui('err', '当前环境不支持原生蓝牙桥（请用 Android App 或蓝牙控制页）');
      return Promise.reject(new Error('蓝牙不可用'));
    }
    connecting = true;
    ui('', '正在扫描 ' + devName + '…');
    return new Promise(function (resolve, reject) {
      connectResolve = resolve;
      connectReject = reject;
      try {
        nat.connect();
      } catch (e) {
        finishConnectError('无法启动扫描：' + ((e && e.message) || e));
      }
    });
  }

  function disconnect() {
    if (nat && typeof nat.disconnect === 'function') {
      selfDisconnectPending = 1;
      try { nat.disconnect(); } catch (_) {}
    }
    var pendingReject = connectReject;
    connectResolve = connectReject = null;
    if (autoReconnectTimer) { clearTimeout(autoReconnectTimer); autoReconnectTimer = null; }
    connected = false;
    connecting = false;
    failAllPending('蓝牙已断开');
    setScreenOn(false);
    ui('', '蓝牙已断开');
    if (pendingReject) { try { pendingReject(new Error('已取消连接')); } catch (_) {} }
  }

  function apiPath(url) {
    if (!url) return '';
    var s = String(url);
    if (s.charAt(0) === '/') return s;
    if (/^https?:\/\//i.test(s)) {
      try { var u = new URL(s); return u.pathname + u.search; } catch (_) { return ''; }
    }
    if (/^api\//i.test(s)) return '/' + s;
    return '';
  }

  function bodyToString(body) {
    if (body == null) return '';
    if (typeof body === 'string') return body;
    if (typeof URLSearchParams !== 'undefined' && body instanceof URLSearchParams) return body.toString();
    if (typeof body === 'object' && typeof body.toString === 'function') return body.toString();
    return String(body);
  }

  var origFetch = (typeof window !== 'undefined' && typeof window.fetch === 'function')
    ? window.fetch.bind(window) : null;
  if (typeof window !== 'undefined') {
    window.fetch = function (input, init) {
      var url = '';
      if (typeof input === 'string') url = input;
      else if (input && typeof input.url === 'string') url = input.url;
      var method = 'GET';
      if (input && typeof input === 'object' && input.method) method = String(input.method);
      if (init && init.method) method = String(init.method);
      method = method.toUpperCase();
      var path = apiPath(url);
      if (path.indexOf('/api/') !== 0) {
        if (origFetch) return origFetch(input, init);
        return Promise.reject(new Error('fetch 不可用'));
      }
      if (!connected) {
        return Promise.reject(new Error('蓝牙未连接：请点右下角「连接蓝牙」'));
      }
      var bodyText = (init && init.body != null) ? bodyToString(init.body) : '';
      var cacheKey = method === 'GET' ? (method + ' ' + path) : '';
      if (cacheKey && inFlightGet[cacheKey]) return inFlightGet[cacheKey];
      var pr = bleRequest(method, path, bodyText).then(function (res) {
        var status = res.status;
        if (typeof Response === 'function') {
          try {
            return new Response(res.text, { status: status, headers: { 'Content-Type': 'application/json' } });
          } catch (_) { /* 退回最小响应对象 */ }
        }
        return {
          ok: status >= 200 && status < 300,
          status: status,
          statusText: '',
          text: function () { return Promise.resolve(res.text); },
          json: function () { return Promise.resolve().then(function () { return JSON.parse(res.text); }); }
        };
      });
      if (cacheKey) {
        inFlightGet[cacheKey] = pr;
        var clear = function () { delete inFlightGet[cacheKey]; };
        pr.then(clear, clear);
      }
      return pr;
    };
  }

  // OTA 固件上传（/update、multipart）不经 BLE：蓝牙控制页里禁用按钮并说明
  function patchOtaUi() {
    try {
      var go = document.getElementById('otaGo');
      if (!go || go.dataset.blePatched === '1') return;
      var pick = document.getElementById('otaPick');
      var goNew = go.cloneNode(true);
      goNew.dataset.blePatched = '1';
      goNew.disabled = true;
      go.parentNode.replaceChild(goNew, go);
      if (pick) {
        var pickNew = pick.cloneNode(true);
        pickNew.dataset.blePatched = '1';
        pickNew.disabled = true;
        pick.parentNode.replaceChild(pickNew, pick);
      }
      var name = document.getElementById('otaName');
      if (name) name.textContent = '蓝牙控制页不支持固件升级，请用 USB 或热点网页升级';
      var tag = document.getElementById('otaTag');
      if (tag) tag.textContent = '仅 USB / 热点';
    } catch (_) {}
  }

  if (typeof window !== 'undefined' && typeof window.XMLHttpRequest === 'function') {
    var xhrProto = window.XMLHttpRequest.prototype;
    var origOpen = xhrProto.open;
    var origSend = xhrProto.send;
    xhrProto.open = function (method, url) {
      this._t2bleUrl = String(url || '');
      return origOpen.apply(this, arguments);
    };
    xhrProto.send = function () {
      if (this._t2bleUrl && this._t2bleUrl.indexOf('/update') === 0) {
        var xhr = this;
        setTimeout(function () {
          xhr.status = 0;
          xhr.readyState = 4;
          if (typeof xhr.onerror === 'function') xhr.onerror();
        }, 0);
        return;
      }
      return origSend.apply(this, arguments);
    };
  }

  window.__t2bleNativeOnEvent = function (type, payloadJson) {
    var p = null;
    try { p = payloadJson ? JSON.parse(payloadJson) : {}; } catch (_) { p = {}; }
    if (type === 'state') onState(p);
    else if (type === 'data') onData(p);
  };

  window.__t2bleNativeOnWrite = function (ws, ok, err) {
    var key = String(ws);
    var w = writePending[key];
    if (!w) return;
    delete writePending[key];
    clearTimeout(w.timer);
    if (ok) w.resolve(); else w.reject(new Error(err || '写入失败'));
  };

  if (typeof document !== 'undefined') {
    {
      try {
        var st = document.createElement('style');
        st.textContent =
          '#bleBar{position:fixed;right:10px;bottom:calc(86px + env(safe-area-inset-bottom,0px));z-index:2147483000;' +
          'display:flex;align-items:center;gap:8px;max-width:calc(100vw - 20px);padding:8px 10px 8px 12px;border-radius:999px;' +
          'background:rgba(17,17,22,.88);color:#fff;font:600 12px/1.2 -apple-system,"PingFang SC","Microsoft YaHei UI",sans-serif;' +
          'box-shadow:0 8px 26px rgba(0,0,0,.32);-webkit-backdrop-filter:blur(14px);backdrop-filter:blur(14px)}' +
          '#bleBar .bleDot{width:8px;height:8px;border-radius:50%;background:#ff9f0a;flex:none}' +
          '#bleBar.ok .bleDot{background:#32d74b}#bleBar.err .bleDot{background:#ff453a}' +
          '#bleBar .bleTxt{white-space:nowrap;overflow:hidden;text-overflow:ellipsis}' +
          '#bleBar button{border:0;border-radius:999px;padding:7px 12px;font:600 12px/1.2 -apple-system,"PingFang SC","Microsoft YaHei UI",sans-serif;' +
          'background:#0a84ff;color:#fff;cursor:pointer;flex:none}#bleBar button:disabled{opacity:.5}';
        (document.head || document.documentElement).appendChild(st);
      } catch (_) {}
    }
    if (document.readyState === 'loading') {
      document.addEventListener('DOMContentLoaded', function () {
        buildBar();
        ui(!hasBT ? 'err' : (connected ? 'ok' : ''), !hasBT ? '此设备不支持蓝牙' : (connected ? ('蓝牙已连接 · ' + devName) : '蓝牙未连接（点击连接）'));
      });
    } else {
      buildBar();
    }
    window.addEventListener('load', patchOtaUi);
  }

  // 板子重启/Wi-Fi 重连后 dashboard 会调 location.replace('/?resume=...')；
  // App 里资源是 file:///android_asset/ble_control.html，换成刷新本地页。
  if (typeof window !== 'undefined') {
    window.__t2bleResume = function () { try { location.reload(); } catch (_) {} };
    window.T2Ble = {
      connect: connect,
      disconnect: disconnect,
      request: bleRequest,
      isConnected: function () { return connected; },
      hasBluetooth: hasBT
    };
  }
})();
