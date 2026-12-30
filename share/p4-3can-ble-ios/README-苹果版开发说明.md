# P4-3CAN 蓝牙控制 App · 苹果版（iOS）开发资料

> 2026-12-27 · 用于在 Mac 上开发 iOS 版「P4-3CAN 蓝牙控制」App
> 对应 Android 版：`P4-3CAN-BLE控制-Android-v1.0`（包名 `com.p4can.blecontrol`，版本 1.0），固件：`P4-3CAN-ETH-WIFI-V2.0`（2026-12-27 版，C5/C6 双变体）。

---

## 1. 结论先行：iOS 怎么做

- **iOS 的 WKWebView / Safari 都不支持 Web Bluetooth**（`navigator.bluetooth`），所以和 Android 一样：
  **原生 App + WKWebView 内嵌 `web/ble_control.html` + 原生 CoreBluetooth 桥接**，复用同一套页面 UI 和 `/api/` 协议；固件**不需要**任何改动。
- Android 版页面桥接约定可以直接照抄：页面里的 `web/ble_control_bridge_android.js` 面向 `window.P4Native` 这一组 JS 接口，
  iOS 只需要在 WKWebView 里用 `WKScriptMessageHandler` / `evaluateJavaScript` 实现同名接口与两个回调即可（见第 4 节）。
- 另一种零开发方案：iOS 上装 **Bluefy** 浏览器打开 `web/ble_control.html`（Web Bluetooth 版）也能用；但要做独立 App 按下面做。

## 2. 设备与 BLE 协议（固件侧，已实测于 WIFI-C5 板）

| 项 | 值 |
|---|---|
| 广播名 | `JIANG-P4-3can`（过滤可用名称前缀 `JIANG-P4` 或服务 UUID，扫描 5 秒取 RSSI 最强） |
| 服务 UUID | `6E400001-B5A3-F393-E0A9-E50E24DCCA9E` |
| RX（写） | `6E400002-B5A3-F393-E0A9-E50E24DCCA9E` —— 固件要求**加密**，写之前需完成配对/加密 |
| TX（Notify） | `6E400003-B5A3-F393-E0A9-E50E24DCCA9E` —— 先开启通知（写 CCCD `0x2902` = 0x0001） |
| 配对 | Just Works + LE Secure Connections + Bonding（绑定存固件 NVS） |
| 请求格式 | 一行 JSON：`{"id":1,"method":"GET","path":"/api/system/build"}` 以 `\n` 结尾（也支持纯文本 `GET /api/...`） |
| 响应格式 | 一行 JSON：`{"id":1,"ok":true,"status":200,"body":{...}}` 以 `\n` 结尾；大响应会分成多次通知，按 MTU 分片，收到 `\n` 再解析 |
| 分片写入 | Android 版固定按 **20 字节**切片写入（不依赖 MTU 协商），每次写等回调再写下一片 |
| 限制 | 只允许 `/api/` 路径；请求行上限 2048 字节；RX 环 4096 字节；OTA 固件上传 `/update` **不走 BLE**（用 USB 或热点网页） |
| 常用接口 | `/api/system/build`、`/api/ble/status`、`/api/wifi/status`、`/api/profile/status`、各功能 `/api/...`；`/api/ble/forget` 清除绑定 |

**Android 实测过的请求/响应**（供对照）：

```json
→ {"id":1,"method":"GET","path":"/api/system/build"}
← {"id":1,"ok":true,"status":200,"body":{"fwVersion":"P4-3CAN-ETH-WIFI-V2.0","buildId":"B20261226_224243_364_52a7855dd018-rev3-c5","boardType":"WIFI-C5",...}}
```

## 3. iOS CoreBluetooth 实现要点

参考 Android 实现：`android-src/app/src/main/java/com/p4can/blecontrol/BleManager.java`（状态机）、`NativeBridge.java`、`MainActivity.java`。

状态机（与 Android 一致）：

1. **扫描**：`CBCentralManager.scanForPeripherals(withServices: [SVC])`；也按名称 `JIANG-P4` 兜底过滤；5 秒超时 → 无设备报「未发现 JIANG-P4-3can」。
2. **连接**：`central.connect(peripheral)`（20 秒超时）。
3. **发现服务/特征**：`discoverServices([SVC])` → `discoverCharacteristics([RX, TX], for: svc)`。
4. **开启通知**：`setNotifyValue(true, for: TX)`。
   - **iOS 没有 createBond / 配对 API**：首次访问加密特征（TX 通知 / RX 写）时系统自动弹出配对弹窗并由系统保存绑定。
     若之前绑过但密钥失效，让用户在「系统设置 → 蓝牙」忽略该设备后重试（或固件 `POST /api/ble/forget` 清绑定）。
5. **MTU**：iOS 的 `maximumWriteValueLength` 可读；但为了和固件/Android 行为一致，写入固定 **20 字节**最稳妥。
   若 `peripheralDidUpdateNotificationStateFor` 成功即可认为就绪（不需要 requestMtu）。
6. **写**：`writeValue(data, for: RX, type: .withResponse)`，串行队列，等 `didWriteValueFor`（8 秒超时）；全部写入带响应最稳。
7. **通知**：`didUpdateValueFor(TX)` → 字节流拼接到文本缓冲（UTF-8 可能跨片，需要流式解码）→ 按 `\n` 切行 JSON → 用 `id` 匹配 pending 请求。
8. **断开**：主动断开时忽略随后到来的 `didDisconnectPeripheral` 迟到事件，避免打断紧接着的重连（Android 版踩过这个坑，见 bridge 的 `selfDisconnectPending`）。

