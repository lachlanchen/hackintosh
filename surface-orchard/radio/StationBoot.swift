import Foundation

// Checks are over decoded IORegistry plists. No station name, keychain or packet data.
enum StationBoot {
    typealias Node = [String: Any]
    static let radio = "brainworks.driver.MarvellW8897"
    static let camera = "art.lazying.driver.OrchardFrontVideo"
    static let marker = "orchard,station-start"
    static let builds = [radio: "7fea12995fcf3d868d5e4526459c9cb3",
                         camera: "7d4645e7a8f83ed7a649345469fb6241"]

    struct Owner: Equatable {
        let pci, gate: UInt64
        let controller: UInt64?
    }

    static func single(_ nodes: [Node]) -> Node? {
        nodes.count == 1 ? nodes.first : nil
    }

    static func idle(_ card: Node) -> Bool {
        card["IOObjectClass"] as? String == "MarvellW8897Controller" &&
        card["CFBundleIdentifier"] as? String == radio &&
        card["IOPCIPrimaryMatch"] as? String == "0x2b3811ab" &&
        card["OrchardNativeController"] as? Bool == true &&
        card["MarvellAutoStart"] as? Bool == false &&
        card["MarvellBringupStage"] as? String == "unsupported" &&
        card["MarvellBringupReason"] as? String == "no-grounded-reset-semantic" &&
        card["MarvellBAR0MapStatus"] as? String == "indexed-resource" &&
        card["MarvellBAR2MapStatus"] as? String == "indexed-resource" &&
        ["OrchardNoticeError", "OrchardStationStopped", "MarvellFirmwareBands",
         "OrchardNativePort"].allSatisfy { card[$0] == nil }
    }

    static func owner(pci: [Node], gates: [Node], controllers: [Node], attached: Bool) -> Owner? {
        guard let device = single(pci),
              device["IOObjectClass"] as? String == "IOPCIDevice",
              device["pcidebug"] as? String == "1:0:0",
              device["acpi-path"] as? String == "IOACPIPlane:/_SB/PCI0@0/RP01@1c0000/PXSX@0",
              device["vendor-id"] as? Data == Data([0xab, 0x11, 0, 0]),
              device["device-id"] as? Data == Data([0x38, 0x2b, 0, 0]),
              device["subsystem-vendor-id"] as? Data == Data([7, 0, 0, 0]),
              device["subsystem-id"] as? Data == Data([0x5e, 4, 0, 0]),
              device["IOPCIExpressLinkStatus"] as? Int == 0x1011,
              device["orchard,native-wifi-trial"] as? Data == Data([1]),
              device[marker] as? Data == Data([12]),
              let pciID = device["IORegistryEntryID"] as? UInt64, pciID != 0,
              let children = device["IORegistryEntryChildren"] as? [Node],
              children.count == (attached ? 2 : 1),
              let gate = single(children.filter { $0["IOObjectClass"] as? String == "OrchardNativeGate" }),
              let gateID = gate["IORegistryEntryID"] as? UInt64, gateID != 0, gateID != pciID,
              let independent = single(gates),
              independent["IORegistryEntryID"] as? UInt64 == gateID else { return nil }
        for view in [gate, independent] {
            guard view["IOObjectClass"] as? String == "OrchardNativeGate",
                  view["CFBundleIdentifier"] as? String == radio,
                  view["OrchardNativeRevision"] as? String == "binding-12",
                  view["OrchardNativeState"] as? String == (attached ? "matching" : "waiting"),
                  view["OrchardClassMismatch"] == nil else { return nil }
        }
        if !attached {
            guard controllers.isEmpty, device["orchard,native-wifi-ready"] == nil else { return nil }
            return Owner(pci: pciID, gate: gateID, controller: nil)
        }
        guard device["orchard,native-wifi-ready"] as? Data == Data([1]),
              let card = single(controllers), idle(card),
              let nested = single(children.filter { $0["IOObjectClass"] as? String == "MarvellW8897Controller" }),
              idle(nested), let id = card["IORegistryEntryID"] as? UInt64,
              nested["IORegistryEntryID"] as? UInt64 == id, ![0, pciID, gateID].contains(id) else { return nil }
        return Owner(pci: pciID, gate: gateID, controller: id)
    }

    static func cameraIdle(_ nodes: [Node]) -> Bool {
        guard let cam = single(nodes) else { return false }
        return cam["CFBundleIdentifier"] as? String == camera &&
            cam["FrontCaptureStatus"] as? String == "idle" && cam["RearCaptureStatus"] as? String == "idle" &&
            cam["FrontField"] as? String == "full" && cam["FrontSceneABI"] as? Int == 1 &&
            cam["RearSceneABI"] as? Int == 1 && cam["InfraredIDStatus"] == nil
    }

    static func media(_ usb: [Node]) -> Bool {
        func count(_ vendor: Int, _ product: Int) -> Int {
            usb.filter { $0["idVendor"] as? Int == vendor && $0["idProduct"] as? Int == product }.count
        }
        return count(0x0951, 0x1666) == 1 && count(0x0bda, 0xc811) == 1 && count(0x1286, 0x204c) == 0
    }

    static func pristine(_ text: String) -> Bool {
        text.split(whereSeparator: \.isWhitespace) ==
            ["registered=0", "initComplete=0", "initStatus=0", "hwSpecStatus=0", "lastEvent=0x0", "eventCount=0"]
    }

    enum Rejected: Error { case changed }

    // Only the first two steps may wait. A failure at any boundary consumes
    // the attempt once claim() has been called, even if an operation timed out.
    static func start(inspect: (Bool) throws -> Owner, environment: () throws -> Void,
                      waitForLogin: () -> Void, claim: () throws -> Void, attach: () throws -> Void,
                      status: () throws -> String, startCore: () throws -> Void) throws {
        let original = try inspect(false)
        waitForLogin()
        try environment()
        guard original.controller == nil, try inspect(false) == original else { throw Rejected.changed }
        try claim()
        try attach()
        let card = try inspect(true)
        guard card.gate == original.gate, card.pci == original.pci, card.controller != nil
            else { throw Rejected.changed }
        try environment()
        guard try pristine(status()), try inspect(true) == card else { throw Rejected.changed }
        try environment()
        try startCore()
    }
}
