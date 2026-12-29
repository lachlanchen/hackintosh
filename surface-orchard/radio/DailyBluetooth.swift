import Foundation

// Binding-12 publishes the internal USB function as a consequence of
// station firmware upload. Never try to start that upload from Bluetooth.
enum DailyBluetooth {
    static let station = "7fea12995fcf3d868d5e4526459c9cb3"
    typealias Row = StationOwner.Node
    enum Stop: Error { case changed, timeout }
    struct Identity: Equatable {
        let pci, gate, controller: UInt64
    }

    static func observed(_ pci: [Row], _ gates: [Row], _ controllers: [Row]) throws -> Identity? {
        guard pci.count == 1, gates.count <= 1, controllers.count <= 1 else { throw Stop.changed }
        let root = pci[0]
        guard root["IOObjectClass"] as? String == "IOPCIDevice",
              root["orchard,normal-station"] as? Data == Data([12]),
              root["orchard,native-wifi-trial"] as? Data == Data([1]),
              root["orchard,station-start"] == nil, root["orchard,lab-trial"] == nil,
              root["orchard,fusion"] == nil,
              root["vendor-id"] as? Data == Data([0xab,0x11,0,0]),
              root["device-id"] as? Data == Data([0x38,0x2b,0,0]),
              root["subsystem-vendor-id"] as? Data == Data([7,0,0,0]),
              root["subsystem-id"] as? Data == Data([0x5e,4,0,0]),
              root["pcidebug"] as? String == "1:0:0",
              let host = root["IORegistryEntryID"] as? UInt64, host != 0 else { throw Stop.changed }
        guard let card = controllers.first else { return nil }
        guard card["OrchardNoticeError"] == nil, card["OrchardStationStopped"] == nil,
              card["OrchardNativeController"] as? Bool == true else { throw Stop.changed }
        guard card["OrchardNativePort"] as? Bool == true else { return nil }
        guard let children = root["IORegistryEntryChildren"] as? [Row], children.count == 2,
              let gate = gates.first, let network = card["IORegistryEntryID"] as? UInt64,
              let control = gate["IORegistryEntryID"] as? UInt64,
              Set([0, host, control, network]).count == 4,
              let bands = card["MarvellFirmwareBands"] as? Int, (1...65535).contains(bands),
              root["orchard,native-wifi-ready"] as? Data == Data([1]) else { throw Stop.changed }
        let keys = ["IOObjectClass", "CFBundleIdentifier", "IORegistryEntryID", "OrchardNativePort",
                    "OrchardNativeController", "MarvellFirmwareBands", "OrchardStationStopped",
                    "OrchardNoticeError", "OrchardNativeState", "OrchardNativeRevision", "OrchardClassMismatch"]
        for item in [card,gate] {
            let view = item.filter { keys.contains($0.key) } as NSDictionary
            guard item["CFBundleIdentifier"] as? String == "brainworks.driver.MarvellW8897",
                  children.contains(where: { view == ($0.filter { keys.contains($0.key) } as NSDictionary) })
                else { throw Stop.changed }
        }
        guard card["IOObjectClass"] as? String == StationOwner.controller,
              gate["IOObjectClass"] as? String == StationOwner.gate,
              gate["OrchardNativeRevision"] as? String == "binding-12",
              gate["OrchardNativeState"] as? String == "matching",
              gate["OrchardClassMismatch"] == nil else { throw Stop.changed }
        return Identity(pci:host, gate:control, controller:network)
    }

    static func snapshot() throws -> Identity? {
        let view = try StationOwner()
        return try observed(view.pci, view.gates, view.controllers)
    }

    static func published(now: () -> TimeInterval, awake: () -> Bool,
                          observe: () throws -> Identity?, pause: () -> Void) throws -> Identity {
        var previous: TimeInterval = 0
        for _ in 0..<96 {
            let time = now()
            guard time >= previous, time < 240, awake() else { throw Stop.timeout }
            previous = time
            if let result = try observe() {
                let end = now()
                guard end >= time, end < 240, awake() else { throw Stop.timeout }
                return result
            }
            pause()
        }
        throw Stop.timeout
    }
}
