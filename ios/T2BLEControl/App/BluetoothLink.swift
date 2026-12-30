import CoreBluetooth
import Foundation

final class BluetoothLink: NSObject, ControlLink {
    private static let service = CBUUID(string: "6E400001-B5A3-F393-E0A9-E50E24DCCA9E")
    private static let rxID = CBUUID(string: "6E400002-B5A3-F393-E0A9-E50E24DCCA9E")
    private static let txID = CBUUID(string: "6E400003-B5A3-F393-E0A9-E50E24DCCA9E")
    private static let scanDuration: TimeInterval = 5
    private static let connectTimeout: TimeInterval = 20

    static let pairingHelp = "如果配对失败，请在「设置 → 蓝牙」中找到 JIANG-2CAN，点 ⓘ 并选择「忽略此设备」，然后回到 App 点「连接蓝牙」或「重连」，在系统弹窗点「配对」。"

    static func isPairingError(_ error: Error) -> Bool {
        let ns = error as NSError
        switch ns.domain {
        case CBErrorDomain:
            return [CBError.Code.peerRemovedPairingInformation, .encryptionTimedOut, .tooManyLEPairedDevices]
                .contains { $0.rawValue == ns.code }
        case CBATTErrorDomain:
            return [CBATTError.Code.insufficientAuthentication, .insufficientAuthorization,
                    .insufficientEncryption, .insufficientEncryptionKeySize].contains { $0.rawValue == ns.code }
        default: return false
        }
    }

    private enum ProtectedAccess { case idle, waiting, confirmed }
    private var access = ProtectedAccess.idle
    private var central: CBCentralManager?
    private var peripheral: CBPeripheral?
    private var rx: CBCharacteristic?
    private var tx: CBCharacteristic?
    private var choice = ScanChoice<CBPeripheral>()
    private var deadline: DispatchWorkItem?
    private let writes = WritePump()
    private(set) var state = LinkState(state: .disconnected)
    var onEvent: ((LinkEvent) -> Void)?

    override init() {
        super.init()
        writes.transmit = { [weak self] bytes in
            guard let self, let peripheral = self.peripheral, let rx = self.rx else { return }
            // iOS negotiates encryption and bonding on protected access.
            if self.access == .idle { self.access = .waiting }
            peripheral.writeValue(bytes, for: rx, type: .withResponse)
        }
        writes.finish = { [weak self] seq, message in self?.onEvent?(.write(seq, message)) }
        writes.onFailure = { [weak self] message in
            guard let self else { return }
            self.stop(reason: message, pairing: self.access == .waiting)
        }
    }

    func connect() {
        guard central == nil else { return }
        // A fresh manager identifies each attempt, even with the same board.
        // Initialize lazily so opening the offline UI doesn't request permission.
        central = CBCentralManager(delegate: self, queue: .main, options: [
            CBCentralManagerOptionShowPowerAlertKey: false
        ])
        change(.connecting, "正在检查蓝牙权限…")
    }

    func disconnect() {
        stop(reason: "蓝牙已断开", requested: true)
    }

    func write(seq: Int, bytes: Data) {
        guard state.state == .ready, rx != nil, peripheral != nil else {
            onEvent?(.write(seq, "蓝牙未连接"))
            return
        }
        writes.enqueue(seq: seq, bytes: bytes)
    }

    private func change(_ phase: LinkState.Phase, _ message: String) {
        state.state = phase
        state.message = message
        onEvent?(.state(state))
    }

    private func stop(_ error: Error?, fallback: String) {
        let pairing = error.map(Self.isPairingError) ?? false
        stop(reason: pairing ? "配对失败" : (error?.localizedDescription ?? fallback),
             pairing: pairing || access == .waiting)
    }

    private func stop(reason: String, requested: Bool = false, pairing: Bool = false) {
        let wasReady = state.state == .ready
        deadline?.cancel()
        deadline = nil
        let old = central
        let peer = peripheral
        central = nil
        peripheral = nil
        old?.delegate = nil
        peer?.delegate = nil
        if let old, old.state == .poweredOn {
            if old.isScanning { old.stopScan() }
            if let peer, peer.state != .disconnected { old.cancelPeripheralConnection(peer) }
        }
        choice = ScanChoice()
        access = .idle
        rx = nil
        tx = nil
        writes.reset(reason: reason)
        // The page rejects pending fetches on disconnected, not on error.
        state = LinkState(state: .disconnected)
        change((requested || wasReady) ? .disconnected : .error, reason)
        if pairing && !requested { onEvent?(.pairingHelp) }
    }

    private func beginScan(_ manager: CBCentralManager) {
        guard peripheral == nil, !manager.isScanning else { return }
        change(.scanning, "正在扫描 JIANG-2CAN…")
        // Filtering by UUID at the OS level would hide name-only advertisements.
        manager.scanForPeripherals(withServices: nil, options: [
            CBCentralManagerScanOptionAllowDuplicatesKey: true
        ])
        let task = DispatchWorkItem { [weak self, weak manager] in
            guard let self, let manager, manager === self.central else { return }
            self.endScan(manager)
        }
        deadline = task
        DispatchQueue.main.asyncAfter(deadline: .now() + Self.scanDuration, execute: task)
    }

