# 2CAN 蓝牙控制 · iOS 1.0 (2)

使用 Xcode 打开 [T2BLEControl.xcodeproj](T2BLEControl.xcodeproj)，选择共享方案 `T2BLEControl` 和 iPhone 模拟器即可运行。App 支持 iOS 15.0 及以上的 iPhone，Bundle ID 为 `com.t2can.blecontrol`。本工程为独立的 Swift / UIKit 工程，使用 WebKit 和 CoreBluetooth，无第三方运行依赖。

[构建、测试与真机验收记录](Verification/验收记录.md) · [模拟器竖屏](Verification/sim-portrait.png) · [模拟回包首页](Verification/Mock/sim-mock-home.png) · [模拟回包设置页](Verification/Mock/sim-mock-settings.png)

## 本轮更新

使用 2026-12-27 版资料包的原始 HTML 与配套桥接脚本。产品介绍不再弹出，车型页和设置页各自使用网页指定的滚动区域。WKWebView 直接放入控制器根视图，允许滚动和回弹，页面重启恢复使用 `__t2bleResume` 重载同一份本地文件。

使用同一个 Bundle ID，版本 1.0，构建号从 1 增加到 2。更新 App 即可获得页面和重连修复。保存车型时的「先完整回包、再重启」由板端实现，需要板子运行包含延迟重启修复的固件。此次未刷板。

## 构建

在本目录执行。下列第一条命令生成模拟器 App，第二条生成未签名的真机 App。构建产物在 `DerivedData/Build/Products/` 下。

```sh
xcodebuild -project T2BLEControl.xcodeproj -scheme T2BLEControl \
  -derivedDataPath ./DerivedData -configuration Debug \
  -destination 'generic/platform=iOS Simulator' build

xcodebuild -project T2BLEControl.xcodeproj -scheme T2BLEControl \
  -derivedDataPath ./DerivedData -configuration Release \
  -destination 'generic/platform=iOS' CODE_SIGNING_ALLOWED=NO build
```

真机安装前需自行签名。工程没有预填开发团队、证书或描述文件。模拟器可以操作离线页面，点击「连接蓝牙」会显示蓝牙不可用。

## 自测

本次测试使用 iPhone 17 和 iOS 27.0 模拟器。若运行时不同，使用 `xcrun simctl list devices available` 查看可用设备后替换下方目的地。Xcode 27 的模拟器 XCTest 目标最低版本单独设为 17.0，App 的部署目标仍为 15.0。

```sh
xcodebuild -project T2BLEControl.xcodeproj -scheme T2BLEControl \
  -derivedDataPath ./DerivedData -configuration Debug \
  -destination 'platform=iOS Simulator,name=iPhone 17,OS=27.0' \
  -parallel-testing-enabled NO test

node Resources/_test_ble_android_bridge.cjs
node Resources/_test_ble_android_bridge.cjs --timeout
```

Node 只用于独立回归测试，第二个模式会额外等候一次真实的 30 秒请求超时。XCTest 的模拟固件只存在于测试目标中。

## 文件清单

| 文件 | 用途 |
| --- | --- |
| `T2BLEControl.xcodeproj/project.pbxproj`、`xcshareddata/xcschemes/T2BLEControl.xcscheme` | App、单元测试、UI 测试和共享方案 |
| `App/AppDelegate.swift` | UIKit 场景、窗口与退场清理 |
| `App/ControlViewController.swift` | 本地 WKWebView、桥接、常亮、页面对话框、CSV 分享和安全区颜色 |
| `App/BluetoothLink.swift` | 扫描、连接、通知、加密访问错误提示、写入与断开 |
| `App/BLEProtocol.swift` | 链路快照、RSSI 筛选、分片、UTF-8 行缓冲、请求匹配及超时 |
| `App/Info.plist`、`App/Assets.xcassets/` | 蓝牙权限说明、屏幕方向、显示名和图标 |
| `Resources/ble_control.html` | 从 2CAN 资料包原样复制，作为唯一控制页打包 |
| `Resources/ble_control_bridge_android.js` | 原样保留的内联脚本副本，仅供对照和测试，无需单独加载 |
| `Resources/_test_ble_android_bridge.cjs` | 从同系列项目适配的 Node 测试，2CAN 资料包未附此脚本 |
| `Tests/BLEProtocolTests.swift`、`Tests/WebBridgeTests.swift` | 协议测试、真实 WKWebView 配合模拟传输的集成测试 |
| `UITests/LayoutTests.swift` | 模拟器滚动、横竖屏、连接按钮及错误状态 |
| `.gitignore`、`.gitattributes` | 排除签名和构建产物，保留原始网页与脚本的行尾 |
| `README.md`、`Verification/` | 构建说明、验收记录、测试摘要和截图 |

