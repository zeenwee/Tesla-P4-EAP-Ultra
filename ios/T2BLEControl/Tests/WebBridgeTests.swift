import XCTest
import WebKit
@testable import T2BLEControl

// Simulator fixture only. The app target has no simulated transport.
private final class FixtureLink: ControlLink {
    var state = LinkState(state: .disconnected)
    var onEvent: ((LinkEvent) -> Void)?
    var paths = [String]()
    var sizes = [Int]()
    var heldPath: String?
    var configured = false
    private(set) var connectCount = 0
    private(set) var tlssc = false
    private(set) var postPaths = [String]()
    private var line = Data()
    private let pump = WritePump()

    init() {
        pump.transmit = { [weak self] chunk in self?.capture(chunk) }
        pump.finish = { [weak self] seq, error in self?.onEvent?(.write(seq, error)) }
    }

    func connect() {
        connectCount += 1
        state = LinkState(state: .scanning)
        onEvent?(.state(state))
    }

    func ready() {
        state = LinkState(state: .ready, name: "JIANG-2CAN", mtu: 185)
        onEvent?(.state(state))
    }

    func disconnect() {
        pump.reset(reason: "蓝牙已断开")
        line = Data()
        state = LinkState(state: .disconnected)
        onEvent?(.state(state))
    }

    func write(seq: Int, bytes: Data) {
        sizes.append(bytes.count)
        pump.enqueue(seq: seq, bytes: bytes)
    }

    private func capture(_ chunk: Data) {
        line.append(chunk)
        defer { pump.acknowledge() }
        guard chunk.last == 10 else { return }
        defer { line = Data() }
        guard let request = try? JSONSerialization.jsonObject(with: line) as? [String: Any],
              let id = request["id"] as? Int, let path = request["path"] as? String else {
            XCTFail("Invalid request line")
            return
        }
        paths.append(path)
        guard path != heldPath else { return }
        var body: [String: Any] = ["note": "测试回包🚙"]
        if request["method"] as? String == "POST" {
            postPaths.append(path)
            if path == "/api/summon/tlssc-enable" { tlssc = true }
            if path == "/api/summon/tlssc-disable" { tlssc = false }
        }
        switch path {
        case let path where path.hasPrefix("/api/profile/select?"):
            configured = true
            body = ["ok": true, "rebooting": true]
        case let path where path.hasPrefix("/api/profile/status"):
            body = ["setupMode": !configured, "profile": 1, "topology": 1, "turn": 1,
                    "advancedEapSupported": true]
        case "/api/features/status":
            body = ["doorCancel": true]
        case "/api/system/build", "/api/system/stats":
            body["fwVersion"] = "S3-2can-fixture"
        case "/api/snapshot?groups=settings-lite":
            body = ["system": ["fwVersion": "S3-2can-fixture"]]
        case let url where url.hasPrefix("/api/snapshot?groups=home-fast"):
            let fast: [String: Any] = ["summon": ["canState": 1], "nag": ["canAState": 0, "torque": 0]]
            body = ["fast": fast, "slow": ["summon": ["tlssc": tlssc]]]
        case "/api/summon/stats":
            body = ["tlssc": tlssc, "tlsscPairReady": true, "canState": 1]
        case "/api/isa-suppression/config", "/api/driver-monitoring/config", "/api/continuous-ap/config":
            body = ["enabled": false, "supported": true, "method": 0]
        default: break
        }
        let response: [String: Any] = ["id": id, "ok": true, "status": 200, "body": body]
        guard let result = try? JSONSerialization.data(withJSONObject: response) else {
            XCTFail("Fixture response encoding")
            return
        }
        for byte in result + [10] {
            for reply in pump.receive(Data([byte])) { onEvent?(.data(reply)) }
        }
    }
}

@MainActor
final class WebBridgeTests: XCTestCase {
    private func makePage(_ link: FixtureLink) throws -> (UIWindow, WKWebView) {
        let scene = try XCTUnwrap(UIApplication.shared.connectedScenes.compactMap { $0 as? UIWindowScene }.first)
        let window = UIWindow(windowScene: scene)
        let controller = ControlViewController(link: link)
        window.rootViewController = controller
        window.isHidden = false
        controller.loadViewIfNeeded()
        return (window, controller.webView)
    }

