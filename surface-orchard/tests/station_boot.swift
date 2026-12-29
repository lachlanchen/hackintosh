import Foundation

@main enum StationTests {
    typealias Node = StationBoot.Node
    typealias Owner = StationBoot.Owner
    static let pristine = "registered=0 initComplete=0 initStatus=0 hwSpecStatus=0 lastEvent=0x0 eventCount=0\n"

    // Exercise the same Foundation number conversions as the registry parser.
    static func plist(_ rows: [Node]) -> [Node] {
        let p = try! PropertyListSerialization.data(fromPropertyList: rows, format: .xml, options: 0)
        return try! PropertyListSerialization.propertyList(from: p, format: nil) as! [Node]
    }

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
        func read(_ pci: Node, _ gates: [Node], _ cards: [Node], _ attached: Bool) -> Owner? {
            StationBoot.owner(pci: plist([pci]), gates: plist(gates), controllers: plist(cards), attached: attached)
        }
        precondition(read(dev, [gate], [], false) == Owner(pci: 1, gate: 2, controller: nil))
#if ORCHARD_EARLY
        var bare = dev
        bare.removeValue(forKey: "IORegistryEntryChildren")
        var empty = bare
        empty["IORegistryEntryChildren"] = [Node]()
        for partial in [[], [gate]] {
            var preclaim = EarlyStation.Preclaim()
            var n = 0
            let observed = try! EarlyStation.stable(limit: 4, pause: {}) {
                n += 1
                return try preclaim.observe(pci: plist([n == 1 ? bare : n == 2 ? empty : dev]),
                                            gates: plist(n == 1 ? [] : n == 2 ? partial : [gate]), controllers: [])
            }
            precondition(n == 4 && observed == Owner(pci: 1, gate: 2, controller: nil))
        }
        func reject(_ pci: [Node], _ gates: [Node], _ controllers: [Node], seen: [Node] = []) {
            var preclaim = EarlyStation.Preclaim()
            _ = try! preclaim.observe(pci: plist([bare]), gates: plist(seen), controllers: [])
            do {
                _ = try preclaim.observe(pci: plist(pci), gates: plist(gates), controllers: plist(controllers))
                fatalError("Unsafe pre-claim sample")
            } catch EarlyStation.Failure.changed {} catch { fatalError("Unexpected rejection") }
        }
        reject([], [], [])
        reject([bare, bare], [], [])
        reject([bare], [], [card])
        reject([bare], [gate, gate], [])
        reject([bare], [], [], seen: [gate])
        reject([dev], [], [])
        var badGate = gate
        badGate["OrchardClassMismatch"] = true
        reject([bare], [badGate], [])
        var replacement = gate
        replacement["IORegistryEntryID"] = 9
        reject([dev], [gate], [], seen: [replacement])
        for key in ["IORegistryEntryID", "orchard,native-wifi-ready", "IORegistryEntryChildren",
                    "orchard,normal-station", "orchard,station-start"] {
            var changed = bare
            changed[key] = 3
            reject([changed], [], [])
        }
#endif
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

#if ORCHARD_EARLY
    static func early() throws {
#if ORCHARD_EARLY_USB
        let primary = ["PrimaryInterface": "en1"], active = ["Active": true]
        precondition(EarlyStation.backup(ipv4: primary, link: active))
        precondition(!EarlyStation.backup(ipv4: ["PrimaryInterface": "en0"], link: active))
        precondition(!EarlyStation.backup(ipv4: primary, link: ["Active": false]))
        precondition(!EarlyStation.backup(ipv4: nil, link: active))
        let cover: Node = ["IOClass": "SurfaceTypeCoverHIDEventDriver",
                           "CFBundleIdentifier": "com.xavier.BigSurfaceHIDDriver",
                           "Transport": "USB", "VendorID": 0x045e, "ProductID": 0x0922,
                           "QuietTimeAfterTyping": 400, "OrchardTypingGuard": true]
        precondition(EarlyStation.workCover(plist([cover])))
        precondition(!EarlyStation.workCover([cover, cover]))
        precondition(!EarlyStation.workCover([]))
        for key in cover.keys {
            var missing = cover
            missing.removeValue(forKey: key)
            precondition(!EarlyStation.workCover(plist([missing])))
        }
        for invalid in [false, 1, "true"] as [Any] {
            var wrong = cover
            wrong["OrchardTypingGuard"] = invalid
            precondition(!EarlyStation.workCover(plist([wrong])))
        }
#endif
        precondition(EarlyStation.allowed(0, early: true))
        precondition(!EarlyStation.allowed(0, early: false))
        for mode in [false, true] {
            precondition(!EarlyStation.allowed(nil, early: mode))
            precondition(!EarlyStation.allowed(500, early: mode))
            precondition(EarlyStation.allowed(501, early: mode))
        }
        let tmp = FileManager.default.temporaryDirectory.appendingPathComponent(UUID().uuidString)
        let pending = tmp.path
        precondition(EarlyStation.clearToStart(pending))
        let first = try EarlyStation.Attempt(pending)
        precondition(!EarlyStation.clearToStart(pending))
        precondition((try? EarlyStation.Attempt(pending)) == nil)
        try first.finish()
        precondition(EarlyStation.clearToStart(pending))

        let port: Node = ["IOObjectClass": "OrchardPort", "IORegistryEntryID": 8,
                          "OrchardStationReady": true, "IOInterfaceType": 6, "BSD Name": "en4"]
        let station: Node = ["IOObjectClass": "OrchardInfra", "IORegistryEntryID": 9, "IOInterfaceName": "en4"]
        let card: Node = ["IOObjectClass": "MarvellW8897Controller", "IORegistryEntryID": 7,
                          "CFBundleIdentifier": StationBoot.radio, "OrchardNativeController": true,
                          "OrchardNativePort": true, "MarvellFirmwareBands": 7,
                          "IORegistryEntryChildren": [station, port]]
        let ready = EarlyStation.published(plist([card]), controller: 7)
        precondition(ready?.name == "en4" && EarlyStation.published(plist([card]), controller: 6) == nil)
        for key in card.keys {
            var copy = card
            copy.removeValue(forKey: key)
            precondition(EarlyStation.published(plist([copy]), controller: 7) == nil)
        }
        for key in ["OrchardStationStopped", "OrchardNoticeError"] {
            var copy = card
            copy[key] = 0
            precondition(EarlyStation.published(plist([copy]), controller: 7) == nil)
        }
        for children in [[port], [station], [port, port, station],
                         [port, station.merging(["IOInterfaceName": "en5"]) { _, new in new }]] {
            var copy = card
            copy["IORegistryEntryChildren"] = children
            precondition(EarlyStation.published(plist([copy]), controller: 7) == nil)
        }
        let other = EarlyStation.Port(controller: 7, port: 10, station: 9, name: "en4")
        for samples in [[nil, nil, ready], [nil, ready, nil], [nil, ready, other], [nil, ready, ready]] {
            var reads = samples.makeIterator()
            let result = try? EarlyStation.stable(limit: 3, pause: {}, read: { reads.next()! })
            precondition((result == ready) == (samples[1] == ready && samples[2] == ready))
        }
        print("Pre-login eligibility, interrupted attempt, publication and identity tests passed.")
    }
#endif

#if ORCHARD_SETTLED
    static func powerWindows() throws {
#if ORCHARD_LOGIN_WAIT
        try loginWindows()
#endif
        typealias Block = StationWindow.Block
        let pending = Owner(pci: 1, gate: 2, controller: nil)
        let idle = Owner(pci: 1, gate: 2, controller: 3)
        var samples = 0, owners = 0
        // Ignore a transient console gap but never forget the first gate.
        for change in [false, true] {
            samples = 0
            owners = 0
            let selected = try? StationWindow.preclaim(deadline: 180, now: { 0 }, pause: {}, ready: {
                samples += 1
                return samples == 2 ? .console : nil
            }, owner: {
                owners += 1
                return change && owners > 1 ? Owner(pci: 1, gate: 4, controller: nil) : pending
            }, note: { precondition($0 == .console) })
            precondition(change ? selected == nil && owners == 2 : selected == pending && owners == 3)
        }

        // Reproduce the short post-attach gap at all three check boundaries.
        // No new claim, reattachment or upload, regardless of delay.
        var cases = 0
        let gaps: [Block] = [.power, .console, .configuration, .registryChanged]
        for block in gaps {
#if ORCHARD_SNAPSHOT
            let cutoff = block == .registryChanged ? 30 : 29
#else
            let cutoff = 29
#endif
            for at in 1...3 {
                for missing in 0...31 {
                    var stage = 0, claims = 0, attaches = 0, starts = 0, reads = 0
                    var clock = 0.0
                    do {
                        try StationBoot.start(inspect: { $0 ? idle : pending }, environment: {
                            stage += 1
                            let expected = stage > 1 ? idle : pending
                            var remaining = stage == at ? missing : 0
                            let waited = try StationWindow.settle(expected, deadline: 180, now: { clock },
                                pause: { clock += 1 }, ready: {
                                    guard remaining > 0 else { return nil }
                                    remaining -= 1
                                    return block
                                }, owner: { expected }, note: { precondition($0 == block) })
                            precondition(waited == (stage == at && missing > 0))
                        }, waitForLogin: {}, claim: { claims += 1 }, attach: { attaches += 1 },
                           status: { reads += 1; return pristine }, startCore: { starts += 1 })
                        precondition(missing < cutoff && starts == 1 && reads == 1)
                        precondition(clock == Double(missing > 0 ? missing + 1 : 0))
                    } catch Block.deadline {
                        precondition(missing >= cutoff && starts == 0 && stage == at)
                    }
                    precondition(claims == attaches && claims == (at == 1 && missing >= cutoff ? 0 : 1))
                    cases += 1
                }
            }
        }
        for reason in Block.allCases where !reason.transient {
            let result = try? StationWindow.settle(idle, deadline: 180, now: { 0 },
                pause: { fatalError("unexpected wait") }, ready: { reason },
                owner: { fatalError("unexpected device access") }, note: { _ in })
            precondition(result == nil)
        }
        for changed in [pending, Owner(pci: 4, gate: 2, controller: 3),
                        Owner(pci: 1, gate: 4, controller: 3), Owner(pci: 1, gate: 2, controller: 4)] {
            for gap in gaps {
                for at in 1...3 {
                    var i = 0
                    let result = try? StationWindow.settle(idle, deadline: 180, now: { 0 }, pause: {},
                        ready: { i == 0 ? gap : nil }, owner: { i += 1; return i == at ? changed : idle },
                        note: { _ in })
                    precondition(result == nil && i == at)
                }
            }
        }
        var clock = 19.0
        let late = try? StationWindow.settle(idle, deadline: 20, now: { clock }, pause: {},
            ready: { nil }, owner: { clock += 1; return idle }, note: { _ in })
        precondition(late == nil)
        var polls = 0
        let stuck = try? StationWindow.settle(idle, deadline: 20, now: { 1 }, pause: {},
            ready: { polls += 1; return .power }, owner: { idle }, note: { _ in })
        precondition(stuck == nil && polls == 31)
#if ORCHARD_SNAPSHOT
        // Plain 24G720: a claim at 107s, invalid traversals at 120/139s,
        // deadline reached at 153s. The extra time cannot mask other faults.
        for (limit, gap, allowed) in [(254.0, Block.registryChanged, true),
                                      (160.0, .registryChanged, false),
                                      (254.0, .power, false), (254.0, .console, false),
                                      (254.0, .configuration, false), (254.0, .cameraClient, false)] {
            var times = [120.0, 129, 139, 153, 161].makeIterator()
            clock = 112
            var i = 0
            let passed = try? StationWindow.settle(idle, deadline: limit, now: { clock }, pause: {},
                ready: {
                    clock = times.next() ?? 300
                    i += 1
                    return i == 1 ? .registryChanged : i == 3 ? gap : nil
                }, owner: { idle }, note: { _ in })
            precondition((passed == true) == allowed)
            if allowed { precondition(i == 5) }
        }
#endif
        print("Readiness: \(cases) sample windows, 48 owner changes, hard stops and deadlines passed.")
    }
#if ORCHARD_LOGIN_WAIT
    static func loginWindows() throws {
        var time = 18.0
        var awake = true
        var owners = 0
        let early = try StationLogin.wait(early: true, now: { time }, pause: { preconditionFailure() },
                                          console: { preconditionFailure() }, awake: { false })
        precondition(early.uid == nil && early.deadline == 198)
        try early.validate(console: { nil }, awake: { false })
        let delayed = try StationLogin.wait(early: false, now: { time }, pause: { time += 2 }, console: {
            owners += 1
            return time < 2220 ? (time < 120 ? nil : 0) : 501
        }, awake: { awake })
        precondition(owners == 1103 && delayed.uid == 501 && delayed.deadline == 2402)
        try delayed.validate(console: { 501 }, awake: { awake })
        for owner: uid_t? in [nil, 0, 500, 502] {
            do { try delayed.validate(console: { owner }, awake: { true }); preconditionFailure() }
            catch StationWindow.Block.console {}
        }
        awake = false
        do { try delayed.validate(console: { 501 }, awake: { awake }); preconditionFailure() }
        catch StationWindow.Block.platform {}
        for mode in 0..<5 {
            time = 18
            let blocked = try? StationLogin.wait(early: false, now: { time },
                pause: { time += mode == 3 ? -1 : 2 },
                console: { mode == 0 ? 500 : mode == 1 ? (time == 18 ? 501 : 502) :
                          mode == 4 && time >= 3598 ? 501 : 0 },
                awake: { mode != 2 || time == 18 })
            precondition(blocked == nil)
        }
        print("Deferred login, owner change, wake refusal and bounded radio window passed.")
    }
#endif
#endif

    static func main() {
        fixture()
        sequence()
#if ORCHARD_EARLY
        try! early()
#endif
#if ORCHARD_SETTLED
        try! powerWindows()
#endif
        print("Station boot policy, simulated one-shot failures and PCI identity changes passed.")
    }
}
