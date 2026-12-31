import Foundation

@main
enum HostTest {
    typealias Row = HostBluetooth.Row
    static let pair = HostBluetooth.Pair(host: 41, legacy: 73)
    static func startupWindow() {
        let host = "bt-transport-override=0"
        for args: String? in [nil, "", "dart=0", "bt-transport-override=1", host+" "+host,
                              "other"+host, host+" bt-transport=0", host+"0"] {
            precondition(!HostBluetooth.startupWindow(args, now: { fatalError() },
                awake: { fatalError() }, pause: { _ in fatalError() }))
        }
        for start in [0.0, 13.25, 51.999, 52, 67, 174.9] {
            var ticks = start, waits = 0
            precondition(HostBluetooth.startupWindow("dart=0 " + host, now: { ticks },
                awake: { true }, pause: { delay in
                    precondition(delay == 52 - start && delay > 0)
                    ticks += delay
                    waits += 1
                }))
            precondition(ticks == max(52, start) && waits == (start < 52 ? 1 : 0))
        }
        for (start, end) in [(20.0, 51.9), (55, 54), (50, 175), (175, 175),
                             (-1, 52), (Double.nan, 52), (50, Double.infinity)] {
            var observed = false
            precondition(!HostBluetooth.startupWindow(host, now: {
                defer { observed = true }
                return observed ? end : start
            }, awake: { true }, pause: { _ in }))
        }
        var awake = true
        precondition(!HostBluetooth.startupWindow(host, now: { awake ? 15 : 52 },
            awake: { awake }, pause: { _ in awake = false }))
    }

    static func registry() {
        let product = "Bluetooth and Wireless LAN Composite Device"
        let common: Row = [
            "OrchardInternalHCI":"hs06-host-v1", "OrchardPhysicalVendor":0x1286, "Built-In":true,
            "USB Product Name":product, "kUSBProductString":product, "USB Vendor Name":"Marvell",
            "idVendor":0x0a12, "idProduct":0x204c, "locationID":0x14300000, "bcdDevice":0x3201,
            "kUSBCurrentConfiguration":1, "bDeviceClass":224, "bDeviceSubClass":1, "bDeviceProtocol":1
        ]
        let child: Row = ["IOObjectClass":"IOUSBHostInterface", "bConfigurationValue":1,
                          "bInterfaceClass":224, "bInterfaceSubClass":1, "bInterfaceProtocol":1]
        let legacy = common.merging(["IORegistryEntryID":73, "AppleUSBAlternateServiceRegistryID":41,
                                     "IOObjectClass":"AppleUSBDevice"]) { _, new in new }
        let host = common.merging(["IORegistryEntryID":41, "IOServiceLegacyMatchingRegistryID":73,
                                   "IOObjectClass":"IOUSBHostDevice", "IORegistryEntryChildren":
                                    [0,1].map { child.merging(["bInterfaceNumber":$0]) { _, n in n } }]) { _, n in n }
        func port(_ node: Row) -> Row {
            ["UsbConnector":255, "locationID":0x14300000, "IORegistryEntryName":"HS06",
             "IOObjectClass":"AppleUSB20XHCIPort", "IORegistryEntryChildren":[node]]
        }
        let ports = [port(host)]
        precondition(HostBluetooth.identity(ports: ports, legacy: [legacy]) == pair)
        precondition(HostBluetooth.identity(ports: ports + ports, legacy: [legacy]) == nil)
        precondition(HostBluetooth.identity(ports: ports, legacy: [legacy, ["bDeviceClass":224]]) == nil)
        for key in host.keys {
            var changed = host
            changed[key] = nil
            precondition(HostBluetooth.identity(ports: [port(changed)], legacy: [legacy]) == nil)
        }
        for key in legacy.keys {
            var changed = legacy
            changed[key] = nil
            precondition(HostBluetooth.identity(ports: ports, legacy: [changed]) == nil)
        }
        for (key, value) in ["idVendor":0x1286, "OrchardPhysicalVendor":0x0a12, "Built-In":1,
                             "bDeviceProtocol":true, "AppleUSBAlternateServiceRegistryID":73] as Row {
            var changed = legacy
            changed[key] = value
            precondition(HostBluetooth.identity(ports: ports, legacy: [changed]) == nil)
        }
    }

