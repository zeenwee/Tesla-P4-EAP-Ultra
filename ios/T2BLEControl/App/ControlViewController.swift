import UIKit
import WebKit

// WKUserContentController retains its handlers. Keep the controller weak.
private final class ScriptHandler: NSObject, WKScriptMessageHandler {
    weak var owner: ControlViewController?

    func userContentController(_ userContentController: WKUserContentController,
                               didReceive message: WKScriptMessage) {
        owner?.receive(message)
    }
}

final class ControlViewController: UIViewController {
    private static let page = Bundle.main.url(forResource: "ble_control", withExtension: "html")!
    private static let bridge = """
    (() => {
      'use strict';
      const send = message => window.webkit.messageHandlers.t2native.postMessage(message);
      const read = window.prompt.bind(window);
      // The old document may retry /profile/status while it waits for the
      // ready-triggered reload. Do not strand half a JSON line on the board.
      let reloading = false;
      window.addEventListener('t2ble-connected', () => {
        reloading = true;
        setTimeout(() => { reloading = false; }, 750);
      });
      window.T2Native = Object.freeze({
        hasBluetooth() { return true; },
        connect() { send({fn:'connect'}); },
        disconnect() { send({fn:'disconnect'}); },
        writeChunk(seq, b64, withResponse) {
          if (reloading) {
            queueMicrotask(() => window.__t2bleNativeOnWrite(seq, false, '连接成功，正在刷新页面'));
            return;
          }
          send({fn:'writeChunk', seq, b64, withResponse});
        },
        getState() { return read('T2Native.getState'); },
        setScreenOn(on) { send({fn:'setScreenOn', on: !!on}); }
      });

      // The shared JS looks for otaGo/otaPick. The 2CAN page uses other IDs
      // and may enable the install button again when version polling finishes.
      document.addEventListener('DOMContentLoaded', () => {
        for (const id of ['otaChooseFile','otaFile','otaUpload','fwUpdInstall']) {
          const el = document.getElementById(id);
          if (!el) continue;
          const lock = () => { if (!el.disabled) el.disabled = true; };
          lock();
          new MutationObserver(lock).observe(el, {attributes:true, attributeFilter:['disabled']});
        }
      }, {once:true});
    })();
    """

    private let link: ControlLink
    private(set) var webView: WKWebView!
    private var downloads: [ObjectIdentifier: URL] = [:]
    private var screenOn = false
    private var themeObserver: NSKeyValueObservation?
    private var statusStyle: UIStatusBarStyle = .darkContent
    override var preferredStatusBarStyle: UIStatusBarStyle { statusStyle }

    private func applyPageColor(_ color: UIColor) {
        view.backgroundColor = color
        var brightness: CGFloat = 0
        if color.getHue(nil, saturation: nil, brightness: &brightness, alpha: nil) {
            statusStyle = brightness < 0.5 ? .lightContent : .darkContent
            setNeedsStatusBarAppearanceUpdate()
        }
    }

    init(link: ControlLink) {
        self.link = link
        super.init(nibName: nil, bundle: nil)
    }

    required init?(coder: NSCoder) { fatalError("No storyboard") }

    override func viewDidLoad() {
        super.viewDidLoad()
        applyPageColor(UIColor(red: 236/255, green: 230/255, blue: 212/255, alpha: 1))
        let config = WKWebViewConfiguration()
        let handler = ScriptHandler()
        handler.owner = self
        config.userContentController.add(handler, name: "t2native")
        config.userContentController.addUserScript(WKUserScript(
            source: Self.bridge, injectionTime: .atDocumentStart, forMainFrameOnly: true))
        // The shared Android stylesheet sets overscroll-behavior: none on
        // the root. WebKit maps it back to UIScrollView after the first paint.
        // Keep the bundled page intact and allow the native edge bounce.
        config.userContentController.addUserScript(WKUserScript(
            source: "document.documentElement.style.overscrollBehavior = 'auto';",
            injectionTime: .atDocumentEnd, forMainFrameOnly: true))
        let web = WKWebView(frame: .zero, configuration: config)
        webView = web
        // Match only the native safe-area margins to the page's own theme.
        themeObserver = web.observe(\.themeColor, options: [.new]) { [weak self] web, _ in
            if let color = web.themeColor { self?.applyPageColor(color) }
        }
        web.uiDelegate = self
        web.navigationDelegate = self
        web.scrollView.contentInsetAdjustmentBehavior = .never
        web.scrollView.isScrollEnabled = true
        web.scrollView.bounces = true
        web.translatesAutoresizingMaskIntoConstraints = false
        view.addSubview(web)
        let safe = view.safeAreaLayoutGuide
        NSLayoutConstraint.activate([
            web.topAnchor.constraint(equalTo: safe.topAnchor),
            web.leadingAnchor.constraint(equalTo: safe.leadingAnchor),
            web.trailingAnchor.constraint(equalTo: safe.trailingAnchor),
            web.bottomAnchor.constraint(equalTo: safe.bottomAnchor)
        ])
        link.onEvent = { [weak self] event in self?.emit(event) }
        loadPage()
    }

