import CryptoKit
import Foundation
import IOKit.kext
import IOKit.ps
import SystemConfiguration

// Runs only from the existing one-shot job on an explicitly marked USB boot.
@main enum NativeBoot {
    typealias Node = StationBoot.Node
    static let root = "/Library/Application Support/SurfaceOrchard/Radio/"
    static let attach = "attach-station-v12"
    static let client = "marvell_fwupload"
    static let image = "pcie8897_uapsta.bin"
    static let pins = [
        attach: "9fd2f5ff58eef6bb00a4248cf81f525ea45fec0fa63e47b7ae8a70a9ec5861d2",
        client: "3db123a9f6a8d32aa0554b0e7846821c58a491a227db2368fe0b4f12e70fa043",
        image: "cf4f51f41bd7ef4d7fe65fb76b8a2a0897bc70a0742bc4aea13d93b03fffd03a"
    ]
    enum Stop: Error { case query, files, platform, environment, device, consumed }

    static func execute(_ path: String, _ args: [String]) throws -> Data {
        let p = Process(), stream = Pipe()
        p.executableURL = URL(fileURLWithPath: path)
        p.environment = ["PATH": "/usr/bin:/bin:/usr/sbin:/sbin", "LANG": "C"]
        p.arguments = args
        p.standardOutput = stream
        p.standardInput = FileHandle.nullDevice
        p.standardError = FileHandle.nullDevice
        try p.run()
        let data = stream.fileHandleForReading.readDataToEndOfFile()
        p.waitUntilExit()
        guard p.terminationReason == .exit, p.terminationStatus == 0 else { throw Stop.query }
        return data
    }

    static func nodes(_ kind: String, _ name: String, _ depth: Int = 1) throws -> [Node] {
        let bytes = try execute("/usr/sbin/ioreg", ["-a", "-l", "-r", "-p", "IOService",
                                                    kind, name, "-d", String(depth)])
        if bytes.isEmpty { return [] }
        guard let result = try PropertyListSerialization.propertyList(from: bytes, format: nil) as? [Node]
            else { throw Stop.query }
        return result
    }

    static func sys(_ key: String) -> String? {
        var value = [CChar](repeating: 0, count: 4096)
        var size = value.count
        guard sysctlbyname(key, &value, &size, nil, 0) == 0, size > 0, value[size-1] == 0 else { return nil }
        return String(cString: value)
    }

    static func platform() -> Bool {
        var safe: Int32 = -1, size = MemoryLayout<Int32>.size
        let args = sys("kern.bootargs")?.split(separator: " ") ?? []
        guard sys("kern.osversion") == "24G720", args.filter({ $0.hasPrefix("dart=") }) == ["dart=0"],
              sysctlbyname("kern.safeboot", &safe, &size, nil, 0) == 0, safe == 0,
              let info = KextManagerCopyLoadedKextInfo(Array(StationBoot.builds.keys) as CFArray,
                        ["OSBundleUUID"] as CFArray)?.takeRetainedValue() as? [String: Node]
            else { return false }
        for (name, uuid) in StationBoot.builds {
            guard let id = info[name]?["OSBundleUUID"] as? Data,
                  id.map({ String(format: "%02x", $0) }).joined() == uuid else { return false }
        }
        return true
    }

    static func files() throws {
        for dir in ["/", "/Library", "/Library/Application Support",
                    "/Library/Application Support/SurfaceOrchard", String(root.dropLast())] {
            var s = stat()
            guard lstat(dir, &s) == 0, s.st_mode & S_IFMT == S_IFDIR, s.st_uid == 0,
                  s.st_mode & 0o6022 == 0 else { throw Stop.files }
        }
        for (file, expected) in pins {
            let path = root + file
            var s = stat()
            guard lstat(path, &s) == 0, s.st_mode & S_IFMT == S_IFREG, s.st_uid == 0,
                  s.st_nlink == 1, s.st_mode & 0o6022 == 0, (1...1048576).contains(s.st_size),
                  file == image || access(path, X_OK) == 0 else { throw Stop.files }
            let hash = SHA256.hash(data: try Data(contentsOf: URL(fileURLWithPath: path)))
            guard hash.map({ String(format: "%02x", $0) }).joined() == expected else { throw Stop.files }
        }
    }

