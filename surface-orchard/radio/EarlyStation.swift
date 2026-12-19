import Foundation

// Daily binding-12 only. A failed pre-login attempt must not turn
// into a pre-login crash loop on the next boot.
enum EarlyStation {
    typealias Node = StationBoot.Node
    enum Failure: Error { case notReady, pending, changed }

    static func console() -> uid_t? {
        var info = stat()
        guard lstat("/dev/console", &info) == 0, info.st_mode & S_IFMT == S_IFCHR else { return nil }
        return info.st_uid
    }

    static func allowed(_ uid: uid_t?, early: Bool) -> Bool {
        guard let uid = uid else { return false }
        return uid >= 501 || (early && uid == 0)
    }

    static func clearToStart(_ path: String) -> Bool {
        var info = stat()
        return lstat(path, &info) < 0 && errno == ENOENT
    }

    // Reserve before PCI attachment. Only the successful publisher may
    // remove its own directory. A pre-existing one always means login only.
    struct Attempt {
        let path: String
        private let inode: ino_t

        init(_ path: String) throws {
            var info = stat()
            guard mkdir(path, 0o700) == 0, lstat(path, &info) == 0,
                  info.st_mode & S_IFMT == S_IFDIR else { throw Failure.pending }
            self.path = path
            inode = info.st_ino
        }

        func finish() throws {
            var info = stat()
            guard lstat(path, &info) == 0, info.st_ino == inode,
                  info.st_mode & S_IFMT == S_IFDIR, rmdir(path) == 0 else { throw Failure.pending }
        }
    }

    struct Port: Equatable {
        let controller, port, station: UInt64
        let name: String
    }

    // PCI enumeration can precede the gate's first publication. Only the
    // pre-claim observer may wait; attachment always uses strict owner().
    struct Preclaim {
        private var pciID: UInt64?
        private var gateID: UInt64?

        mutating func observe(pci: [Node], gates: [Node], controllers: [Node]) throws -> StationBoot.Owner? {
            let other = StationBoot.marker == "orchard,station-start" ? "orchard,normal-station" : "orchard,station-start"
            guard controllers.isEmpty, let device = StationBoot.single(pci),
                  device["IOObjectClass"] as? String == "IOPCIDevice",
                  device[StationBoot.marker] as? Data == Data([12]), device[other] == nil,
                  device["orchard,native-wifi-trial"] as? Data == Data([1]),
                  device["orchard,native-wifi-ready"] == nil,
                  let id = device["IORegistryEntryID"] as? UInt64, id != 0,
                  pciID == nil || pciID == id else { throw Failure.changed }
            pciID = id
            let children = device["IORegistryEntryChildren"]
            if children == nil || (children as? [Node])?.isEmpty == true {
                // The independent gate query follows the PCI snapshot. A gate
                // may have appeared in between; never trust it in isolation.
                guard gateID == nil else { throw Failure.changed }
                if !gates.isEmpty {
                    guard let gate = StationBoot.single(gates),
                          gate["IOObjectClass"] as? String == "OrchardNativeGate",
                          gate["CFBundleIdentifier"] as? String == StationBoot.radio,
                          gate["OrchardNativeRevision"] as? String == "binding-12",
                          gate["OrchardNativeState"] as? String == "waiting",
                          gate["OrchardClassMismatch"] == nil,
                          let first = gate["IORegistryEntryID"] as? UInt64,
                          first != 0, first != id else { throw Failure.changed }
                    gateID = first
                }
                return nil
            }
            guard let owner = StationBoot.owner(pci: pci, gates: gates, controllers: controllers, attached: false),
                  gateID == nil || gateID == owner.gate else { throw Failure.changed }
            gateID = owner.gate
            return owner
        }
    }

    static func published(_ cards: [Node], controller: UInt64) -> Port? {
        guard let card = StationBoot.single(cards),
              card["IOObjectClass"] as? String == "MarvellW8897Controller",
              card["CFBundleIdentifier"] as? String == StationBoot.radio,
              card["IORegistryEntryID"] as? UInt64 == controller,
              card["OrchardNativeController"] as? Bool == true,
              card["OrchardNativePort"] as? Bool == true,
              card["OrchardNoticeError"] == nil, card["OrchardStationStopped"] == nil,
              let bands = card["MarvellFirmwareBands"] as? Int, (1...65535).contains(bands),
              let children = card["IORegistryEntryChildren"] as? [Node],
              let port = StationBoot.single(children.filter { $0["IOObjectClass"] as? String == "OrchardPort" }),
              let station = StationBoot.single(children.filter { $0["IOObjectClass"] as? String == "OrchardInfra" }),
              port["OrchardStationReady"] as? Bool == true, port["IOInterfaceType"] as? Int == 6,
              let name = port["BSD Name"] as? String, name.hasPrefix("en"),
              let index = UInt16(name.dropFirst(2)), name == "en" + String(index),
              station["IOInterfaceName"] as? String == name,
              let p = port["IORegistryEntryID"] as? UInt64,
              let s = station["IORegistryEntryID"] as? UInt64,
              Set([0, controller, p, s]).count == 4 else { return nil }
        return Port(controller: controller, port: p, station: s, name: name)
    }

    // Poll only observations. An identity change after a good sample
    // is not a delayed device and must never restart the attempt.
    static func stable<T: Equatable>(limit: Int, pause: () -> Void,
                                     read: () throws -> T?) throws -> T {
        var prior: T?
        for i in 0..<limit {
            if i != 0 { pause() }
            let current = try read()
            if let prior = prior {
                guard current == prior else { throw Failure.changed }
                return prior
            }
            prior = current
        }
        throw Failure.notReady
    }

#if ORCHARD_EARLY_USB
    static func backup(ipv4: Node?, link: Node?) -> Bool {
        ipv4?["PrimaryInterface"] as? String == "en1" && link?["Active"] as? Bool == true
    }

    // Work and the older native fallback share the USB station marker.
    // Only Work has the qualified standalone Type Cover driver.
    static func workCover(_ nodes: [Node]) -> Bool {
        guard let row = StationBoot.single(nodes),
              let marker = row["OrchardTypingGuard"] as? NSNumber,
              CFGetTypeID(marker) == CFBooleanGetTypeID(), marker.boolValue else { return false }
        return row["IOClass"] as? String == "SurfaceTypeCoverHIDEventDriver" &&
            row["CFBundleIdentifier"] as? String == "com.xavier.BigSurfaceHIDDriver" &&
            row["Transport"] as? String == "USB" && row["VendorID"] as? Int == 0x045e &&
            row["ProductID"] as? Int == 0x0922 && row["QuietTimeAfterTyping"] as? Int == 400
    }
#endif

    static func log(_ phase: String) {
        let session = console().map { $0 == 0 ? "system" : "user" } ?? "unknown"
#if ORCHARD_EARLY_USB
        print("Orchard USB: \(phase), console=\(session), uptime=\(Int(ProcessInfo.processInfo.systemUptime))s")
#else
        print("Orchard normal: \(phase), console=\(session), uptime=\(Int(ProcessInfo.processInfo.systemUptime))s")
#endif
        fflush(stdout)
    }
}