    private func waitFor(_ web: WKWebView, _ expression: String, file: StaticString = #filePath,
                         line: UInt = #line) async throws {
        for _ in 0..<100 {
            if let value = try? await web.evaluateJavaScript("Boolean(\(expression))") as? Bool, value { return }
            try await Task.sleep(nanoseconds: 50_000_000)
        }
        let detail = try? await web.evaluateJavaScript("[document.readyState,window.T2Native?.getState(),document.querySelector('#bleBar')?.textContent].join(' / ')")
        XCTFail("Waiting for \(expression), got \(String(describing: detail))", file: file, line: line)
    }

    private func captureFixture(_ web: WKWebView, name: String) async throws {
        let image = try await web.takeSnapshot(configuration: nil)
        let capture = XCTAttachment(image: image)
        capture.name = "mock-" + name
        capture.lifetime = .keepAlways
        add(capture)
    }

    func testHostMarginsFollowBundledPageTheme() async throws {
        let (window, web) = try makePage(FixtureLink())
        defer { window.isHidden = true }
        try await waitFor(web, "document.readyState==='complete' && window.t2Theme")
        let host = try XCTUnwrap(window.rootViewController)
        for mode in ["dark", "light"] {
            _ = try await web.evaluateJavaScript("t2Theme.setMode('\(mode)')")
            let style: UIStatusBarStyle = mode == "dark" ? .lightContent : .darkContent
            for _ in 0..<40 where host.preferredStatusBarStyle != style {
                try await Task.sleep(nanoseconds: 50_000_000)
            }
            XCTAssertEqual(host.preferredStatusBarStyle, style)
            XCTAssertEqual(host.view.backgroundColor, web.themeColor)
        }
    }

    func testBundledPageAndPassthrough() async throws {
        let link = FixtureLink()
        let (window, web) = try makePage(link)
        defer { window.isHidden = true }
        try await waitFor(web, "window.T2Ble && document.readyState === 'complete'")
        try await waitFor(web, """
            T2Native.hasBluetooth() && ['connect','disconnect','writeChunk','setScreenOn','getState','hasBluetooth']
              .every(k => typeof T2Native[k] === 'function') &&
            JSON.parse(T2Native.getState()).state === 'disconnected' &&
            document.querySelector('#bleBar').innerText.includes('蓝牙未连接') &&
            ['otaChooseFile','otaFile','otaUpload','fwUpdInstall'].every(id => document.getElementById(id).disabled)
            """)
        _ = try await web.evaluateJavaScript("""
            fwUpdRender({checked:true,newer:true,autoInstallable:true,latest:'fixture'})
            """)
        try await waitFor(web, "document.getElementById('fwUpdInstall').disabled")
        _ = try await web.evaluateJavaScript("""
            fetch('data:text/plain,pass').then(r=>r.text()).then(t=>window.nonAPI=t);
            fetch('/api/system/build').catch(e=>window.failed=e.message);
            fetch('/update').then(()=>window.ota='http',e=>window.ota=e.message);
            void 0
            """)
        try await waitFor(web, "window.nonAPI === 'pass' && window.failed?.includes('蓝牙未连接') && window.ota && !window.ota.includes('蓝牙')")
        XCTAssertTrue(link.paths.isEmpty)
        _ = try await web.evaluateJavaScript("T2Ble.disconnect()")
        try await waitFor(web, "document.querySelector('#bleBar').innerText.includes('蓝牙已断开')")
    }