    static func desktop() -> Bool {
        var console = stat()
        guard stat("/dev/console", &console) == 0, console.st_uid >= 501,
              let src = IOPSCopyPowerSourcesInfo()?.takeRetainedValue(),
              IOPSGetProvidingPowerSourceType(src)?.takeUnretainedValue() as String? == "AC Power",
              let store = SCDynamicStoreCreate(nil, "OrchardStation" as CFString, nil, nil),
              let ipv4 = SCDynamicStoreCopyValue(store, "State:/Network/Global/IPv4" as CFString) as? Node,
              ipv4["PrimaryInterface"] as? String == "en1",
              let link = SCDynamicStoreCopyValue(store, "State:/Network/Interface/en1/Link" as CFString) as? Node,
              link["Active"] as? Bool == true else { return false }
        return true
    }

    static func environment() throws {
        guard platform(), desktop(), try nodes("-c", "IntelAccelerator").count == 1,
              try nodes("-c", "IOMapper").isEmpty, try nodes("-k", "orchard,lab-trial").isEmpty,
              try nodes("-c", "OrchardFrontVideoClient").isEmpty,
              try StationBoot.cameraIdle(nodes("-c", "OrchardFrontVideo")),
              try StationBoot.media(nodes("-c", "IOUSBHostDevice")) else { throw Stop.environment }
        try files()
    }

    static func inspect(attached: Bool) throws -> StationBoot.Owner {
#if ORCHARD_DIRECT
        let views = try StationOwner()
        guard let owner = StationBoot.owner(pci: views.pci, gates: views.gates, controllers: views.controllers,
                                           attached: attached) else { throw Stop.device }
#else
        guard let owner = try StationBoot.owner(pci: nodes("-k", "orchard,native-wifi-trial", 2),
                          gates: nodes("-c", "OrchardNativeGate"), controllers: nodes("-c", "MarvellW8897Controller"),
                          attached: attached) else { throw Stop.device }
#endif
        return owner
    }

    static func consume() throws {
        guard let id = UUID(uuidString: sys("kern.bootsessionuuid") ?? "") else { throw Stop.consumed }
        let path = "/private/var/run/orchard-station-" + id.uuidString
        let fd = open(path, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0o600)
        guard fd >= 0 else { throw Stop.consumed }
        close(fd)
    }

    static func boot() throws {
        guard getuid() == 0, geteuid() == 0, getppid() == 1, CommandLine.arguments[0] == root+"native-boot",
              platform(), ProcessInfo.processInfo.systemUptime < 900 else { throw Stop.platform }
        try files()
        try StationBoot.start(inspect: inspect, environment: environment, waitForLogin: {
            for _ in 0..<180 {
                if desktop() { break }
                sleep(1)
            }
        }, claim: consume, attach: {
            _ = try execute(root+attach, ["--attach"])
            for _ in 0..<40 {
                if try !nodes("-c", "MarvellW8897Controller").isEmpty { break }
                usleep(250000)
            }
        }, status: {
            String(decoding: try execute(root+client, ["--status"]), as: UTF8.self)
        }, startCore: {
            _ = try execute(root+client, ["--start-core", root+image])
        })
        print("Orchard: single firmware request completed. Check the native station and traffic separately.")
    }

    static func main() {
        do {
            switch Array(CommandLine.arguments.dropFirst()) {
            case ["--check"]:
                print("Build pair:", platform(), "AC and independent login:", desktop())
                print("Pinned files:", (try? files()) != nil)
                try environment()
                _ = try inspect(attached: false)
                print("Preflight matched. No hardware request.")
            case ["--boot"]: try boot()
            default: exit(2)
            }
        } catch is StationBoot.Rejected {
            print("Orchard station owner or core status changed. No retry.")
            exit(77)
        } catch {
            print("Orchard station stopped:", error as? Stop ?? .query, "No retry.")
            exit(77)
        }
    }
}
