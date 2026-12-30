# JIANG-2CAN（2CAN S3）蓝牙控制 App · 苹果版（iOS）开发资料

> 2026-12-26 · 用于在 Mac 上开发 iOS 版「2CAN 蓝牙控制」App
> 对应 Android 版：`JIANG-2CAN-BLE控制-Android-v1.0.apk`（包名 `com.t2can.blecontrol`，版本 1.0）；
> 固件：`JIANG-2CAN-S3-2CAN-V1.0.zip` 里的 `S3-2can-V1.0`（2026-12-26 21:43:26 构建，已内置 BLE API / NUS 服务）。

---

## 1. 结论先行：iOS 怎么做

- **iOS 的 WKWebView / Safari 都不支持 Web Bluetooth**（`navigator.bluetooth`），所以和 Android 一样：
  **原生 App + WKWebView 内嵌 `web/ble_control.html` + 原生 CoreBluetooth 桥接**，复用同一套页面 UI 和 `/api/` 协议；固件**不需要**任何改动。
- Android 版页面桥接约定可以直接照抄：页面里的 `web/ble_control_bridge_android.js` 面向 `window.T2Native` 这一组 JS 接口，
  iOS 只需要在 WKWebView 里用 `WKScriptMessageHandler` / `evaluateJavaScript` 实现同名接口与两个回调即可（见第 4 节）。
- 另一种零开发方案：iOS 上装 **Bluefy** 浏览器打开 `web/ble_control_web.html`（Web Bluetooth 版）也能用；但要做独立 App 按下面做。

## 2. 设备与 BLE 协议（固件侧已实现，尚未真机蓝牙实测）

| 项 | 值 |
|---|---|
| 广播名 | `JIANG-2CAN`（过滤可用名称前缀 `JIANG-2CAN` 或服务 UUID，扫描 5 秒取 RSSI 最强） |
| 服务 UUID | `6E400001-B5A3-F393-E0A9-E50E24DCCA9E` |
| RX（写） | `6E400002-B5A3-F393-E0A9-E50E24DCCA9E` —— 固件要求**加密**，写之前需完成配对/加密 |
| TX（Notify） | `6E400003-B5A3-F393-E0A9-E50E24DCCA9E` —— 先开启通知（写 CCCD `0x2902` = 0x0001） |
| 配对 | Just Works + LE Secure Connections + Bonding（绑定存固件 NVS） |
| 请求格式 | 一行 JSON：`{"id":1,"method":"GET","path":"/api/system/build"}` 以 `\n` 结尾（也支持纯文本 `GET /api/...`） |
| 响应格式 | 一行 JSON：`{"id":1,"ok":true,"status":200,"body":{...}}` 以 `\n` 结尾；大响应会分成多次通知，按 MTU 分片，收到 `\n` 再解析 |
| 分片写入 | Android 版固定按 **20 字节**切片写入（不依赖 MTU 协商），每次写等回调再写下一片 |
| 限制 | 只允许 `/api/` 路径；请求行上限 2048 字节；RX 环 4096 字节；OTA 固件上传 `/update` **不走 BLE**（用 USB 或热点网页） |
| 常用接口 | `/api/system/build`、`/api/ble/status`、`/api/wifi/status`、`/api/profile/status`、各功能 `/api/...`；`/api/ble/forget` 清除绑定；`/api/ble/status` 可看 `taskCreated / ready / connected / advStarted / secEncrypted` 等 |

**Android 侧已验证的请求/响应形状**（供对照）：

```json
→ {"id":1,"method":"GET","path":"/api/system/build"}
← {"id":1,"ok":true,"status":200,"body":{"fwVersion":"S3-2can-V1.0","compiledAt":"Dec 26 2026 21:43:26",...}}
```

## 3. iOS CoreBluetooth 实现要点

参考 Android 实现：`android-src/app/src/main/java/com/t2can/blecontrol/BleManager.java`（状态机）、`NativeBridge.java`、`MainActivity.java`。

状态机（与 Android 一致）：

