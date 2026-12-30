import Foundation

struct LinkState: Codable, Equatable {
    enum Phase: String, Codable {
        case disconnected, scanning, connecting, ready, error
    }
    var state: Phase
    var name = "JIANG-2CAN"
    var mtu = 23
    var message: String?

    var snapshot: LinkState {
        var value = self
        if state == .scanning { value.state = .connecting }
        if state == .error { value.state = .disconnected }
        value.message = nil
        return value
    }
}

enum LinkEvent {
    case state(LinkState)
    case pairingHelp
    case data(Data)
    case write(Int, String?)  // sequence number, nil on success
}

protocol ControlLink: AnyObject {
    var state: LinkState { get }
    var onEvent: ((LinkEvent) -> Void)? { get set }
    func connect()
    func disconnect()
    func write(seq: Int, bytes: Data)
}

struct ScanChoice<Device> {
    private(set) var device: Device?
    private(set) var name: String?
    private var strength = Int.min

    mutating func consider(_ candidate: Device, advertisesService: Bool,
                           localName: String?, cachedName: String?, rssi: Int) {
        let names = [localName, cachedName].compactMap { $0 }
        let match = names.first { $0.hasPrefix("JIANG-2CAN") }
        guard advertisesService || match != nil else { return }
        // CoreBluetooth uses 127 when RSSI is unavailable.
        let level = rssi == 127 ? Int.min + 1 : rssi
        guard level > strength else { return }
        strength = level
        device = candidate
        name = match ?? names.first
    }
}

// Newline is never inside a UTF-8 multibyte sequence. Keep incomplete bytes
// untouched until the whole line can be decoded, including across callbacks.
struct NotificationLines {
    private var bytes = Data()
    private var discarding = false
    var limit = 8_000_000

    mutating func append(_ packet: Data) -> [Data] {
        var result = [Data]()
        for byte in packet {
            if byte == 0x0A {
                if !discarding && !bytes.isEmpty { result.append(bytes) }
                bytes = Data()
                discarding = false
            } else if !discarding {
                if bytes.count < limit {
                    bytes.append(byte)
                } else {
                    bytes = Data()
                    discarding = true
                }
            }
        }
        return result
    }
}

// The original JS bridge serializes requests and owns each fetch promise.
// Register the id *before* the final ATT write (a notify can precede its ACK).
struct LineProtocol {
    enum Failure: Error, Equatable {
        case malformed, tooLong, forbiddenPath
    }
    private struct Request: Decodable {
        let id: Int
        let method: String
        let path: String
    }
    private struct Reply: Decodable { let id: Int }

    private var outgoing = Data()
    private var incoming = NotificationLines()
    private var pending: [Int: TimeInterval] = [:]

    mutating func willWrite(_ chunk: Data, now: TimeInterval) throws {
        let final = chunk.last == 0x0A
        let content = final ? chunk.dropLast() : chunk[...]
        guard !content.contains(0x0A), !content.contains(0x0D) else { throw Failure.malformed }
        guard outgoing.count + content.count <= 2048 else { throw Failure.tooLong }
        outgoing.append(content)
        guard final else { return }
        defer { outgoing.removeAll(keepingCapacity: true) }
        guard let request = try? JSONDecoder().decode(Request.self, from: outgoing) else {
            throw Failure.malformed
        }
        guard ["GET", "POST"].contains(request.method) else { throw Failure.malformed }
        guard request.path.hasPrefix("/api/"),
              request.path.split(separator: "?").first != "/api/fwupdate/install" else {
            throw Failure.forbiddenPath
        }
        pending = pending.filter { $0.value > now }
        pending[request.id] = now + 30
    }

    mutating func receive(_ packet: Data, now: TimeInterval) -> [Data] {
        incoming.append(packet).compactMap { line in
            guard let reply = try? JSONDecoder().decode(Reply.self, from: line),
                  let deadline = pending.removeValue(forKey: reply.id), deadline > now else { return nil }
            return line + [0x0A]
        }
    }
}

// Driven on the central manager's serial main queue. Each JS call normally
// already contains <=20 bytes. Bound every physical write independently.
final class WritePump {
    static let chunkSize = 20
    static let timeout: TimeInterval = 8

    private struct Part {
        let seq: Int
        let data: Data
        let last: Bool
    }

    var transmit: ((Data) -> Void)?
    var finish: ((Int, String?) -> Void)?
    var onFailure: ((String) -> Void)?
    private var queue = [Part]()
    private var active: Part?
    private var timer: DispatchWorkItem?
    private var wire = LineProtocol()
    private var now: TimeInterval { ProcessInfo.processInfo.systemUptime }

    func enqueue(seq: Int, bytes: Data) {
        guard !bytes.isEmpty, bytes.count <= 2049 else {
            fail("写入长度错误")
            finish?(seq, "写入长度错误")
            return
        }
        for start in stride(from: bytes.startIndex, to: bytes.endIndex, by: Self.chunkSize) {
            let end = min(start + Self.chunkSize, bytes.endIndex)
            queue.append(Part(seq: seq, data: bytes.subdata(in: start..<end), last: end == bytes.endIndex))
        }
        pump()
    }

    private func pump() {
        guard active == nil, !queue.isEmpty else { return }
        let part = queue.removeFirst()
        active = part
        do {
            try wire.willWrite(part.data, now: now)
        } catch LineProtocol.Failure.tooLong {
            fail("请求超过 2048 字节")
            return
        } catch {
            fail("无效的蓝牙 API 请求")
            return
        }
        let timer = DispatchWorkItem { [weak self] in self?.timedOut() }
        self.timer = timer
        DispatchQueue.main.asyncAfter(deadline: .now() + Self.timeout, execute: timer)
        transmit?(part.data)
    }

    func acknowledge(error: String? = nil) {
        guard let part = active else { return }
        if let error { fail(error); return }
        timer?.cancel()
        timer = nil
        active = nil
        if part.last { finish?(part.seq, nil) }
        pump()
    }

    func receive(_ packet: Data) -> [Data] {
        wire.receive(packet, now: now)
    }

    func timedOut() {
        guard active != nil else { return }
        fail("写入超时")
    }

    private func fail(_ message: String) {
        // didWriteValueFor carries no seq. Retire this connection so its late
        // ACK cannot complete a different write or append to a partial line.
        reset(reason: message)
        onFailure?(message)
    }

    func reset(reason: String) {
        timer?.cancel()
        timer = nil
        let failed = ([active].compactMap { $0 } + queue).filter(\.last)
        active = nil
        queue.removeAll()
        wire = LineProtocol()
        failed.forEach { finish?($0.seq, reason) }
    }
}