    private func endScan(_ manager: CBCentralManager) {
        manager.stopScan()
        guard let best = choice.device else {
            stop(reason: "未发现 JIANG-2CAN（确认板子已上电、蓝牙未被其他手机占用）")
            return
        }
        peripheral = best
        best.delegate = self
        state.name = choice.name ?? state.name
        choice = ScanChoice()
        change(.connecting, "连接中…（首次请在系统弹窗点「配对」）")
        let task = DispatchWorkItem { [weak self, weak manager] in
            guard let self, let manager, manager === self.central, self.state.state != .ready else { return }
            self.stop(reason: "连接超时（请靠近板子后重试）")
        }
        deadline = task
        DispatchQueue.main.asyncAfter(deadline: .now() + Self.connectTimeout, execute: task)
        manager.connect(best)
    }
}

extension BluetoothLink: CBCentralManagerDelegate {
    func centralManagerDidUpdateState(_ central: CBCentralManager) {
        guard central === self.central else { return }
        switch central.state {
        case .poweredOn: beginScan(central)
        case .unauthorized: stop(reason: "请在系统设置里允许蓝牙访问")
        case .poweredOff: stop(reason: "请先打开系统蓝牙")
        case .unsupported: stop(reason: "此设备不支持蓝牙")
        case .resetting: stop(reason: "系统蓝牙正在重置，请稍后重试")
        case .unknown:
            if peripheral != nil || state.state == .scanning { stop(reason: "蓝牙不可用") }
        @unknown default: stop(reason: "蓝牙不可用")
        }
    }

    func centralManager(_ central: CBCentralManager, didDiscover peripheral: CBPeripheral,
                        advertisementData: [String: Any], rssi RSSI: NSNumber) {
        guard central === self.central, state.state == .scanning else { return }
        let advertisesService = [CBAdvertisementDataServiceUUIDsKey, CBAdvertisementDataOverflowServiceUUIDsKey]
            .contains { (advertisementData[$0] as? [CBUUID])?.contains(Self.service) == true }
        choice.consider(peripheral, advertisesService: advertisesService,
                        localName: advertisementData[CBAdvertisementDataLocalNameKey] as? String,
                        cachedName: peripheral.name, rssi: RSSI.intValue)
    }

    func centralManager(_ central: CBCentralManager, didConnect peripheral: CBPeripheral) {
        guard central === self.central, peripheral === self.peripheral, state.state == .connecting else { return }
        change(.connecting, "发现服务…")
        peripheral.discoverServices([Self.service])
    }

    func centralManager(_ central: CBCentralManager, didFailToConnect peripheral: CBPeripheral, error: Error?) {
        guard central === self.central, peripheral === self.peripheral else { return }
        stop(error, fallback: "连接失败")
    }

    func centralManager(_ central: CBCentralManager, didDisconnectPeripheral peripheral: CBPeripheral,
                        error: Error?) {
        guard central === self.central, peripheral === self.peripheral else { return }
        stop(error, fallback: "蓝牙已断开")
    }
}

extension BluetoothLink: CBPeripheralDelegate {
    func peripheral(_ peripheral: CBPeripheral, didDiscoverServices error: Error?) {
        guard peripheral === self.peripheral, state.state == .connecting else { return }
        guard error == nil, let service = peripheral.services?.first(where: { $0.uuid == Self.service }) else {
            stop(error, fallback: "板子缺少蓝牙控制服务（NUS）")
            return
        }
        peripheral.discoverCharacteristics([Self.rxID, Self.txID], for: service)
    }

    func peripheral(_ peripheral: CBPeripheral, didDiscoverCharacteristicsFor service: CBService, error: Error?) {
        guard peripheral === self.peripheral, service.uuid == Self.service, state.state == .connecting else { return }
        let chars = service.characteristics ?? []
        guard error == nil,
              let rx = chars.first(where: { $0.uuid == Self.rxID && $0.properties.contains(.write) }),
              let tx = chars.first(where: { $0.uuid == Self.txID && $0.properties.contains(.notify) }) else {
            stop(error, fallback: "板子蓝牙特征不完整")
            return
        }
        self.rx = rx
        self.tx = tx
        peripheral.setNotifyValue(true, for: tx)
    }

    func peripheral(_ peripheral: CBPeripheral, didUpdateNotificationStateFor characteristic: CBCharacteristic,
                    error: Error?) {
        guard peripheral === self.peripheral, characteristic === tx else { return }
        guard error == nil, characteristic.isNotifying else {
            stop(error, fallback: "订阅通知失败")
            return
        }
        guard state.state == .connecting else { return }
        deadline?.cancel()
        deadline = nil
        // The unacknowledged ATT payload limit + header estimates the link MTU.
        // This is display metadata only. All RX writes use 20 bytes with response.
        state.mtu = max(23, peripheral.maximumWriteValueLength(for: .withoutResponse) + 3)
        change(.ready, "蓝牙已连接")
    }

    func peripheral(_ peripheral: CBPeripheral, didWriteValueFor characteristic: CBCharacteristic,
                    error: Error?) {
        guard peripheral === self.peripheral, characteristic === rx else { return }
        if let error {
            // stop resets the queue and reports an error to every waiting seq.
            stop(error, fallback: "写入失败")
            return
        }
        access = .confirmed
        writes.acknowledge()
    }

    func peripheral(_ peripheral: CBPeripheral, didUpdateValueFor characteristic: CBCharacteristic,
                    error: Error?) {
        guard peripheral === self.peripheral, characteristic === tx, state.state == .ready else { return }
        if let error { stop(error, fallback: "读取失败"); return }
        guard let packet = characteristic.value else { return }
        for line in writes.receive(packet) { onEvent?(.data(line)) }
    }

    func peripheral(_ peripheral: CBPeripheral, didModifyServices invalidatedServices: [CBService]) {
        guard peripheral === self.peripheral, invalidatedServices.contains(where: { $0.uuid == Self.service }) else { return }
        stop(reason: "蓝牙服务已变更，请重连")
    }
}
