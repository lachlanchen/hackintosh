import Foundation
import IOKit.kext
import os.log

// Run once from launchd. Never request firmware, change power preferences,
// disconnect a device, or target a second daemon launch.
#if !HOST_BLUETOOTH_TEST
@main
#endif
enum BootBluetooth {
    typealias Row = HostBluetooth.Row
    static let path = "/Library/Application Support/SurfaceOrchard/boot-bluetooth"
    static let directory = "/private/etc/bluetool"
    static let flag = "SkipBluetoothAutomaticFirmwareUpdate"
    enum Stop: Error { case platform, identity, read, service, files, changed }
    // Only the reviewed HS06 host transport profiles, never the legacy fixup.
    static let hostStations: Set<String> = [
        "22196e31dbc73180971326d09cc366e6",
        "37be3e25816b3808af92a9ea56bd05a1",
        "f2fead520cf13ee3acccc95f1fd9e47f",
        "a1f1e18829343288b62e89ceb6d3889a",
        "d4bfc7d263c731398c5109fad4492688"
    ]

    static func text(_ key: String) -> String? {
        var bytes = [CChar](repeating: 0, count: 4096)
        var size = bytes.count
        guard sysctlbyname(key, &bytes, &size, nil, 0) == 0, size > 0, bytes[size-1] == 0 else { return nil }
        return String(cString: bytes)
    }

    static func platform() -> Bool {
        var safe: Int32 = 1
        var size = MemoryLayout.size(ofValue: safe)
        let radio = "brainworks.driver.MarvellW8897"
        let fixup = "as.acidanthera.BlueToolFixup"
        let lilu = "as.vit9696.Lilu"
        guard text("kern.osversion") == "24G720", text("hw.model") == "MacBookPro16,3",
              text("kern.bootargs")?.split(separator: " ").filter({ $0.hasPrefix("bt-transport") })
                == ["bt-transport-override=0"],
              sysctlbyname("kern.safeboot", &safe, &size, nil, 0) == 0, safe == 0,
              let info = KextManagerCopyLoadedKextInfo([radio, fixup, lilu] as CFArray,
                ["OSBundleUUID"] as CFArray)?.takeRetainedValue() as? [String: Row],
              info[fixup] == nil, info[lilu]?["OSBundleUUID"] is Data,
              let id = info[radio]?["OSBundleUUID"] as? Data else { return false }
        let station = id.map { String(format: "%02x", $0) }.joined()
        return hostStations.contains(station)
    }

    static func duringBoot() -> Bool {
        var wake = timeval()
        var size = MemoryLayout.size(ofValue: wake)
        return ProcessInfo.processInfo.systemUptime < 175 &&
            sysctlbyname("kern.waketime", &wake, &size, nil, 0) == 0 &&
            size == MemoryLayout<timeval>.size && wake.tv_sec == 0 && wake.tv_usec == 0
    }

    static func read(_ path: String, _ args: [String]) throws -> Data {
        let task = Process(), pipe = Pipe()
        task.executableURL = URL(fileURLWithPath: path)
        task.arguments = args
        task.environment = ["PATH":"/usr/bin:/bin:/usr/sbin:/sbin", "LANG":"C"]
        task.standardInput = FileHandle.nullDevice
        task.standardError = FileHandle.nullDevice
        task.standardOutput = pipe
        try task.run()
        let bytes = pipe.fileHandleForReading.readDataToEndOfFile()
        task.waitUntilExit()
        guard task.terminationReason == .exit, task.terminationStatus == 0 else { throw Stop.read }
        return bytes
    }

    static func views() throws -> HostBluetooth.Pair? {
        func rows(_ name: String, _ depth: String) throws -> [Row] {
            let raw = try read("/usr/sbin/ioreg", ["-a","-l","-r","-p","IOService","-c",name,"-d",depth])
            guard let nodes = try PropertyListSerialization.propertyList(from: raw, format: nil)
                as? [Row] else { throw Stop.read }
            return nodes
        }
        return try HostBluetooth.identity(ports: rows("AppleUSBHostPort", "3"), legacy: rows("IOUSBDevice", "1"))
    }

    static func failedInstance() throws -> pid_t? {
        func job(_ name: String) throws -> String {
            let data = try read("/bin/launchctl", ["print", "system/com.apple." + name])
            guard let text = String(data: data, encoding: .utf8) else { throw Stop.read }
            return text
        }
        return try HostBluetooth.firstFailure(daemon: job("bluetoothd"), tool: job("BlueTool"))
    }

    static func verifyApple() throws {
        for program in ["bluetoothd", "BlueTool"] {
            _ = try read("/usr/bin/codesign", ["--verify", "--strict", "--all-architectures",
                                               "-R=anchor apple", "/usr/sbin/" + program])
        }
    }