    static func service() {
        func job(_ name: String, _ extra: String) -> String {
            "system/com.apple.\(name) = {\n\tstate = " + extra +
            "\n\tprogram = /usr/sbin/\(name)\n\tpath = /System/Library/LaunchDaemons/com.apple.\(name).plist" +
            "\n\truns = 1\n\t\truns = 2\n}\n"
        }
        let d = job("bluetoothd", "running\n\tpid = 195\n\tlast exit code = (never exited)")
        let t = job("BlueTool", "not running\n\tlast exit code = 1")
        precondition(HostBluetooth.firstFailure(daemon: d, tool: t) == 195)
        for change in [("not running","running"), ("exit code = 1","exit code = 0"),
                       ("runs = 1","runs = 2"), ("runs = 1","runs = 1\n\tpid = 10"),
                       ("runs = 1","runs = 1\n\truns = 1"), ("/usr/sbin","/other")] {
            precondition(HostBluetooth.firstFailure(daemon: d,
                tool: t.replacingOccurrences(of: change.0, with: change.1)) == nil)
        }
        for change in [("195","1"), ("195","-1"), ("195","0195"), ("195","junk"),
                       ("(never exited)","0"), ("runs = 1","runs = 2"), ("running","waiting")] {
            precondition(HostBluetooth.firstFailure(
                daemon: d.replacingOccurrences(of: change.0, with: change.1), tool: t) == nil)
        }
        let off = #"{"SPBluetoothDataType":[{"controller_properties":{"controller_transport":"USB","controller_state":"attrib_off"}}]}"#
        precondition(HostBluetooth.off(Data(off.utf8)))
        for bad in [off.replacingOccurrences(of: "USB", with: "PCIe"),
                    off.replacingOccurrences(of: "_off", with: "_on"), "{}", "bad"] {
            precondition(!HostBluetooth.off(Data(bad.utf8)))
        }
    }

    static func recheck() {
        for bad in 0...7 {
            var second = false
            do {
                try BootBluetooth.confirm(pair, pid: 195, status: { bad != (second ? 4 : 1) },
                    service: { bad == (second ? 5 : 2) ? 201 : 195 },
                    device: { bad == (second ? 6 : 3) ? nil : pair },
                    wait: { second = true }, valid: { bad != 7 })
                precondition(bad == 0 && second)
            } catch { precondition(bad != 0) }
        }
    }

    static func marker() throws {
        let fm = FileManager.default
        let url = fm.temporaryDirectory.appendingPathComponent(UUID().uuidString)
        let file = url.appendingPathComponent(BootBluetooth.flag)
        for fail in [false, true] {
            do {
                try BootBluetooth.temporaryFlag(in: url.path) {
                    precondition(fm.fileExists(atPath: file.path))
                    if fail { throw BootBluetooth.Stop.changed }
                }
            } catch BootBluetooth.Stop.changed { precondition(fail) }
            precondition(!fm.fileExists(atPath: url.path))
        }
        try fm.createDirectory(at: url, withIntermediateDirectories: false)
        defer { try? fm.removeItem(at: url) }
        try Data([7]).write(to: file)
        do {
            try BootBluetooth.temporaryFlag(in: url.path) { preconditionFailure() }
            preconditionFailure()
        } catch BootBluetooth.Stop.files {}
        let original = try Data(contentsOf: file)
        precondition(original == Data([7]))
    }

    static func main() throws {
        for id in StationCatalog.independent {
            let key = id.filter { $0 != "-" }.lowercased()
            precondition(BootBluetooth.hostStations.contains(key) == !StationCatalog.earlier.contains(id))
        }
        precondition(!BootBluetooth.hostStations.contains(String(repeating: "0", count: 32)))
        precondition(getuid() != 0)
        startupWindow()
        registry()
        service()
        recheck()
        try marker()
        print("USB pair, first failure, power, ownership and temporary marker tests passed.")
    }
}
