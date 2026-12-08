// ble_central.swift - acts like the phone (macOS, CoreBluetooth): finds "SynapSense",
// subscribes to its notify characteristic and prints every value with the host time
// in ms ("RX"), and to the live-values characteristic when the firmware has it ("LIVE").
// Build and use: docs/INTEGRATION.md ("BLE from a Mac without a phone").
//   ble_central SECONDS [PLAN]      PLAN = "t:action,..." (t = s after subscribing;
//                                   actions: read, unsub, sub, disconnect)
import Foundation
import CoreBluetooth

setvbuf(stdout, nil, _IOLBF, 0)
let svcUUID = CBUUID(string: "c6b1d0e0-3c2a-4b7f-92bc-4a5f35d60a11")
let chrUUID = CBUUID(string: "c6b1d0e1-3c2a-4b7f-92bc-4a5f35d60a11")
let liveUUID = CBUUID(string: "c6b1d0e3-3c2a-4b7f-92bc-4a5f35d60a11")   // live values (2026-12-08)
func ms() -> Int64 { Int64(Date().timeIntervalSince1970 * 1000) }
func log(_ s: String) { print("\(ms()) \(s)") }

let args = CommandLine.arguments
let seconds = args.count > 1 ? Double(args[1]) ?? 60 : 60
var plan: [(Double, String)] = []
if args.count > 2 {
    for item in args[2].split(separator: ",") {
        let parts = item.split(separator: ":")
        if parts.count == 2, let t = Double(parts[0]) { plan.append((t, String(parts[1]))) }
    }
}

final class Central: NSObject, CBCentralManagerDelegate, CBPeripheralDelegate {
    var cm: CBCentralManager!
    var per: CBPeripheral?
    var chr: CBCharacteristic?
    var planStarted = false
    var readPending = 0
    override init() { super.init(); cm = CBCentralManager(delegate: self, queue: nil) }

    func centralManagerDidUpdateState(_ c: CBCentralManager) {
        let names = ["unknown", "resetting", "unsupported", "unauthorized", "poweredOff", "poweredOn"]
        log("INFO bluetooth=\(names[min(c.state.rawValue, 5)])")
        if c.state == .poweredOn { c.scanForPeripherals(withServices: nil, options: nil); log("INFO scanning") }
    }
    func centralManager(_ c: CBCentralManager, didDiscover p: CBPeripheral,
                        advertisementData ad: [String: Any], rssi: NSNumber) {
        let name = (ad[CBAdvertisementDataLocalNameKey] as? String) ?? p.name ?? ""
        guard name == "SynapSense", per == nil else { return }
        log("INFO found name=\(name) rssi=\(rssi) adv_keys=\(ad.keys.sorted())")
        c.stopScan(); per = p; p.delegate = self; c.connect(p, options: nil)
    }
    func centralManager(_ c: CBCentralManager, didConnect p: CBPeripheral) {
        log("INFO connected"); p.discoverServices(nil)
    }
    func centralManager(_ c: CBCentralManager, didFailToConnect p: CBPeripheral, error: Error?) {
        log("INFO connect failed: \(String(describing: error))"); per = nil
        c.scanForPeripherals(withServices: nil, options: nil)
    }
    func centralManager(_ c: CBCentralManager, didDisconnectPeripheral p: CBPeripheral, error: Error?) {
        log("INFO disconnected: \(String(describing: error))"); per = nil; chr = nil
    }
    func peripheral(_ p: CBPeripheral, didDiscoverServices error: Error?) {
        log("INFO services=\((p.services ?? []).map { $0.uuid.uuidString })")
        for s in p.services ?? [] where s.uuid == svcUUID { p.discoverCharacteristics(nil, for: s) }
    }
    func peripheral(_ p: CBPeripheral, didDiscoverCharacteristicsFor s: CBService, error: Error?) {
        for c in s.characteristics ?? [] {
            log("INFO characteristic=\(c.uuid.uuidString) properties=0x\(String(c.properties.rawValue, radix: 16))")
            if c.uuid == chrUUID {
                chr = c
                readPending += 1; p.readValue(for: c)
                p.setNotifyValue(true, for: c)
            }
            if c.uuid == liveUUID { p.setNotifyValue(true, for: c) }
        }
    }
    func peripheral(_ p: CBPeripheral, didUpdateNotificationStateFor c: CBCharacteristic, error: Error?) {
        log("INFO notifying=\(c.isNotifying) uuid=\(c.uuid.uuidString) error=\(String(describing: error))")
        if c.isNotifying && c.uuid == chrUUID && !planStarted {
            planStarted = true
            for (t, action) in plan {
                DispatchQueue.main.asyncAfter(deadline: .now() + t) { self.run(action) }
            }
        }
    }
    func run(_ action: String) {
        guard let p = per else { log("INFO \(action): not connected"); return }
        switch action {
        case "read": if let c = chr { readPending += 1; p.readValue(for: c); log("INFO read requested") }
        case "unsub": if let c = chr { p.setNotifyValue(false, for: c) }
        case "sub": if let c = chr { p.setNotifyValue(true, for: c) }
        case "disconnect": cm.cancelPeripheralConnection(p)
        default: log("INFO unknown action \(action)")
        }
    }
    func peripheral(_ p: CBPeripheral, didUpdateValueFor c: CBCharacteristic, error: Error?) {
        let text = String(data: c.value ?? Data(), encoding: .utf8) ?? "<binary \(c.value?.count ?? 0) bytes>"
        if c.uuid == liveUUID { log("LIVE \(text)"); return }
        // A value that arrives while a read is outstanding is reported as READ (CoreBluetooth
        // does not say whether it was a read response or a notification).
        if readPending > 0 && !c.isNotifying { readPending -= 1; log("READ \(text)") }
        else if readPending > 0 { readPending -= 1; log("READ? \(text)") }
        else { log("RX \(text)") }
    }
}

let central = Central()
RunLoop.main.run(until: Date().addingTimeInterval(seconds))
if let p = central.per { central.cm.cancelPeripheralConnection(p) }
RunLoop.main.run(until: Date().addingTimeInterval(1))
log("INFO done")
