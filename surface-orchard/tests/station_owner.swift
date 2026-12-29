import Foundation

// Compares only the fields the one-shot owner checks use. Neither the boot
// helper nor any code able to attach, open or start a device is linked.
@main enum OwnerComparison {
    typealias Node = StationOwner.Node
    enum Failure: Error { case query, mismatch }
    static let keys: Set<String> = [
        "IOObjectClass", "IORegistryEntryID", "CFBundleIdentifier", "IOPCIPrimaryMatch",
        "OrchardNativeController", "MarvellAutoStart", "MarvellBringupStage", "MarvellBringupReason",
        "MarvellBAR0MapStatus", "MarvellBAR2MapStatus", "OrchardNoticeError", "OrchardStationStopped",
        "MarvellFirmwareBands", "OrchardNativePort", "pcidebug", "acpi-path", "vendor-id", "device-id",
        "subsystem-vendor-id", "subsystem-id", "IOPCIExpressLinkStatus", "orchard,native-wifi-trial",
        "orchard,native-wifi-ready", "orchard,station-start", "orchard,normal-station",
        "OrchardNativeRevision", "OrchardNativeState", "OrchardClassMismatch"
    ]

    static func old(_ kind: String, _ name: String, _ depth: String = "1") throws -> [Node] {
        let process = Process(), stream = Pipe()
        process.executableURL = URL(fileURLWithPath: "/usr/sbin/ioreg")
        process.arguments = ["-a", "-l", "-r", "-p", "IOService", kind, name, "-d", depth]
        process.standardOutput = stream
        try process.run()
        let data = stream.fileHandleForReading.readDataToEndOfFile()
        process.waitUntilExit()
        guard process.terminationReason == .exit, process.terminationStatus == 0 else { throw Failure.query }
        if data.isEmpty { return [] }
        guard let rows = try PropertyListSerialization.propertyList(from: data, format: nil) as? [Node]
            else { throw Failure.query }
        return rows
    }

    static func comparison(_ rows: [Node]) throws -> NSDictionary {
        var result: [UInt64: Node] = [:]
        for row in rows {
            guard let id = row["IORegistryEntryID"] as? UInt64, id != 0, result[id] == nil
                else { throw Failure.mismatch }
            var filtered = row.filter { keys.contains($0.key) }
            if let children = row["IORegistryEntryChildren"] as? [Node], !children.isEmpty {
                filtered["IORegistryEntryChildren"] = try comparison(children)
            }
            result[id] = filtered
        }
        return result as NSDictionary
    }

    static func invalidation() throws {
        for success in 1...4 {
            var attempts = 0
            do {
                try StationOwner.capture { attempts += 1; return attempts == success }
                guard success <= 3, attempts == success else { throw Failure.mismatch }
            } catch StationOwner.Failure.changed {
                guard success == 4, attempts == 3 else { throw Failure.mismatch }
            }
        }
        for fail in 1...3 {
            var attempts = 0
            do {
                try StationOwner.capture {
                    attempts += 1
                    if attempts == fail { throw StationOwner.Failure.changed }
                    return false
                }
                throw Failure.mismatch
            } catch StationOwner.Failure.changed {
                guard attempts == fail else { throw Failure.mismatch }
            }
        }
    }

    static func main() {
        do {
            try invalidation()
            if CommandLine.arguments.dropFirst().elementsEqual(["--policy"]) {
                print("Stale traversal limit and no retry after observation passed.")
                return
            }
            guard CommandLine.arguments.count == 1 else { throw Failure.query }
            let clock = ProcessInfo.processInfo
            for _ in 0..<3 {
                let start = clock.systemUptime
                let first = try StationOwner()
                let middle = clock.systemUptime
                let oldRows = try [old("-k", StationOwner.key, "2"), old("-c", StationOwner.gate),
                                   old("-c", StationOwner.controller)]
                let last = clock.systemUptime
                let second = try StationOwner()
                let end = clock.systemUptime
                guard oldRows[0].count == 1, oldRows[1].count == 1 else { throw Failure.mismatch }
                let fresh = [[first.pci, first.gates, first.controllers],
                             [second.pci, second.gates, second.controllers]]
                for i in oldRows.indices {
                    let expected = try comparison(oldRows[i])
                    for view in fresh where try comparison(view[i]) != expected {
                        print("Different or unstable station view", i)
                        throw Failure.mismatch
                    }
                }
                print("PCI, children and global owners matched. ms: direct / ioreg / direct:",
                      Int((middle-start)*1000), Int((last-middle)*1000), Int((end-last)*1000))
            }
        } catch {
            print("Owner comparison unavailable. No changes.")
            exit(77)
        }
    }
}