    func testReadyAutomaticReloadRealFetchAndDisconnect() async throws {
        let link = FixtureLink()
        let (window, web) = try makePage(link)
        defer { link.disconnect(); window.isHidden = true }
        try await waitFor(web, "document.readyState==='complete' && window.T2Ble")
        _ = try await web.evaluateJavaScript("""
            window.beforeReload=true;
            // Force a retry during the 350 ms transition. It must not emit a partial line.
            window.addEventListener('t2ble-connected', () => {
              fetch('/api/system/build').catch(()=>{});
            });
            void T2Ble.connect()
            """)
        try await waitFor(web, "JSON.parse(T2Native.getState()).state === 'connecting'")
        XCTAssertEqual(link.state.state, .scanning)
        link.ready()
        try await waitFor(web, """
            !window.beforeReload && window.T2Ble?.isConnected() && document.readyState === 'complete' &&
            JSON.parse(T2Native.getState()).mtu === 185 &&
            document.querySelector('#bleBar')?.innerText.includes('蓝牙已连接 · JIANG-2CAN')
            """)
        XCTAssertTrue(UIApplication.shared.isIdleTimerDisabled)
        XCTAssertFalse(link.paths.contains("/api/system/build"))
        // Boot also requests Wi-Fi status. Measure the explicit sequence separately.
        try await waitFor(web, "document.body.classList.contains('setup-active')")
        try await Task.sleep(nanoseconds: 500_000_000)
        let start = link.paths.count
        _ = try await web.evaluateJavaScript("""
            window.observed = [];
            (async () => {
              for (const url of ['/api/system/build', '/api/ble/status', '/api/wifi/status']) {
                const result = await (await fetch(url)).json();
                observed.push(result.note);
              }
            })(); void 0
            """)
        try await waitFor(web, "window.observed?.length === 3 && observed.every(x=>x==='测试回包🚙')")
        XCTAssertTrue(link.paths.contains("/api/profile/status"))
        let endpoints = ["/api/system/build", "/api/ble/status", "/api/wifi/status"]
        XCTAssertEqual(link.paths.dropFirst(start).filter { endpoints.contains($0) }, endpoints)
        XCTAssertTrue(link.sizes.contains(20))
        XCTAssertTrue(link.sizes.allSatisfy { 1...20 ~= $0 })

        link.heldPath = "/api/ble/status"
        _ = try await web.evaluateJavaScript("fetch('/api/ble/status').catch(e=>window.rejected=e.message); void 0")
        for _ in 0..<60 where link.paths.filter({ $0 == link.heldPath }).count < 2 {
            try await Task.sleep(nanoseconds: 50_000_000)
        }
        XCTAssertEqual(link.paths.filter { $0 == link.heldPath }.count, 2)
        link.disconnect()
        try await waitFor(web, """
            !T2Ble.isConnected() && window.rejected?.includes('断开') &&
            document.querySelector('#bleBar')?.innerText.includes('重连') &&
            JSON.parse(T2Native.getState()).state === 'disconnected'
            """)
        XCTAssertFalse(UIApplication.shared.isIdleTimerDisabled)
        link.heldPath = nil
        _ = try await web.evaluateJavaScript("window.beforeRetry = true; document.querySelector('#bleBar button').click()")
        try await waitFor(web, "JSON.parse(T2Native.getState()).state==='connecting'")
        link.ready()
        try await waitFor(web, """
            !window.beforeRetry && window.T2Ble?.isConnected() &&
            document.querySelector('#bleBar')?.innerText.includes('蓝牙已连接 · JIANG-2CAN')
            """)
        _ = try await web.evaluateJavaScript("fetch('/api/system/build').then(r=>r.json()).then(b=>window.version=b.fwVersion); void 0")
        try await waitFor(web, "window.version==='S3-2can-fixture'")
    }

