/* ==========================================================================
 * P4-3CAN 蓝牙控制桥（Web Bluetooth → 固件 BLE API）
 * 把页面里所有 /api/ 的 fetch 请求改走 BLE GATT（服务 6E400001-…，RX 写 / TX 通知），
 * 这样热点/网页打不开时，用本离线页面通过蓝牙即可完整控制设备（OTA 固件上传除外）。
 * 协议见固件 ble_api.h：一行 JSON {id,method,path,body}，响应同为一行 JSON。
 * ========================================================================== */
(function () {
  'use strict';

  var SVC = '6e400001-b5a3-f393-e0a9-e50e24dcca9e';
  var RX_UUID = '6e400002-b5a3-f393-e0a9-e50e24dcca9e';
  var TX_UUID = '6e400003-b5a3-f393-e0a9-e50e24dcca9e';
  var REQ_TIMEOUT_MS = 30000;

  var encoder = new TextEncoder();
  var decoder = new TextDecoder('utf-8');
  var hasBT = !!(typeof navigator !== 'undefined' && navigator.bluetooth &&
                 typeof navigator.bluetooth.requestDevice === 'function');

  var device = null, gattServer = null, rxCh = null, txCh = null;
  var connected = false, connecting = false, everConnected = false;
  var seq = 0, lineBuf = '';
  var pending = {};
  var queueTail = Promise.resolve();
  var useWithResponse = true;     // 首个请求用带响应写（触发配对/加密），成功后切无响应写提速
  var inFlightGet = {};
  var barEl = null, dotEl = null, txtEl = null, btnEl = null;

  function sleep(ms) { return new Promise(function (r) { setTimeout(r, ms); }); }

  function ui(state, text) {
    if (!barEl) return;
    barEl.className = 'bleBar' + (state ? ' ' + state : '');
    if (txtEl && text != null) txtEl.textContent = text;
    if (btnEl) {
      btnEl.textContent = connected ? '断开' : (connecting ? '连接中…' : (everConnected && device ? '重连' : '连接蓝牙'));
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
    txtEl.textContent = hasBT ? '蓝牙未连接（点击连接）' : '此浏览器不支持 Web Bluetooth';
    btnEl = document.createElement('button');
    btnEl.type = 'button';
    btnEl.textContent = '连接蓝牙';
    btnEl.addEventListener('click', function () {
      if (connected) disconnect(); else connect();
    });
    barEl.appendChild(dotEl);
    barEl.appendChild(txtEl);
    barEl.appendChild(btnEl);
    document.body.appendChild(barEl);
    if (!hasBT) barEl.className = 'bleBar err';
  }

  function errText(e) {
    if (!e) return '未知错误';
    if (e.name === 'NotFoundError') return '没有选择设备';
    if (e.name === 'SecurityError' || e.name === 'NotAllowedError') return '被拒绝：需要蓝牙权限/配对确认';
    if (e.name === 'NetworkError') return '蓝牙连接失败（请确认设备已上电、未被手机其他 App 占用）';
    return e.message || String(e);
  }

  function attachDevice() {
    if (!device) return;
    device.addEventListener('gattserverdisconnected', function () {
      connected = false;
      rxCh = null; txCh = null;
      failAllPending('蓝牙连接已断开');
      ui('err', everConnected ? '蓝牙已断开（设备可能重启），点「重连」' : '蓝牙未连接');
    });
  }

  async function connect() {
    if (connecting || connected) return;
    if (!hasBT) { ui('err', '此浏览器不支持 Web Bluetooth（用 Chrome/Edge；iPhone 可用 Bluefy）'); return; }
    connecting = true;
    ui('', '正在连接…');
    try {
      if (!device) {
        ui('', '请在弹出的列表里选 JIANG-P4-3can…');
        device = await navigator.bluetooth.requestDevice({
          filters: [{ services: [SVC] }, { namePrefix: 'JIANG-P4' }],
          optionalServices: [SVC]
        });
        attachDevice();
      }
      ui('', '连接中…（首次请在系统弹窗点配对/允许）');
      gattServer = await device.gatt.connect();
      ui('', '发现服务…');
      var svc = await gattServer.getPrimaryService(SVC);
      rxCh = await svc.getCharacteristic(RX_UUID);
      txCh = await svc.getCharacteristic(TX_UUID);
      txCh.addEventListener('characteristicvaluechanged', onNotify);
      await txCh.startNotifications();
      connected = true;
      everConnected = true;
      useWithResponse = true;
      ui('ok', '蓝牙已连接 · ' + (device.name || 'JIANG-P4-3can'));
      // 连接后触发一次刷新，让面板尽快填充数据
      try { window.dispatchEvent(new Event('p4ble-connected')); } catch (_) {}
    } catch (e) {
      connected = false;
      ui('err', '连接失败：' + errText(e));
    } finally {
      connecting = false;
      ui(connected ? 'ok' : (barEl && barEl.className.indexOf('err') >= 0 ? 'err' : ''), null);
    }
  }

  function disconnect() {
    try { if (device && device.gatt && device.gatt.connected) device.gatt.disconnect(); } catch (_) {}
    connected = false;
    rxCh = null; txCh = null;
    failAllPending('蓝牙已断开');
    ui('', '蓝牙已断开');
  }

  function failAllPending(reason) {
    var keys = Object.keys(pending);
    keys.forEach(function (k) {
      var p = pending[k];
      delete pending[k];
      try { clearTimeout(p.timer); } catch (_) {}
      try { p.reject(new Error(reason)); } catch (_) {}
    });
    lineBuf = '';
  }

  function onNotify(ev) {
    try {
      var dv = ev.target.value;
      var bytes = new Uint8Array(dv.buffer, dv.byteOffset, dv.byteLength);
      lineBuf += decoder.decode(bytes, { stream: true });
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

  async function writeLine(line, withResp) {
    var bytes = encoder.encode(line);
    for (var off = 0; off < bytes.length; off += 20) {
      var chunk = bytes.slice(off, Math.min(off + 20, bytes.length));
      if (!rxCh) throw new Error('蓝牙未连接');
      if (!withResp && typeof rxCh.writeValueWithoutResponse === 'function') {
        await rxCh.writeValueWithoutResponse(chunk);
      } else {
        await rxCh.writeValueWithResponse(chunk);
      }
    }
  }

  function rawRequest(method, path, bodyText, withResp) {
    return new Promise(function (resolve, reject) {
      if (!connected || !rxCh) { reject(new Error('蓝牙未连接')); return; }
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
      writeLine(line, withResp).catch(function (err) {
        var p = pending[key];
        if (p) { clearTimeout(p.timer); delete pending[key]; }
        reject(err);
      });
    });
  }

  function dispatch(method, path, bodyText) {
    function one(withResp) { return rawRequest(method, path, bodyText, withResp); }
    if (useWithResponse) {
      return one(true).then(function (res) { useWithResponse = false; return res; });
    }
    return one(false).catch(function (err) {
      var msg = String((err && err.message) || err);
      if (/timeout|GATT|Security|NotSupported|Network/i.test(msg)) {
        useWithResponse = true;
        return one(true);
      }
      throw err;
    });
  }

  function bleRequest(method, path, bodyText) {
    var run = function () { return dispatch(method, path, bodyText); };
    var p = queueTail.then(run, run);
    queueTail = p.then(function () {}, function () {});
    return p;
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
          } catch (_) { /* status 不支持时退回最小响应对象 */ }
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

  // OTA 固件上传（/update、multipart）不经 BLE：在蓝牙控制页里禁用按钮并说明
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
      this._p4bleUrl = String(url || '');
      return origOpen.apply(this, arguments);
    };
    xhrProto.send = function () {
      if (this._p4bleUrl && this._p4bleUrl.indexOf('/update') === 0) {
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
        ui(hasBT ? '' : 'err', hasBT ? '蓝牙未连接（点击连接）' : '此浏览器不支持 Web Bluetooth（用 Chrome/Edge；iPhone 可用 Bluefy）');
      });
    } else {
      buildBar();
    }
    window.addEventListener('load', patchOtaUi);
  }

  if (typeof window !== 'undefined') {
    window.P4Ble = {
      connect: connect,
      disconnect: disconnect,
      request: bleRequest,
      isConnected: function () { return connected; },
      hasBluetooth: hasBT
    };
  }
})();
