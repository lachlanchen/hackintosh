import Foundation
import IOKit

struct Link {
    struct Port: Equatable {
        let driver: RadioBuild
        let name: String
        let entry: UInt64
    }
    var present = false
    var active = false
    var channel = 0
    var interface = ""
    var entry: UInt64 = 0
    var native = false
    var boardReadFailed = false
    var stationRejected = false
    var firstScanPending = false
    static func failedBoardRead() -> Bool {
        let service = IOServiceGetMatchingService(kIOMainPortDefault, IOServiceMatching("OrchardGP106Qualification"))
        guard service != IO_OBJECT_NULL else { return false }
        defer { IOObjectRelease(service) }
        let state = IORegistryEntryCreateCFProperty(service, "OrchardBoardState" as CFString,
                                                   kCFAllocatorDefault, 0)?.takeRetainedValue()
        return state as? String == "read-not-confirmed"
    }
    func port(_ driver: RadioBuild) -> Port? {
        driver.ready(self) ? Port(driver: driver, name: interface, entry: entry) : nil
    }
    var validPort: Bool {
        let bytes = interface.utf8
        return present && entry != 0 && (3...15).contains(bytes.count) && bytes.starts(with: "en".utf8) &&
            bytes.dropFirst(2).allSatisfy { (48...57).contains($0) }
    }

    static func read() -> Link {
        var result = Link()
        var controllers: io_iterator_t = 0
        guard IOServiceGetMatchingServices(kIOMainPortDefault, IOServiceMatching("MarvellW8897Controller"),
                                           &controllers) == KERN_SUCCESS, controllers != IO_OBJECT_NULL else { return result }
        defer { IOObjectRelease(controllers) }
        let dev = IOIteratorNext(controllers)
        guard dev != IO_OBJECT_NULL else { return result }
        defer { IOObjectRelease(dev) }
        let extra = IOIteratorNext(controllers)
        if extra != IO_OBJECT_NULL { IOObjectRelease(extra); return result }
        guard IOIteratorIsValid(controllers) != 0 else { return result }
        func property(_ object: io_registry_entry_t, _ key: String) -> Any? {
            IORegistryEntryCreateCFProperty(object, key as CFString, kCFAllocatorDefault, 0)?.takeRetainedValue()
        }
        func number(_ key: String) -> Int {
            (property(dev, key) as? NSNumber)?.intValue ?? 0
        }
        result.present = true
        if number("OrchardStationRoleResult") == 3 {
            result.stationRejected = true
            return result
        }
        guard (1...0xffff).contains(number("MarvellFirmwareBands")) else { return result }
        let status = number("IOLinkStatus")
        var stations = [String]()
        var stationReady = false
        var iterator: io_iterator_t = 0
        if IORegistryEntryGetChildIterator(dev, kIOServicePlane, &iterator) == KERN_SUCCESS {
            defer { IOObjectRelease(iterator) }
            var count = 0
            while case let child = IOIteratorNext(iterator), child != 0 {
                defer { IOObjectRelease(child) }
                if IOObjectConformsTo(child, "OrchardInfra") != 0 {
                    stations.append(property(child, "IOInterfaceName") as? String ?? "")
                } else if IOObjectConformsTo(child, "OrchardPeerPort") != 0 {
                    // The separate BSD peer must never become the Wi-Fi power target.
                    continue
                } else if IOObjectConformsTo(child, "IONetworkInterface") != 0 {
                    count += 1
                    let kind = property(child, "IOInterfaceType") as? NSNumber
                    guard IOObjectConformsTo(child, "IOEthernetInterface") != 0, kind?.intValue == 6,
                          IORegistryEntryGetRegistryEntryID(child, &result.entry) == KERN_SUCCESS else {
                        return Link(present: true)
                    }
                    result.interface = property(child, "BSD Name") as? String ?? ""
                    result.native = IOObjectConformsTo(child, "OrchardPort") != 0
                    stationReady = property(child, "OrchardStationReady") as? Bool == true
                }
            }
            if count != 1 || IOIteratorIsValid(iterator) == 0 { return Link(present: true) }
        }
        // The data port is an IOEthernetInterface subclass even when Apple
        // owns Wi-Fi. Never offer Orchard joins on that station.
        if result.native || !stations.isEmpty || property(dev, "OrchardNativeController") != nil ||
            property(dev, "OrchardNativePort") != nil {
            guard result.native, stationReady, stations == [result.interface],
                  property(dev, "OrchardNativeController") as? Bool == true,
                  property(dev, "OrchardNativePort") as? Bool == true,
                  property(dev, "OrchardNoticeError") == nil, property(dev, "OrchardStationStopped") == nil,
                  status & 1 == 1 else { return Link(present: true) }
        }
        result.active = status & 2 != 0
        result.firstScanPending = result.native && !result.active &&
            property(dev, "OrchardBootPolicy") as? String == "independent-ac-v1" &&
            property(dev, "IOPCIUseDeviceMapper") as? Bool == true &&
            number("OrchardStationRoleResult") == 1 && property(dev, "OrchardScanTotals") == nil
        result.channel = number("MarvellAssociatedChannel")
        return result
    }
}