1. **扫描**：`CBCentralManager.scanForPeripherals(withServices: [SVC])`；也按名称 `JIANG-2CAN` 兜底过滤；5 秒超时 → 无设备报「未发现 JIANG-2CAN」。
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
<string>需要蓝牙以连接 2CAN 控制器</string>
<!-- 可选：后台保持连接 -->
<key>UIBackgroundModes</key>
<array><string>bluetooth-central</string></array>
```

建议工程参数：Bundle ID `com.t2can.blecontrol`、显示名「2CAN 蓝牙控制」、最低 iOS 15（或按需要），WebView 用 `WKWebView`，页面加载：
`Bundle.main.url(forResource: "ble_control", withExtension: "html")` 的 `loadFileURL(_:allowingReadAccessTo:)`。

## 4. 复用页面：iOS 的 WKWebView 桥接约定

`web/ble_control.html` 已经注入了 `web/ble_control_bridge_android.js`（面向原生桥），它在页面启动时会调用：

| JS → 原生（`window.T2Native`） | 说明 |
|---|---|
| `hasBluetooth()` → bool | 设备是否有蓝牙硬件（iOS 恒 true） |
| `connect()` | 开始扫描+连接+发现+通知；结果通过事件异步回传 |
| `disconnect()` | 断开连接 |
| `writeChunk(seq, base64, withResponse)` | 写一片（base64 编码的 20 字节），写完后调 `__t2bleNativeOnWrite(seq, ok, err)` |
| `getState()` → JSON 字符串 | `{"state":"ready|connecting|disconnected","name":"JIANG-2CAN","mtu":23}`，页面刷新后回读 |
| `setScreenOn(bool)` | 保持亮屏 |

原生 → JS（用 `webView.evaluateJavaScript` 调用）：

```js
window.__t2bleNativeOnEvent("state", JSON.stringify({state:"scanning|connecting|ready|disconnected|error", message:"…", name:"JIANG-2CAN", mtu:23}));
window.__t2bleNativeOnEvent("data",  JSON.stringify({b64:"<通知值 base64>"}));
window.__t2bleNativeOnWrite(seq, ok, err);
```

- 连接进入 `ready` 后，页面会**自动 `location.reload()` 一次**（原生连接不随页面刷新断开，页面再用 `getState()` 恢复已连接状态并拉真实数据），所以 `getState()` 必须实现。
- 原生调用 JS 要在主线程 `evaluateJavaScript`；JS 调原生用 `WKScriptMessageHandler`（`window.webkit.messageHandlers.t2native.postMessage({...})`）时，需要把 `ble_control_bridge_android.js` 里的 `window.T2Native.xxx` 换成你的 message handler 封装，或注入一段 polyfill：

```js
// 在页面脚本之前注入（WKUserScript atDocumentStart）
window.T2Native = {
  hasBluetooth(){ return true; },
  connect(){ webkit.messageHandlers.t2native.postMessage({fn:'connect'}); },
  disconnect(){ webkit.messageHandlers.t2native.postMessage({fn:'disconnect'}); },
  writeChunk(seq, b64, withResponse){ webkit.messageHandlers.t2native.postMessage({fn:'writeChunk', seq, b64, withResponse}); },
  getState(){ return window.__t2stateJson || '{"state":"disconnected"}'; },   // 由原生提前 evaluateJavaScript 写入
  setScreenOn(on){ webkit.messageHandlers.t2native.postMessage({fn:'setScreenOn', on}); }
};
```

- 页面可用 `web/_make_ble_android_page.py` 从固件面板模板重新生成（脚本里路径是 Windows 的，改成 Mac 路径即可；`dashboard_source.html` 在固件仓库 `t2can-waveshare-2ch\` 根目录，主题 CSS 已内联）。
- 页面里带「右下角蓝牙状态条 / 连接蓝牙按钮」，连上后显示「蓝牙已连接 · JIANG-2CAN」。

## 5. 目录说明

```
JIANG-2CAN-BLE控制-Android-v1.0.apk   Android 参考成品（com.t2can.blecontrol）
JIANG-2CAN-S3-2CAN-V1.0.zip           固件+Android 发布包（固件已内置 BLE API，刷板用）
android-src/                           Android 工程完整源码（Android Studio 可开；iOS 期对照用）
  app/src/main/java/com/t2can/blecontrol/{MainActivity,BleManager,NativeBridge}.java
  app/src/main/assets/ble_control.html
  app/build.gradle, build_apk.ps1 (Windows 一键重打包，Mac 不用)
web/                                   网页/桥接源码
  ble_control.html                     注入原生桥的控制页（Android/iOS 同一份）
  ble_control_bridge_android.js        原生桥 JS（fetch 拦截 / BLE 协议 / UI 状态条）
  ble_control_bridge.js                Web Bluetooth 版桥（Bluefy 浏览器用）
  ble_control_web.html                 Web Bluetooth 版控制页
  _make_ble_android_page.py            页面生成脚本
firmware-ref/                          固件协议参考（只读参考，不用改固件）
  ble_api.h                            BLE 接口实现：NUS 服务、配对、JSON 行协议、/api/ble/status、forget
  api_bridge_ws.h                      HTTP 路由被 BLE 复用的桥（invokeBleApi）
