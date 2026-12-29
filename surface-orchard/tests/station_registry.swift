import Foundation

// Read-only comparison against the installed helper's ioreg queries.
// No station, boot helper or firmware action is linked into this executable.
@main enum RegistryComparison {
    typealias Node = StationRegistry.Node
    enum Failure: Error { case query, mismatch }
    static let keys = ["CFBundleIdentifier", "FrontCaptureStatus", "RearCaptureStatus", "FrontField",
                       "FrontSceneABI", "RearSceneABI", "InfraredIDStatus", "idVendor", "idProduct",
                       "IOClass", "Transport", "VendorID", "ProductID", "OrchardTypingGuard", "QuietTimeAfterTyping"]

    static func old(_ kind: String, key: Bool = false) throws -> [Node] {
        let child = Process(), stream = Pipe()
        child.executableURL = URL(fileURLWithPath: "/usr/sbin/ioreg")
        child.arguments = ["-a", "-l", "-r", "-p", "IOService", key ? "-k" : "-c", kind, "-d", "1"]
        child.standardOutput = stream
        try child.run()
        let data = stream.fileHandleForReading.readDataToEndOfFile()
        child.waitUntilExit()
        guard child.terminationReason == .exit, child.terminationStatus == 0 else { throw Failure.query }
        if data.isEmpty { return [] }
        guard let rows = try PropertyListSerialization.propertyList(from: data, format: nil) as? [Node]
            else { throw Failure.query }
        return rows
    }

    static func comparison(_ rows: [Node]) throws -> [UInt64: NSDictionary] {
        var result = [UInt64: NSDictionary]()
        for row in rows {
            guard let id = row["IORegistryEntryID"] as? UInt64, id != 0, result[id] == nil
                else { throw Failure.mismatch }
            result[id] = row.filter { keys.contains($0.key) } as NSDictionary
        }
        return result
    }

    static func main() {
        do {
            let clock = ProcessInfo.processInfo
            for _ in 0..<3 {
                let begin = clock.systemUptime
                let first = try StationRegistry()
                let middle = clock.systemUptime
                let baseline = try StationRegistry.kinds.map { try old($0) }
#if ORCHARD_DIRECT
                let lab = try !old("orchard,lab-trial", key: true).isEmpty
                let normal = try !old("orchard,normal-station", key: true).isEmpty
#endif
                let last = clock.systemUptime
                let second = try StationRegistry()
                let end = clock.systemUptime
#if ORCHARD_DIRECT
                guard first.lab == lab, first.normal == normal, second.lab == lab, second.normal == normal
                    else { throw Failure.mismatch }
#endif
                for (kind, rows) in zip(StationRegistry.kinds, baseline) {
                    let expected = try comparison(rows)
                    guard try comparison(first[kind]) == expected, try comparison(second[kind]) == expected
                        else { print("Unstable or different registry class:", kind); exit(77) }
                }
                print("Six classes matched. ms: direct / ioreg / direct:",
                      Int((middle-begin)*1000), Int((last-middle)*1000), Int((end-last)*1000))
            }
        } catch StationRegistry.Failure.changed {
            print("Registry topology changed. Discarding the sample.")
            exit(77)
        } catch StationRegistry.Failure.registry {
            print("Registry iterator or properties unavailable.")
            exit(77)
        } catch {
            print("Registry comparison unavailable; no approval or startup changes.")
            exit(77)
        }
    }
}
