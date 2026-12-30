import XCTest

final class LayoutTests: XCTestCase {
    @MainActor
    func testOfflinePortraitAndLandscape() throws {
#if targetEnvironment(simulator)
        let app = XCUIApplication()
        let device = XCUIDevice.shared
        let original = device.orientation
        device.orientation = .portrait
        defer { device.orientation = original == .unknown ? .portrait : original }
        app.launch()
        let web = app.webViews.firstMatch
        XCTAssertTrue(web.waitForExistence(timeout: 10))
        let connect = web.buttons["连接蓝牙"].firstMatch
        XCTAssertTrue(connect.waitForExistence(timeout: 10))
        for orientation: UIDeviceOrientation in [.portrait, .landscapeLeft, .landscapeRight] {
            device.orientation = orientation
            let wide = orientation != .portrait
            let visible = NSPredicate { _, _ in
                let frame = web.frame
                return (frame.width > frame.height) == wide && connect.isHittable && frame.contains(connect.frame)
            }
            let check = XCTNSPredicateExpectation(predicate: visible, object: nil)
            XCTAssertEqual(XCTWaiter.wait(for: [check], timeout: 8), .completed)
            let image = XCTAttachment(screenshot: XCUIScreen.main.screenshot())
            image.name = wide ? (orientation == .landscapeLeft ? "left" : "right") : "portrait"
            image.lifetime = .keepAlways
            add(image)
        }

        // The supplied floating pill can cover a few words on a short display.
        // Verify that the surrounding setup screen can still scroll under it.
        let title = web.staticTexts.matching(NSPredicate(format: "label CONTAINS %@", "车辆配置状态不可用")).firstMatch
        XCTAssertTrue(title.waitForExistence(timeout: 3))
        let before = title.frame.minY
        let top = web.coordinate(withNormalizedOffset: CGVector(dx: 0.38, dy: 0.2))
        let bottom = web.coordinate(withNormalizedOffset: CGVector(dx: 0.38, dy: 0.8))
        bottom.press(forDuration: 0.1, thenDragTo: top)
        XCTAssertTrue(!title.exists || title.frame.minY < before || !title.isHittable)
        XCTAssertTrue(connect.isHittable)
        device.orientation = .portrait
        connect.tap()
        let error = web.staticTexts.matching(NSPredicate(format: "label CONTAINS %@", "连接失败")).firstMatch
        XCTAssertTrue(error.waitForExistence(timeout: 10))
        let failed = XCTAttachment(screenshot: XCUIScreen.main.screenshot())
        failed.name = "unavailable"
        failed.lifetime = .keepAlways
        add(failed)
#else
        throw XCTSkip("Simulator layout test")
#endif
    }
}