    func testHomeFeaturesPairedTogglesSettingsAndBuildDedup() async throws {
        let link = FixtureLink()
        link.configured = true
        link.ready()
        let (window, web) = try makePage(link)
        defer { link.disconnect(); window.isHidden = true }
        try await waitFor(web, """
            window.T2Ble?.isConnected() && window.__t2ProfileId===1 && document.readyState==='complete' &&
            document.getElementById('doorCancelToggle').checked && !document.body.classList.contains('setup-active')
            """)
        XCTAssertTrue(link.paths.contains("/api/profile/status"))
        XCTAssertTrue(link.paths.contains("/api/features/status"))
        try await waitFor(web, """
            getComputedStyle(document.getElementById('promoModal')).display==='none' &&
            !document.body.classList.contains('promoOpen') &&
            getComputedStyle(document.body).overflowY==='visible' &&
            getComputedStyle(document.documentElement).overflowY==='auto'
            """)
        _ = try await web.evaluateJavaScript("""
            const one=fetch('/api/system/build'), two=fetch('/api/system/build');
            window.sameRequest=one===two;
            one.then(r=>r.json()).then(b=>window.firmware=b.fwVersion);
            void 0
            """)
        try await waitFor(web, "window.sameRequest && window.firmware==='S3-2can-fixture'")
        XCTAssertEqual(link.paths.filter { $0 == "/api/system/build" }.count, 1)
        try await waitFor(web, "document.getElementById('canBBadge').textContent==='RUNNING'")
        XCTAssertTrue(link.paths.contains { $0.hasPrefix("/api/snapshot?groups=home-fast") })
        _ = try await web.evaluateJavaScript("document.getElementById('tlsscToggle').click()")
        try await waitFor(web, "['tlsscToggle','tlsscToggle2'].every(id=>document.getElementById(id).checked)")
        XCTAssertTrue(link.tlssc)
        try await Task.sleep(nanoseconds: 350_000_000)
        try await waitFor(web, "document.getElementById('canBBadge').textContent==='RUNNING' && !document.body.innerText.includes('undefined')")
        try await captureFixture(web, name: "home")
        _ = try await web.evaluateJavaScript("document.getElementById('tlsscToggle2').click()")
        try await waitFor(web, "['tlsscToggle','tlsscToggle2'].every(id=>!document.getElementById(id).checked)")
        XCTAssertFalse(link.tlssc)
        XCTAssertEqual(link.postPaths, ["/api/summon/tlssc-enable", "/api/summon/tlssc-disable"])
        XCTAssertGreaterThanOrEqual(link.paths.filter { $0 == "/api/summon/stats" }.count, 2)
        _ = try await web.evaluateJavaScript("showPage('settings')")
        try await waitFor(web, "document.getElementById('sysFwBuild').textContent==='S3-2can-fixture'")
        XCTAssertTrue(link.paths.contains("/api/snapshot?groups=settings-lite"))
        try await Task.sleep(nanoseconds: 350_000_000)
        try await waitFor(web, "!document.body.innerText.includes('设置不可用') && document.getElementById('profileVersion').textContent.includes('S3-2can-fixture')")
        XCTAssertTrue(web.scrollView.isScrollEnabled)
        XCTAssertTrue(web.scrollView.bounces)
        try await captureFixture(web, name: "settings")
        _ = try await web.evaluateJavaScript("window.scrollTo(0,document.scrollingElement.scrollHeight)")
        try await waitFor(web, "scrollY>0 && scrollY+innerHeight >= document.scrollingElement.scrollHeight-2")
    }

    func testSaveThenRebootAutomaticallyReopensDashboard() async throws {
        let link = FixtureLink()
        link.ready()
        let (window, web) = try makePage(link)
        defer { window.isHidden = true }
        try await waitFor(web, "document.getElementById('setupTitle')?.textContent.includes('请选择车辆')")
        XCTAssertTrue(web.scrollView.isScrollEnabled)
        XCTAssertTrue(web.scrollView.bounces)
        XCTAssertTrue(web.superview === window.rootViewController?.view)
        XCTAssertFalse(web.superview?.clipsToBounds ?? true)
        let initial = try XCTUnwrap(web.url)
        XCTAssertTrue(initial.isFileURL)
        _ = try await web.evaluateJavaScript("""
            window.beforeSave=true;
            document.querySelector('[data-vehicle="MODEL_YL"]').click();
            document.getElementById('saveProfileBtn').click()
            """)
        try await waitFor(web, "document.getElementById('profileConfirmModal').classList.contains('show')")
        _ = try await web.evaluateJavaScript("document.getElementById('confirmProfileSave').click()")
        try await waitFor(web, "document.getElementById('profileRebootSub').textContent.includes('正在应用 Model Y L')")
        XCTAssertEqual(link.postPaths, ["/api/profile/select?profile=1&topology=1&turn=1"])
        // Simulate a board dropping the link AFTER sending the reboot acknowledgement.
        try await Task.sleep(nanoseconds: 350_000_000)
        link.disconnect()
        try await waitFor(web, "JSON.parse(T2Native.getState()).state==='connecting'")
        XCTAssertEqual(link.connectCount, 1)
        link.ready()
        try await waitFor(web, """
            !window.beforeSave && window.T2Ble?.isConnected() && window.__t2ProfileId===1 &&
            !document.body.classList.contains('setup-active') &&
            !document.body.classList.contains('promoOpen') &&
            document.querySelector('#bleBar')?.innerText.includes('蓝牙已连接 · JIANG-2CAN')
            """)
        XCTAssertEqual(web.url, initial)
        XCTAssertEqual(link.postPaths.count, 1)
        _ = try await web.evaluateJavaScript("T2Ble.disconnect()")
        try await waitFor(web, "JSON.parse(T2Native.getState()).state==='disconnected'")
        try await Task.sleep(nanoseconds: 1_600_000_000)
        XCTAssertEqual(link.connectCount, 1, "An explicit disconnect must not trigger reconnect")
        XCTAssertEqual(link.state.state, .disconnected)
    }