    static func off() throws -> Bool {
        let data = try read("/usr/sbin/system_profiler", ["-json", "-detailLevel", "mini", "SPBluetoothDataType"])
        return HostBluetooth.off(data)
    }

    static func report(_ message: String) {
        os_log("Orchard Bluetooth: %{public}@ at %.1f s", type: .default,
               message, ProcessInfo.processInfo.systemUptime)
    }

    // No blocking subprocess inside the marker lifetime. The directory and
    // file must both be new. Never unlink a replacement or an owner's setting.
    static func temporaryFlag(in folder: String, body: () throws -> Void) throws {
        guard mkdir(folder, 0o755) == 0 else { throw Stop.files }
        let fd = open(folder, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC)
        var dir = stat()
        guard fd >= 0 else { throw Stop.files }
        defer { close(fd) }
        guard fstat(fd, &dir) == 0, dir.st_uid == geteuid(), dir.st_mode & 0o022 == 0 else { throw Stop.files }
        defer {
            var now = stat()
            if lstat(folder, &now) == 0, dir.st_dev == now.st_dev, dir.st_ino == now.st_ino {
                if rmdir(folder) != 0 { report("check temporary directory") }
            }
        }
        let file = openat(fd, flag, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0o644)
        guard file >= 0 else { throw Stop.files }
        defer { close(file) }
        var original = stat()
        guard fstat(file, &original) == 0 else { throw Stop.files }
        defer {
            var now = stat()
            if fstatat(fd, flag, &now, AT_SYMLINK_NOFOLLOW) != 0 || now.st_dev != original.st_dev ||
                now.st_ino != original.st_ino || now.st_size != 0 || now.st_nlink != 1 ||
                now.st_uid != geteuid() || unlinkat(fd, flag, 0) != 0 {
                report("check temporary marker")
            }
        }
        try body()
    }

    static func confirm(_ pair: HostBluetooth.Pair, pid: pid_t, status: () throws -> Bool,
                        service: () throws -> pid_t?, device: () throws -> HostBluetooth.Pair?,
                        wait: () -> Void, valid: () -> Bool) throws {
        guard pid > 1, try status(), try service() == pid, try device() == pair else { throw Stop.service }
        wait()
        guard try status(), try device() == pair, try service() == pid, valid() else { throw Stop.changed }
    }

    static func recover(_ pair: HostBluetooth.Pair, pid: pid_t) throws {
        try verifyApple()
        try confirm(pair, pid: pid, status: off, service: failedInstance, device: views,
                    wait: { Thread.sleep(forTimeInterval: 1) }, valid: { platform() && duringBoot() })
        // The first BlueTool exited before opening HCI. Let launchd replace
        // just that first, powered-off instance after both interfaces exist.
        var ignore = sigaction()
        ignore.__sigaction_u.__sa_handler = SIG_IGN
        guard sigaction(SIGTERM, &ignore, nil) == 0 else { throw Stop.changed }
        alarm(0)
        try temporaryFlag(in: directory) {
            var name = [CChar](repeating: 0, count: 256)
            guard proc_name(pid, &name, UInt32(name.count)) > 0, String(cString: name) == "bluetoothd",
                  duringBoot(), kill(pid, SIGTERM) == 0 else { throw Stop.changed }
            report("released unpowered first service")
            Thread.sleep(forTimeInterval: 15)
        }
        report("startup window closed")
    }

    static func main() {
        let inspect = CommandLine.arguments.dropFirst() == ["--inspect"]
        guard inspect || (CommandLine.arguments == [path] && getuid() == 0 && geteuid() == 0 &&
                          getppid() == 1 && duringBoot()) else { exit(77) }
        alarm(185)
        do {
            if inspect {
                guard platform() else { throw Stop.platform }
                try verifyApple()
                guard try views() != nil else { throw Stop.identity }
                let failure = try failedInstance() != nil
                print("Verified Host USB pair and Apple files. First failed service:", failure,
                      "USB power off:", try off(), "No service or file change.")
                return
            }
            guard platform() else { return }
            report("waiting for first Bluetooth startup")
            // This Mac normally starts BlueTool around 17 s after power-on.
            // Do not race its initial 31 s boot script or poll a healthy stack.
            let delay = 52 - ProcessInfo.processInfo.systemUptime
            if delay > 0 { Thread.sleep(forTimeInterval: delay) }
            for _ in 0..<16 {
                if !duringBoot() { return }
                if let pid = try failedInstance(), let pair = try views() {
                    try recover(pair, pid: pid)
                    return
                }
                Thread.sleep(forTimeInterval: 3)
            }
            report("no matching first failure")
        } catch {
            if inspect { print("Host check failed:", error) }
            else { report("startup checks stopped; no retry") }
            exit(77)
        }
    }
}
