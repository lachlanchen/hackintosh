import Foundation

@main enum StationTests {
    typealias Node = StationBoot.Node
    typealias Owner = StationBoot.Owner
    static let pristine = "registered=0 initComplete=0 initStatus=0 hwSpecStatus=0 lastEvent=0x0 eventCount=0\n"

    static func fixture() {
        var gate: Node = ["IORegistryEntryID": 2, "IOObjectClass": "OrchardNativeGate",
                          "CFBundleIdentifier": StationBoot.radio, "OrchardNativeRevision": "binding-12",
                          "OrchardNativeState": "waiting"]
        var dev: Node = ["IOObjectClass": "IOPCIDevice", "pcidebug": "1:0:0", "IORegistryEntryID": 1,
                         "acpi-path": "IOACPIPlane:/_SB/PCI0@0/RP01@1c0000/PXSX@0",
                         "vendor-id": Data([0xab, 0x11, 0, 0]), "device-id": Data([0x38, 0x2b, 0, 0]),
                         "subsystem-vendor-id": Data([7, 0, 0, 0]), "subsystem-id": Data([0x5e, 4, 0, 0]),
                         "IOPCIExpressLinkStatus": 0x1011, "orchard,native-wifi-trial": Data([1]),
                         StationBoot.marker: Data([12]), "IORegistryEntryChildren": [gate]]
        let card: Node = ["IOObjectClass": "MarvellW8897Controller", "IORegistryEntryID": 3,
                          "CFBundleIdentifier": StationBoot.radio, "IOPCIPrimaryMatch": "0x2b3811ab",
                          "OrchardNativeController": true, "MarvellAutoStart": false,
                          "MarvellBringupStage": "unsupported", "MarvellBringupReason": "no-grounded-reset-semantic",
                          "MarvellBAR0MapStatus": "indexed-resource", "MarvellBAR2MapStatus": "indexed-resource"]
        // Exercise the same Foundation number conversions as the registry parser.
        func plist(_ rows: [Node]) -> [Node] {
            let p = try! PropertyListSerialization.data(fromPropertyList: rows, format: .xml, options: 0)
            return try! PropertyListSerialization.propertyList(from: p, format: nil) as! [Node]
        }
        func read(_ pci: Node, _ gates: [Node], _ cards: [Node], _ attached: Bool) -> Owner? {
            StationBoot.owner(pci: plist([pci]), gates: plist(gates), controllers: plist(cards), attached: attached)
        }
        precondition(read(dev, [gate], [], false) == Owner(pci: 1, gate: 2, controller: nil))
        for key in dev.keys {
            var copy = dev
            copy.removeValue(forKey: key)
            precondition(read(copy, [gate], [], false) == nil)
        }
        precondition(read(dev, [gate, gate], [], false) == nil)
        precondition(read(dev, [gate], [card], false) == nil)
        dev["orchard,native-wifi-ready"] = Data([1])
        precondition(read(dev, [gate], [], false) == nil)
        gate["OrchardNativeState"] = "matching"
        dev["IORegistryEntryChildren"] = [gate, card]
        precondition(read(dev, [gate], [card], true) == Owner(pci: 1, gate: 2, controller: 3))
        for key in card.keys {
            var changed = card
            changed.removeValue(forKey: key)
            precondition(read(dev, [gate], [changed], true) == nil)
        }
        for key in ["OrchardNoticeError", "MarvellFirmwareBands", "OrchardNativePort", "OrchardStationStopped"] {
            var changed = card
            changed[key] = 0
            precondition(read(dev, [gate], [changed], true) == nil)
        }
        for key in ["IORegistryEntryID", "OrchardNativeRevision", "OrchardNativeState", "OrchardClassMismatch"] {
            var changed = gate
            changed[key] = "other"
            precondition(read(dev, [changed], [card], true) == nil)
        }
        let surface: Node = ["idVendor": 0x045e, "idProduct": 0x0942]
        var usb: [Node] = [["idVendor": 0x0951, "idProduct": 0x1666], ["idVendor": 0x0bda, "idProduct": 0xc811], surface]
        precondition(StationBoot.media(plist(usb)))
        precondition(!StationBoot.media([usb[0]]))
        precondition(!StationBoot.media([]) && !StationBoot.media([[:]]))
#if ORCHARD_NORMAL
        precondition(StationBoot.marker == "orchard,normal-station" && StationBoot.media([surface]))
        precondition(!StationBoot.media([usb[0], usb[1]]))
        var mixed = dev
        mixed["orchard,station-start"] = Data([12])
        precondition(read(mixed, [gate], [card], true) == nil)
        mixed.removeValue(forKey: StationBoot.marker)
        precondition(read(mixed, [gate], [card], true) == nil)
#else
        precondition(StationBoot.marker == "orchard,station-start" && !StationBoot.media([surface]))
        precondition(!StationBoot.media(usb + [usb[1]]))
#endif
        usb.append(["idVendor": 0x1286, "idProduct": 0x204c])
        precondition(!StationBoot.media(usb))
        var cam: Node = ["CFBundleIdentifier": StationBoot.camera, "FrontCaptureStatus": "idle",
                         "RearCaptureStatus": "idle", "FrontField": "full", "FrontSceneABI": 1, "RearSceneABI": 1]
        precondition(StationBoot.cameraIdle(plist([cam])))
        for field in ["FrontCaptureStatus", "RearCaptureStatus"] {
            var busy = cam
            busy[field] = "streaming"
            precondition(!StationBoot.cameraIdle([busy]))
        }
        cam["InfraredIDStatus"] = "idle"
        precondition(!StationBoot.cameraIdle([cam]))
        for field in pristine.split(whereSeparator: \.isWhitespace) {
            let s = pristine.replacingOccurrences(of: String(field), with: field.dropLast() + "1")
            precondition(!StationBoot.pristine(s))
        }
    }

    static func sequence() {
        let trace = ["wait", "login", "env", "wait", "claim", "attach", "card", "env",
                     "status", "card", "env", "start"]
        for fault in 0...trace.count {
            var seen = [String]()
            func step(_ name: String) throws {
                seen.append(name)
                if fault == seen.count { throw StationBoot.Rejected.changed }
            }
            do {
                try StationBoot.start(inspect: { attached in
                    try step(attached ? "card" : "wait")
                    return Owner(pci: 1, gate: 2, controller: attached ? 3 : nil)
                }, environment: { try step("env") }, waitForLogin: { seen.append("login") },
                   claim: { try step("claim") }, attach: { try step("attach") },
                   status: { try step("status"); return pristine }, startCore: { try step("start") })
                precondition(fault == 0 || fault == 2)
                precondition(seen == trace)
            } catch {
                precondition(fault > 0 && seen == Array(trace.prefix(fault)))
            }
        }
        for change in 1...4 {
            var reads = 0
            do {
                try StationBoot.start(inspect: { attached in
                    reads += 1
                    return Owner(pci: reads == change ? 11 : 1, gate: 2, controller: attached ? 3 : nil)
                }, environment: {}, waitForLogin: {}, claim: {}, attach: {},
                   status: { pristine }, startCore: { fatalError("started after identity change") })
                fatalError("accepted changed PCI owner")
            } catch {}
        }
    }

    static func main() {
        fixture()
        sequence()
        print("Station boot policy, simulated one-shot failures and PCI identity changes passed.")
    }
}