    private func loadPage() {
        webView.loadFileURL(Self.page, allowingReadAccessTo: Self.page)
    }

    func close() {
        link.onEvent = nil
        link.disconnect()
        keepAwake(false)
    }

    private func keepAwake(_ enabled: Bool) {
        guard screenOn != enabled else { return }
        screenOn = enabled
        UIApplication.shared.isIdleTimerDisabled = enabled
    }

    private static func trusted(_ url: URL?) -> Bool {
        guard let url, url.isFileURL else { return false }
        return url.standardizedFileURL.path == page.standardizedFileURL.path
    }

    fileprivate func receive(_ message: WKScriptMessage) {
        guard message.webView === webView, message.frameInfo.isMainFrame,
              Self.trusted(message.frameInfo.request.url),
              let params = message.body as? [String: Any], let fn = params["fn"] as? String else { return }
        switch fn {
        case "connect": link.connect()
        case "disconnect": link.disconnect()
        case "writeChunk":
            guard let seq = params["seq"] as? Int else { return }
            guard let base64 = params["b64"] as? String, let bytes = Data(base64Encoded: base64),
                  !bytes.isEmpty else {
                emit(.write(seq, "写入数据编码错误"))
                return
            }
            // Accept the Android signature but never downgrade to unacknowledged writes.
            link.write(seq: seq, bytes: bytes)
        case "setScreenOn": keepAwake(params["on"] as? Bool == true)
        default: break
        }
    }

    private func json<T: Encodable>(_ value: T) -> String {
        guard let data = try? JSONEncoder().encode(value) else { return "null" }
        return String(decoding: data, as: UTF8.self)
    }

    private func emit(_ event: LinkEvent) {
        dispatchPrecondition(condition: .onQueue(.main))
        let script: String
        switch event {
        case .pairingHelp:
            showDialog(BluetoothLink.pairingHelp, kind: .alert) { _ in }
            return
        case let .state(value):
            if value.state == .disconnected || value.state == .error { keepAwake(false) }
            script = "window.__t2bleNativeOnEvent?.('state',\(json(json(value))))"
        case let .data(data):
            let payload = json(["b64": data.base64EncodedString()])
            script = "window.__t2bleNativeOnEvent?.('data',\(json(payload)))"
        case let .write(seq, error):
            script = "window.__t2bleNativeOnWrite?.(\(seq),\(error == nil),\(json(error ?? "")))"
        }
        webView.evaluateJavaScript(script, completionHandler: nil)
    }
}

extension ControlViewController: WKUIDelegate, WKNavigationDelegate {
    private enum DialogKind { case alert, confirm, text(String?) }

    // The control page uses native browser dialogs for edits and confirmations.
    // Never authorize an action when its UI cannot be presented.
    private func showDialog(_ message: String, kind: DialogKind, completion: @escaping (String?) -> Void) {
        guard viewIfLoaded?.window != nil, presentedViewController == nil else {
            completion(nil)
            return
        }
        let panel = UIAlertController(title: nil, message: message, preferredStyle: .alert)
        if case .text(let initial) = kind { panel.addTextField { $0.text = initial } }
        switch kind {
        case .alert: break
        case .confirm, .text:
            panel.addAction(UIAlertAction(title: "取消", style: .cancel) { _ in completion(nil) })
        }
        panel.addAction(UIAlertAction(title: "确定", style: .default) { [weak panel] _ in
            completion(panel?.textFields?.first?.text ?? "")
        })
        present(panel, animated: true)
    }

