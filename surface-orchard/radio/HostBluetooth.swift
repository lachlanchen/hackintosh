import Foundation
import IOKit.kext
import os.log

// Match both USB registry views, not a generic CSR dongle or just the name.
enum HostBluetooth {
    // launchd can run before the Marvell kext is visible. The first BlueTool
    // script normally runs from uptime 17 to 48 s. Use this existing quiet
    // interval before querying loaded kexts; never wait across a sleep.
    static func startupWindow(_ arguments: String?, now: () -> TimeInterval, awake: () -> Bool,
                              pause: (TimeInterval) -> Void) -> Bool {
        guard arguments?.split(separator: " ").filter({ $0.hasPrefix("bt-transport") })
                == ["bt-transport-override=0"], awake() else { return false }
        let start = now()
        guard start.isFinite, start >= 0, start < 175 else { return false }
        if start < 52 { pause(52 - start) }
        let end = now()
        return end >= max(52, start) && end < 175 && awake()
    }

    typealias Row = [String: Any]
    struct Pair: Equatable {
        let host, legacy: UInt64
    }

    private static func number(_ n: Any?) -> UInt64? {
        guard let n = n as? NSNumber, CFGetTypeID(n) != CFBooleanGetTypeID(),
              n.int64Value >= 0, NSNumber(value: n.uint64Value) == n else { return nil }
        return n.uint64Value
    }

    static func identity(ports: [Row], legacy: [Row]) -> Pair? {
        func target(_ node: Row) -> Bool {
            let name = "Bluetooth and Wireless LAN Composite Device"
            guard let builtin = node["Built-In"] as? NSNumber,
                  CFGetTypeID(builtin) == CFBooleanGetTypeID(), builtin.boolValue,
                  node["OrchardInternalHCI"] as? String == "hs06-host-v1",
                  node["USB Product Name"] as? String == name, node["kUSBProductString"] as? String == name,
                  node["USB Vendor Name"] as? String == "Marvell" else { return false }
            let expected: [String: UInt64] = [
                "idVendor": 0x0a12, "OrchardPhysicalVendor": 0x1286, "idProduct": 0x204c,
                "locationID": 0x14300000, "bcdDevice": 0x3201, "kUSBCurrentConfiguration": 1,
                "bDeviceClass": 224, "bDeviceSubClass": 1, "bDeviceProtocol": 1
            ]
            return expected.allSatisfy { number(node[$0.key]) == $0.value }
        }
        let internalPorts = ports.filter { $0["IORegistryEntryName"] as? String == "HS06" }
        let wireless = legacy.filter { number($0["bDeviceClass"]) == 224 || $0["OrchardInternalHCI"] != nil }
        guard internalPorts.count == 1, let port = internalPorts.first,
              port["IOObjectClass"] as? String == "AppleUSB20XHCIPort",
              number(port["UsbConnector"]) == 255, number(port["locationID"]) == 0x14300000,
              let devices = port["IORegistryEntryChildren"] as? [Row], devices.count == 1,
              let host = devices.first, host["IOObjectClass"] as? String == "IOUSBHostDevice", target(host),
              wireless.count == 1, let alias = wireless.first,
              alias["IOObjectClass"] as? String == "AppleUSBDevice", target(alias),
              let a = number(host["IORegistryEntryID"]), let b = number(alias["IORegistryEntryID"]),
              a > 0, b > 0, a != b, number(host["IOServiceLegacyMatchingRegistryID"]) == b,
              number(alias["AppleUSBAlternateServiceRegistryID"]) == a,
              let children = host["IORegistryEntryChildren"] as? [Row] else { return nil }
        let interfaces = children.filter { $0["IOObjectClass"] as? String == "IOUSBHostInterface" }
        guard interfaces.count == 2, interfaces.allSatisfy({
            number($0["bConfigurationValue"]) == 1 && number($0["bInterfaceClass"]) == 224 &&
                number($0["bInterfaceSubClass"]) == 1 && number($0["bInterfaceProtocol"]) == 1
        }), interfaces.compactMap({ number($0["bInterfaceNumber"]) }).sorted() == [0, 1] else { return nil }
        return Pair(host: a, legacy: b)
    }

    // launchctl reports nested jobs too. Only trust the unique top-level
    // fields from the two original system jobs on the recorded Darwin build.
    static func firstFailure(daemon: String, tool: String) -> pid_t? {
        func fields(_ input: String, _ name: String) -> [String: String]? {
            let lines = input.split(separator: "\n")
            guard lines.first == "system/com.apple.\(name) = {", lines.last == "}" else { return nil }
            var values = [String: String]()
            for line in lines.dropFirst() where line.hasPrefix("\t") && !line.hasPrefix("\t\t") {
                guard let sep = line.range(of: " = ") else { continue }
                let key = String(line[line.index(after: line.startIndex)..<sep.lowerBound])
                guard values.updateValue(String(line[sep.upperBound...]), forKey: key) == nil else { return nil }
            }
            guard values["path"] == "/System/Library/LaunchDaemons/com.apple.\(name).plist",
                  values["program"] == "/usr/sbin/\(name)", values["runs"] == "1",
                  values["last terminating signal"] == nil else { return nil }
            return values
        }
        guard let d = fields(daemon, "bluetoothd"), let t = fields(tool, "BlueTool"),
              d["state"] == "running", d["last exit code"] == "(never exited)",
              t["state"] == "not running", t["pid"] == nil, t["last exit code"] == "1",
              let text = d["pid"], let pid = pid_t(text), String(pid) == text, pid > 1 else { return nil }
        return pid
    }

    static func off(_ data: Data) -> Bool {
        guard let obj = try? JSONSerialization.jsonObject(with: data) as? Row,
              let rows = obj["SPBluetoothDataType"] as? [Row], rows.count == 1,
              let controller = rows.first?["controller_properties"] as? Row else { return false }
        return controller["controller_transport"] as? String == "USB" &&
               controller["controller_state"] as? String == "attrib_off"
    }
}
