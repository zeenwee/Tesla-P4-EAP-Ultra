import CoreBluetooth
import XCTest
@testable import T2BLEControl

final class BLEProtocolTests: XCTestCase {
    private func request(_ id: Int, path: String = "/api/system/build") -> Data {
        Data("{\"id\":\(id),\"method\":\"GET\",\"path\":\"\(path)\"}\n".utf8)
    }

    private func reply(_ id: Int) -> Data {
        Data("{\"id\":\(id),\"ok\":true,\"status\":200,\"body\":\"跨片蓝牙🚙\"}\n".utf8)
    }

    func testScanFiltersAndStrongestRSSI() {
        var choice = ScanChoice<String>()
        choice.consider("stranger", advertisesService: false, localName: "OTHER", cachedName: nil, rssi: -1)
        XCTAssertNil(choice.device)
        choice.consider("service", advertisesService: true, localName: nil, cachedName: nil, rssi: -65)
        choice.consider("unknown", advertisesService: true, localName: nil, cachedName: nil, rssi: 127)
        XCTAssertEqual(choice.device, "service")
        choice.consider("name", advertisesService: false, localName: "JIANG-2CAN", cachedName: nil, rssi: -52)
        choice.consider("far", advertisesService: true, localName: nil, cachedName: "JIANG-2CAN", rssi: -85)
        XCTAssertEqual(choice.device, "name")
        XCTAssertEqual(choice.name, "JIANG-2CAN")
    }

    func testPairingRecoveryIsSpecificToBluetoothSecurityErrors() {
        for error in [
            NSError(domain: CBErrorDomain, code: CBError.Code.peerRemovedPairingInformation.rawValue),
            NSError(domain: CBATTErrorDomain, code: CBATTError.Code.insufficientAuthentication.rawValue),
            NSError(domain: CBATTErrorDomain, code: CBATTError.Code.insufficientEncryption.rawValue)
        ] {
            XCTAssertTrue(BluetoothLink.isPairingError(error))
        }
        XCTAssertFalse(BluetoothLink.isPairingError(NSError(domain: CBErrorDomain, code: 6)))
        XCTAssertFalse(BluetoothLink.isPairingError(NSError(domain: "other", code: 14)))
    }