`Info.plist` 必填：

```xml
<key>NSBluetoothAlwaysUsageDescription</key>
<string>需要蓝牙以连接 P4-3CAN 控制器</string>
<!-- 可选：后台保持连接 -->
<key>UIBackgroundModes</key>
<array><string>bluetooth-central</string></array>
```

## 4. 复用页面：iOS 的 WKWebView 桥接约定

`web/ble_control.html` 已经注入了 `web/ble_control_bridge_android.js`（面向原生桥），它在页面启动时会调用：

| JS → 原生（`window.P4Native`） | 说明 |
|---|---|
| `hasBluetooth()` → bool | 设备是否有蓝牙硬件（iOS 恒 true） |
| `connect()` | 开始扫描+连接+发现+通知；结果通过事件异步回传 |
| `disconnect()` | 断开连接 |
| `writeChunk(seq, base64, withResponse)` | 写一片（base64 编码的 20 字节），写完后调 `__p4bleNativeOnWrite(seq, ok, err)` |
| `getState()` → JSON 字符串 | `{"state":"ready|connecting|disconnected","name":"JIANG-P4-3can","mtu":23}`，页面刷新后回读 |
| `setScreenOn(bool)` | 保持亮屏 |

原生 → JS（用 `webView.evaluateJavaScript` 调用）：

```js
window.__p4bleNativeOnEvent("state", JSON.stringify({state:"scanning|connecting|ready|disconnected|error", message:"…", name:"JIANG-P4-3can", mtu:23}));
window.__p4bleNativeOnEvent("data",  JSON.stringify({b64:"<通知值 base64>"}));
window.__p4bleNativeOnWrite(seq, ok, err);
```

- 连接进入 `ready` 后，页面会**自动 `location.reload()` 一次**（原生连接不随页面刷新断开，页面再用 `getState()` 恢复已连接状态并拉真实数据），所以 `getState()` 必须实现。
- 原生调用 JS 要在主线程 `evaluateJavaScript`；JS 调原生用 `WKScriptMessageHandler`（`window.webkit.messageHandlers.p4native.postMessage({...})`）时，需要把 `ble_control_bridge_android.js` 里的 `window.P4Native.xxx` 换成你的 message handler 封装，或注入一段 polyfill：

```js
// 在页面脚本之前注入（WKUserScript atDocumentStart）
window.P4Native = {
  hasBluetooth(){ return true; },
  connect(){ webkit.messageHandlers.p4native.postMessage({fn:'connect'}); },
  disconnect(){ webkit.messageHandlers.p4native.postMessage({fn:'disconnect'}); },
  writeChunk(seq, b64, withResponse){ webkit.messageHandlers.p4native.postMessage({fn:'writeChunk', seq, b64, withResponse}); },
  getState(){ return window.__p4stateJson || '{"state":"disconnected"}'; },   // 由原生提前 evaluateJavaScript 写入
  setScreenOn(on){ webkit.messageHandlers.p4native.postMessage({fn:'setScreenOn', on}); }
};
```

- 页面文件直接用 `web/dashboard_source.html` + `web/_make_ble_android_page.py` 也能重新生成（脚本内路径是 Windows 的，改成 Mac 路径即可）。

## 5. 目录说明

```
p4-3can-ble-ios-devkit.zip        整个资料包（解压即用）
p4-3can-ble-ios/
  README-苹果版开发说明.md         本文件
  apk/P4-3CAN-BLE控制-Android-v1.0.apk   Android 参考成品
  android-src/                     Android 工程完整源码（Android Studio 可打开）
    app/src/main/java/com/p4can/blecontrol/{MainActivity,BleManager,NativeBridge}.java
    app/src/main/assets/ble_control.html
    app/src/main/AndroidManifest.xml, app/build.gradle, ...
    build_apk.ps1                  Windows 一键重打包脚本
  web/                             网页/桥接源码
    ble_control.html               注入原生桥的控制页（Android/iOS 同一份）
    ble_control_bridge_android.js  原生桥 JS（fetch 拦截 / BLE 协议 / UI 状态条）
    ble_control_bridge.js          Web Bluetooth 版桥（Bluefy 浏览器用）
    ble_control_web.html           Web Bluetooth 版控制页
    dashboard_source.html          原始面板 HTML 模板
    _make_ble_android_page.py / _make_ble_page.py  页面生成脚本
    _test_ble_android_bridge.cjs / _test_ble_bridge.cjs  Node 自测（26/0 与 24/0）
  firmware-ref/                    固件协议参考（只读参考，不用改固件）
    ble_api.h                      BLE 接口实现：NUS 服务、配对、JSON 行协议、/api/ble/status、forget
    api_bridge_ws.h                HTTP 路由被 BLE 复用的桥（invokeBleApi）
  tools/ble_api_cli.py             电脑端命令行调用示例（bleak / Python）
  screenshots/                     模拟器截图（折叠内屏 / 外屏）
```

## 6. 已知限制 / 未验证

- Android App 已过 Node 逻辑自测（26/26）与 Android 15 模拟器安装/启动/原生扫描链路/折叠尺寸切换验证；
  **真机（小米等）BLE 真实配对/MTU/重连尚未实测**；iOS 版尚未开发。
- 蓝牙控制页 / App 不支持固件 OTA 升级（`/update` 走 HTTP）——用 USB 或热点网页升级。
- C6 无线板固件为同源编译，未上板实测；C5 已实测蓝牙接口正常。
- 页面所有功能都通过 `/api/` 走 BLE，蓝牙通道支持全部 `/api/`（与热点网页等价的参数/开关）。