tools/ble_api_cli.py                   电脑端命令行调用示例（bleak / Python，Mac 上 pip install bleak）
```

## 6. 已知限制 / 未验证

- 2CAN 固件 BLE API 与 Android App 目前已编译/打包通过；**固件尚未刷板做 BLE 实测、Android 真机配对/MTU/重连也尚未实测**（板子不在电脑旁）。
- 蓝牙控制页 / App 不支持固件 OTA 升级（`/update` 走 HTTP）——用 USB 或热点网页升级。
- 蓝牙通道支持全部 `/api/`（与热点网页等价的参数/开关）；固件 RAM 较紧（BLE 服务常驻会多吃约 30–40 KB 堆），大量并发请求注意节流。
- iOS 真机首次连接：需要等系统弹配对弹窗点「配对」，再等「已连接」；如配对失败去系统蓝牙设置忽略 `JIANG-2CAN` 后重试。

## 7. 验收清单（iOS 版做好后）

1. 扫描能发现 `JIANG-2CAN`（5 秒内）；未发现时报「未发现 JIANG-2CAN」。
2. 连接 → 系统配对弹窗 → 点配对 → 页面自动刷新后显示「蓝牙已连接 · JIANG-2CAN」。
3. 首页卡片/设置页能读到数据（`/api/system/build`、`/api/profile/status`、`/api/features/status` 等）。
4. 切换某个开关（例如 TLSSC 的成对开关）后重新拉状态一致。
5. 断开/重启固件后点「重连」能恢复（页面不需要重新配对）。

## 8. 2026-12-27 更新（车型保存/重启、重连、滑动）

> 这一版固件 + 页面一起改的，Mac 侧照做即可。

1. **固件：重启类接口改为「先回响应、后重启」**。以前 `/api/profile/select`（保存车型并重启）、`/api/system/reboot`、`/api/system/reset-settings`、`/api/system/reset-nvs-keep-ble`、`/api/system/factory-reset` 在 handler 里 `server.send(...)` 之后立刻 `delay(300); restartT2CanSafely();`；走 BLE 时响应是 handler 返回后才 Notify 的，所以设备先重启、响应永远发不出去 → 页面只能报「无法确认保存结果」。现在 BLE capture 模式下这些 handler 只登记延迟重启，`ble_api.h` 在响应 Notify 完成后延时约 350 ms 再重启（`BleWebServer::deferReboot()/takeDeferredReboot()`）。**App 侧无需改协议**，`/api/profile/select` 会正常返回 `{"ok":true,"rebooting":true}`，随后 BLE 断开、设备重启。
2. **页面：重启后的「自动恢复」兼容本地资源页**。dashboard 原来在重连成功后调用 `location.replace('/?resume=...')`，这在 `file://`/`bundle://` 资源页会跳到空白错误页；`_make_ble_android_page.py` 生成时已改成 `window.__t2bleResume ? window.__t2bleResume(opts) : location.replace(...)`，桥里定义 `__t2bleResume = () => location.reload()`。**iOS 版请用新生成的 `web/ble_control.html`（或做同样替换）。**
3. **原生桥：断线自动重连**。`ble_control_bridge_android.js` 新增 `scheduleAutoReconnect()`：非用户主动断开时自动重试连接（最多 15 次，1.2–2.5 s 间隔）。重连成功（`ready`）后页面自身还有一次自动 `location.reload()`，所以保存车型后等设备重启完成、板子重新广播 → 自动连上 → 页面自动回到面板，不需要用户手动点「重连」。
4. **App 内隐藏产品介绍弹窗**（`promoModal` 的图片是 `/pics/*.jpg`，离线资源页里加载不到，且 `promoOpen` 会给 `body` 加 `overflow:hidden` 锁滚动）。生成器已把 `promoMaybeShow` 改成不再弹窗、不加 `promoOpen`。
5. **滚动兼容**：所有 `position:fixed/absolute` 的 `inset:0` 改为 `top/right/bottom/left:0`（兼容不支持 `inset` 的旧 WebView，如 Chromium < 87）；`.setupShell`（车型选择页）与 `.panel` 加 `-webkit-overflow-scrolling:touch`；去掉 `body.t2-2027{touch-action:pan-y}`；`overflow-x:hidden` 只放在 `html` 上（body 不再成为第二个滚动容器）。iOS 的 WKWebView 建议保留 `webView.scrollView.isScrollEnabled = true`、`bounces = true`，不要给外层加 `overflow:hidden`。
6. **iOS 侧也要做的两件事**：页面重新加载本地资源页（第 2 条已由新页面处理）；`__t2bleResume` 存在时 dashboard 只会 `location.reload()`，不会离开资源页。