    func testNoOTAOrUnsupportedMethodsOnTheWire() throws {
        var wire = LineProtocol()
        for path in ["/update", "/api/fwupdate/install", "/api/fwupdate/install?x=1", "https://example.com/api/test"] {
            XCTAssertThrowsError(try wire.willWrite(request(1, path: path), now: 0))
        }
        let bad = Data(#"{"id":2,"method":"DELETE","path":"/api/profile/status"}"#.utf8) + [10]
        XCTAssertThrowsError(try wire.willWrite(bad, now: 0))
        XCTAssertTrue(wire.receive(reply(1) + reply(2), now: 2).isEmpty)
    }

    func testSnapshot() {
        XCTAssertEqual(LinkState(state: .scanning).snapshot.state, .connecting)
        XCTAssertEqual(LinkState(state: .error).snapshot.state, .disconnected)
        let ready = LinkState(state: .ready, name: "test", mtu: 185)
        XCTAssertEqual(ready.snapshot, ready)
    }

    func testWritesAre20BytesAndOneAtATime() {
        let pump = WritePump()
        var packets = [Data]()
        var done = [Int]()
        pump.transmit = { packets.append($0) }
        pump.finish = { seq, err in XCTAssertNil(err); done.append(seq) }
        let one = request(1, path: "/api/控制器/蓝牙?值=你好")
        let two = request(2)
        pump.enqueue(seq: 11, bytes: one)
        pump.enqueue(seq: 12, bytes: two)
        let count = (one.count + 19) / 20
        for n in 1...(count + (two.count + 19) / 20) {
            XCTAssertEqual(packets.count, n)
            XCTAssertEqual(done, n <= count ? [] : [11])
            pump.acknowledge()
        }
        XCTAssertEqual(done, [11, 12])
        XCTAssertEqual(packets.reduce(Data(), +), one + two)
        XCTAssertTrue(packets.allSatisfy { (1...20).contains($0.count) })
        XCTAssertTrue(packets.prefix(count - 1).allSatisfy { $0.count == 20 })
    }

    func testNewlinesAndPartialFrames() {
        var lines = NotificationLines()
        XCTAssertEqual(lines.append(Data("first\n\nsec".utf8)), [Data("first".utf8)])
        XCTAssertEqual(lines.append(Data("ond\nthird\nf".utf8)), [Data("second".utf8), Data("third".utf8)])
        XCTAssertEqual(lines.append(Data("ourth\n".utf8)), [Data("fourth".utf8)])
    }

    func testOversizedNotificationResyncsAtNextLF() {
        var lines = NotificationLines(limit: 4)
        XCTAssertEqual(lines.append(Data("hello".utf8)), [])
        XCTAssertEqual(lines.append(Data("abc\nok\n".utf8)), [Data("ok".utf8)])
    }

    func testUTF8AcrossEveryByteBoundaryAndEarlyReply() {
        let pump = WritePump()
        let outgoing = request(5)
        for offset in stride(from: 0, to: outgoing.count, by: 20) {
            pump.enqueue(seq: offset, bytes: outgoing.subdata(in: offset..<min(offset + 20, outgoing.count)))
            if offset + 20 < outgoing.count { pump.acknowledge() }
        }
        let message = reply(5)
        for byte in message.dropLast() { XCTAssertEqual(pump.receive(Data([byte])), []) }
        XCTAssertEqual(pump.receive(Data([10])), [message])
        pump.acknowledge()
    }

    func testIDMatchingOutOfOrderUnknownDuplicateAndInvalidJSON() throws {
        var wire = LineProtocol()
        try wire.willWrite(request(1), now: 0)
        try wire.willWrite(request(2), now: 1)
        let packet = Data("bad\n{\"id\":null}\n".utf8) + reply(9) + reply(2) + reply(2) + reply(1)
        XCTAssertEqual(wire.receive(packet, now: 2), [reply(2), reply(1)])
    }

    func testRequestExpiry() throws {
        var wire = LineProtocol()
        try wire.willWrite(request(1), now: 0)
        try wire.willWrite(request(2), now: 10)
        XCTAssertEqual(wire.receive(reply(1) + reply(2), now: 30), [reply(2)])
    }

    func testPathAndUTF8ByteLimitExcludingLF() throws {
        var wire = LineProtocol()
        let base = "/api/蓝牙"
        let path = base + String(repeating: "a", count: 2049 - request(1, path: base).count)
        try wire.willWrite(request(1, path: path), now: 0)
        XCTAssertThrowsError(try wire.willWrite(request(2, path: path + "a"), now: 0)) {
            XCTAssertEqual($0 as? LineProtocol.Failure, .tooLong)
        }
        XCTAssertThrowsError(try wire.willWrite(request(3, path: "/update"), now: 0)) {
            XCTAssertEqual($0 as? LineProtocol.Failure, .forbiddenPath)
        }
    }

    func testTimeoutFailsActiveAndQueuedWritesAndIgnoresLateACK() {
        let pump = WritePump()
        var failed = [Int]()
        var errors = [String]()
        var sent = 0
        pump.finish = { seq, error in XCTAssertEqual(error, "写入超时"); failed.append(seq) }
        pump.onFailure = { errors.append($0) }
        pump.transmit = { _ in sent += 1 }
        pump.enqueue(seq: 1, bytes: request(1))
        pump.enqueue(seq: 2, bytes: request(2))
        XCTAssertEqual(WritePump.timeout, 8)
        pump.timedOut()
        pump.acknowledge()
        XCTAssertEqual(sent, 1)
        XCTAssertEqual(failed, [1, 2])
        XCTAssertEqual(errors, ["写入超时"])
    }

    func testDisconnectClearsPartialDataPendingAndActiveWrite() {
        let pump = WritePump()
        var failures = [Int]()
        pump.finish = { seq, error in if error != nil { failures.append(seq) } }
        pump.enqueue(seq: 1, bytes: request(1))
        for _ in 0..<3 { pump.acknowledge() }
        XCTAssertTrue(pump.receive(reply(1).prefix(16)).isEmpty)
        pump.enqueue(seq: 2, bytes: request(2))
        pump.reset(reason: "蓝牙已断开")
        XCTAssertEqual(failures, [2])
        XCTAssertTrue(pump.receive(reply(1)).isEmpty)
        pump.enqueue(seq: 3, bytes: request(3))
        for _ in 0..<3 { pump.acknowledge() }
        XCTAssertEqual(pump.receive(reply(3)), [reply(3)])
    }

    func testGATTErrorReportedOnce() {
        let pump = WritePump()
        var errors = [String]()
        pump.finish = { _, error in errors.append(error ?? "") }
        pump.enqueue(seq: 4, bytes: request(1))
        pump.acknowledge(error: "pairing failed")
        pump.timedOut()
        XCTAssertEqual(errors, ["pairing failed"])
    }

    func testLargeFragmentedResponse() throws {
        var wire = LineProtocol()
        try wire.willWrite(request(18), now: 0)
        let payload = String(repeating: "蓝牙🚗", count: 16_384)
        let line = Data("{\"id\":18,\"ok\":true,\"status\":200,\"body\":\"\(payload)\"}\n".utf8)
        var results = [Data]()
        for start in stride(from: 0, to: line.count, by: 181) {
            let end = min(start + 181, line.count)
            results += wire.receive(line[start..<end], now: 1)
        }
        XCTAssertEqual(results, [line])
    }

    @MainActor
    func testEightSecondDeadlineFiresWithoutACK() async {
        let pump = WritePump()
        let expired = expectation(description: "write timeout")
        let start = ProcessInfo.processInfo.systemUptime
        pump.finish = { seq, error in
            XCTAssertEqual(seq, 77)
            XCTAssertEqual(error, "写入超时")
            XCTAssertGreaterThanOrEqual(ProcessInfo.processInfo.systemUptime - start, 7.95)
            expired.fulfill()
        }
        pump.enqueue(seq: 77, bytes: request(1))
        await fulfillment(of: [expired], timeout: 11)
        withExtendedLifetime(pump) {}
    }
}