    func testResumeHelperReloadsBundledPageWithoutLosingLink() async throws {
        let link = FixtureLink()
        link.configured = true
        link.ready()
        let (window, web) = try makePage(link)
        defer { window.isHidden = true }
        try await waitFor(web, "window.__t2ProfileId===1 && typeof window.__t2bleResume==='function'")
        let initial = try XCTUnwrap(web.url)
        XCTAssertEqual(initial.lastPathComponent, "ble_control.html")
        _ = try await web.evaluateJavaScript("window.beforeResume=true; window.__t2bleResume({})")
        try await waitFor(web, """
            !window.beforeResume && location.protocol==='file:' && window.__t2ProfileId===1 &&
            window.T2Ble?.isConnected() && document.readyState==='complete' &&
            !document.body.classList.contains('promoOpen')
            """)
        try await Task.sleep(nanoseconds: 250_000_000)
        XCTAssertEqual(web.url, initial)
        XCTAssertTrue(web.scrollView.isScrollEnabled)
        XCTAssertTrue(web.scrollView.bounces)
        XCTAssertEqual(link.connectCount, 0)
    }

    func testPairingFailurePresentsRecoveryHint() async throws {
        let link = FixtureLink()
        let (window, web) = try makePage(link)
        defer { window.isHidden = true }
        try await waitFor(web, "window.T2Ble && document.readyState==='complete'")
        link.onEvent?(.pairingHelp)
        let alert = try XCTUnwrap(window.rootViewController?.presentedViewController as? UIAlertController)
        XCTAssertTrue(alert.message?.contains("忽略此设备") == true)
        XCTAssertTrue(alert.message?.contains("JIANG-2CAN") == true)
        alert.dismiss(animated: false)
    }

    func testWriteCallbackOnEncodingError() async throws {
        let (window, web) = try makePage(FixtureLink())
        defer { window.isHidden = true }
        try await waitFor(web, "window.T2Ble && document.readyState==='complete'")
        _ = try await web.evaluateJavaScript("""
            window.__t2bleNativeOnWrite = (seq,ok,err)=>{window.invalid=[seq,ok,err]};
            T2Native.writeChunk(42,'***',true)
            """)
        try await waitFor(web, "window.invalid?.[0]===42 && !invalid[1] && invalid[2].length>0")
    }

    func testImmediateReconnectWithDelayedDisconnectReceipt() async throws {
        let link = FixtureLink()
        link.ready()
        let (window, web) = try makePage(link)
        defer { link.disconnect(); window.isHidden = true }
        try await waitFor(web, "window.T2Ble?.isConnected() && document.readyState==='complete'")
        let emit = link.onEvent
        var late: LinkEvent?
        link.onEvent = { event in
            if case .state(let value) = event, value.state == .disconnected {
                late = event
            } else {
                emit?(event)
            }
        }
        _ = try await web.evaluateJavaScript("""
            T2Ble.disconnect();
            T2Ble.connect().then(()=>window.reconnected=true,()=>window.reconnected=false);
            void 0
            """)
        try await waitFor(web, "JSON.parse(T2Native.getState()).state==='connecting'")
        emit?(try XCTUnwrap(late))
        try await waitFor(web, "document.querySelector('#bleBar button').disabled")
        link.ready()
        try await waitFor(web, "window.reconnected === true && T2Ble.isConnected()")
        link.onEvent = emit
    }

    func testCSVBlobReachesNativeShareSheet() async throws {
        let (window, web) = try makePage(FixtureLink())
        defer { window.isHidden = true }
        try await waitFor(web, "window.T2Ble && document.readyState==='complete'")
        _ = try await web.evaluateJavaScript("""
            const a = document.createElement('a');
            a.download = 'T2-CAN_events_test.csv';
            a.href = URL.createObjectURL(new Blob(['a,b\\n1,2'],{type:'text/csv;charset=utf-8'}));
            document.body.appendChild(a);
            a.click()
            """)
        for _ in 0..<80 where window.rootViewController?.presentedViewController == nil {
            try await Task.sleep(nanoseconds: 50_000_000)
        }
        XCTAssertTrue(window.rootViewController?.presentedViewController is UIActivityViewController)
        window.rootViewController?.dismiss(animated: false)
    }
}