    func webView(_ webView: WKWebView, runJavaScriptAlertPanelWithMessage message: String,
                 initiatedByFrame frame: WKFrameInfo, completionHandler: @escaping () -> Void) {
        guard frame.isMainFrame, Self.trusted(frame.request.url) else { completionHandler(); return }
        showDialog(message, kind: .alert) { _ in completionHandler() }
    }

    func webView(_ webView: WKWebView, runJavaScriptConfirmPanelWithMessage message: String,
                 initiatedByFrame frame: WKFrameInfo, completionHandler: @escaping (Bool) -> Void) {
        guard frame.isMainFrame, Self.trusted(frame.request.url) else { completionHandler(false); return }
        showDialog(message, kind: .confirm) { completionHandler($0 != nil) }
    }

    func webView(_ webView: WKWebView, runJavaScriptTextInputPanelWithPrompt prompt: String,
                 defaultText: String?, initiatedByFrame frame: WKFrameInfo,
                 completionHandler: @escaping (String?) -> Void) {
        guard frame.isMainFrame, Self.trusted(frame.request.url) else { completionHandler(nil); return }
        // The first inline script needs the live state synchronously, even on reload.
        if prompt == "T2Native.getState" {
            completionHandler(json(link.state.snapshot))
        } else {
            showDialog(prompt, kind: .text(defaultText), completion: completionHandler)
        }
    }

    func webView(_ webView: WKWebView, decidePolicyFor navigationAction: WKNavigationAction,
                 decisionHandler: @escaping (WKNavigationActionPolicy) -> Void) {
        // This governs document navigation only. Non-API fetch/XHR stays in WebKit.
        if navigationAction.shouldPerformDownload,
           navigationAction.request.url?.scheme == "blob",
           Self.trusted(navigationAction.sourceFrame.request.url) {
            decisionHandler(.download)
            return
        }
        // The firmware web page navigates to /?resume=... after a reboot.
        // Its equivalent in this file-based host is the original bundled page.
        if let target = navigationAction.request.url, target.isFileURL, target.path == "/",
           target.query?.hasPrefix("resume=") == true, navigationAction.targetFrame?.isMainFrame == true,
           Self.trusted(navigationAction.sourceFrame.request.url) {
            decisionHandler(.cancel)
            loadPage()
            return
        }
        decisionHandler(Self.trusted(navigationAction.request.url) ? .allow : .cancel)
    }

    func webViewWebContentProcessDidTerminate(_ webView: WKWebView) {
        loadPage()
    }
}

// The bundled dashboard exports event and capture logs via <a download>.
extension ControlViewController: WKDownloadDelegate {
    func webView(_ webView: WKWebView, navigationAction: WKNavigationAction,
                 didBecome download: WKDownload) {
        download.delegate = self
    }

    func download(_ download: WKDownload, decideDestinationUsing response: URLResponse,
                  suggestedFilename: String, completionHandler: @escaping (URL?) -> Void) {
        let filename = (suggestedFilename as NSString).lastPathComponent
        guard filename.lowercased().hasSuffix(".csv") else { completionHandler(nil); return }
        let directory = FileManager.default.temporaryDirectory.appendingPathComponent(UUID().uuidString)
        do {
            try FileManager.default.createDirectory(at: directory, withIntermediateDirectories: true)
            let file = directory.appendingPathComponent(filename)
            downloads[ObjectIdentifier(download)] = file
            completionHandler(file)
        } catch { completionHandler(nil) }
    }

    func downloadDidFinish(_ download: WKDownload) {
        guard let file = downloads.removeValue(forKey: ObjectIdentifier(download)) else { return }
        let sheet = UIActivityViewController(activityItems: [file], applicationActivities: nil)
        sheet.completionWithItemsHandler = { _, _, _, _ in
            try? FileManager.default.removeItem(at: file.deletingLastPathComponent())
        }
        present(sheet, animated: true)
    }

    func download(_ download: WKDownload, didFailWithError error: Error, resumeData: Data?) {
        if let file = downloads.removeValue(forKey: ObjectIdentifier(download)) {
            try? FileManager.default.removeItem(at: file.deletingLastPathComponent())
        }
    }
}