本次只更新 2CAN iOS 工程。未改动 3CAN 工程和固件。2CAN 工程复用了同系列项目的通用代码与图标，所有源文件均放在此目录内，可独立复制和构建。

## 连接与页面行为

1. 给目标板上电，打开 App，点右下角「连接蓝牙」并允许访问蓝牙。按 Android 规则扫描 5 秒，接收名称以 `JIANG-2CAN` 开头或广播 NUS 服务的设备，按最强有效 RSSI 选择。多台设备可能使用相同的 NUS UUID，测试时建议仅给目标板上电。
2. 连接及服务发现限时 20 秒。NUS 服务为 `6E400001-B5A3-F393-E0A9-E50E24DCCA9E`，接收写入的 RX、发送通知的 TX 分别使用 `6E400002`、`6E400003` 前缀。先订阅 TX，订阅成功才进入 ready。首次写入加密 RX 时，如 iOS 提示配对，请点「配对」。系统负责保存绑定。
3. 页面会自动刷新一次。原生持有连接，`getState()` 同步读取实时状态。旧页面在刷新前重试的请求会在桥内结束，避免把半条 JSON 留给新页面。刷新完成后确认「蓝牙已连接 · JIANG-2CAN」以及设备实际回包。状态条只表示通知已订阅，首次访问的加密结果还需通过回包确认。
4. 如密钥失效，可在「设置 → 蓝牙」里忽略 JIANG-2CAN 后重新连接。固件已有 `POST /api/ble/forget` 能清绑定，App 不会自动调用。意外掉线或板子重启后由页面发起自动重连，最多 15 次。首次等待约 1.2 秒，失败后通常等待约 2.5 秒再试，不含扫描、连接耗时。主动断开会取消自动重试。
5. 此版本只申请前台蓝牙访问，没有启用可选的后台保活。首次配对、MTU、断线恢复的真机结果见验收记录。

## 接口约定

- 使用 `loadFileURL(_:allowingReadAccessTo:)` 加载包内文件，只允许主页面调用 `t2native`。在文档开始时注入 `window.T2Native` 的六个方法。同步状态通过内部专用的 WKUIDelegate prompt 返回，其余控制操作通过 WKScriptMessageHandler 传递。事件与写完成回调在主线程使用 `evaluateJavaScript` 调用。
- 保留网页原有的请求队列、同路径并发 GET 合并、30 秒请求超时及断线清理。只接受以 `/api/` 开头的 GET 和 POST。每行 JSON 不含换行最多 2048 字节。每片最多 20 字节，串行 `.withResponse`，8 秒未收到写完成回调即结束当前连接。MTU 根据系统写入上限估算，仅供状态回读。
- 通知按原始字节累计，见 LF 后再解码 UTF-8，以 id 匹配待处理请求。未知、过期或重复的响应会被丢弃。每轮连接使用独立的 central manager，断开时清除旧代理和计时器，迟到事件无法改变新连接。
- 非 API 的 fetch 交给 WebKit。`/update` 不走蓝牙。原网页内联脚本查找的是 `otaGo` 和 `otaPick`，实际控件名称不同。iOS 桥只锁定 `otaChooseFile`、`otaFile`、`otaUpload` 与 `fwUpdInstall` 的禁用状态，并拒绝安装指令，保留原页面内容、布局和右下角状态条。
