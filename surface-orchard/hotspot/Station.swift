import CoreWLAN
import Foundation
import IOKit
import SystemConfiguration

// Only the existing Orchard station is eligible. Never toggle power, touch
// the fallback adapter, change service order or ask a driver to load.
struct Station: Equatable {
    let port: String
    let entry: UInt64
    let index: UInt32

    static func read() -> (station: Station, active: Bool)? {
        var iterator: io_iterator_t = 0
        guard IOServiceGetMatchingServices(kIOMainPortDefault, IOServiceMatching("OrchardPort"),
                                           &iterator) == KERN_SUCCESS else { return nil }
        defer { IOObjectRelease(iterator) }
        let port = IOIteratorNext(iterator)
        guard port != 0 else { return nil }
        defer { IOObjectRelease(port) }
        let extra = IOIteratorNext(iterator)
        if extra != 0 { IOObjectRelease(extra); return nil }
        var controller: io_registry_entry_t = 0
        guard IOIteratorIsValid(iterator) != 0,
              IORegistryEntryGetParentEntry(port, kIOServicePlane, &controller) == KERN_SUCCESS
              else { return nil }
        defer { IOObjectRelease(controller) }
        func value(_ id: io_registry_entry_t, _ key: String) -> Any? {
            IORegistryEntryCreateCFProperty(id, key as CFString, kCFAllocatorDefault, 0)?.takeRetainedValue()
        }
        var entry: UInt64 = 0
        guard IOObjectConformsTo(controller, "MarvellW8897Controller") != 0,
              value(controller, "CFBundleIdentifier") as? String == "brainworks.driver.MarvellW8897",
              value(controller, "OrchardNativeController") as? Bool == true,
              value(controller, "OrchardNativePort") as? Bool == true,
              value(controller, "OrchardStationStopped") == nil,
              value(controller, "OrchardNoticeError") == nil,
              value(port, "OrchardStationReady") as? Bool == true,
              IORegistryEntryGetRegistryEntryID(port, &entry) == KERN_SUCCESS, entry != 0,
              let status = value(controller, "IOLinkStatus") as? UInt32, status & 1 != 0,
              let name = value(port, "BSD Name") as? String,
              name.range(of: "^en[0-9]{1,13}$", options: .regularExpression) != nil else { return nil }
        let index = if_nametoindex(name)
        guard index != 0 else { return nil }
        return (Station(port: name, entry: entry, index: index), status & 2 != 0)
    }

    enum Action { case browse, join }
    func check(_ current: (station: Station, active: Bool)?, for action: Action) throws {
        guard let current, current.station == self else { throw Issue.station }
        if action == .join && current.active { throw Issue.active }
    }

    func interface(for action: Action) throws -> CWInterface {
        try check(Self.read(), for: action)
        let client = CWWiFiClient.shared()
        guard client.interfaceNames() == [port], let wifi = client.interface(withName: port),
              wifi.interfaceName == port, wifi.powerOn(), wifi.serviceActive() else { throw Issue.station }
        try check(Self.read(), for: action)
        return wifi
    }

    func scan(for action: Action) throws -> [CWNetwork] {
        let wifi = try interface(for: action)
        // A typo or the name of a phone that is not here should not become a directed probe.
        let results = try wifi.scanForNetworks(withSSID: nil, includeHidden: false)
        _ = try interface(for: action)
        guard results.isEmpty || results.contains(where: { $0.ssidData?.isEmpty == false })
              else { throw Issue.redacted }
        return Array(results)
    }

    private func match(_ name: Data, for action: Action) throws -> CWNetwork {
        let sites = try scan(for: action).compactMap { site in Choice(site).map { ($0, site) } }
        return sites[try Choice.uniqueMatch(name, in: sites.map { $0.0 })].1
    }

    func backupReady() -> Bool {
        guard port != "en1", let store = SCDynamicStoreCreate(nil, "OrchardHotspot" as CFString, nil, nil),
              let route = SCDynamicStoreCopyValue(store, "State:/Network/Global/IPv4" as CFString)
                as? [String: Any], route["PrimaryInterface"] as? String == "en1",
              let link = SCDynamicStoreCopyValue(store, "State:/Network/Interface/en1/Link" as CFString)
                as? [String: Any], link["Active"] as? Bool == true else { return false }
        return Self.usableIPv4(on: "en1")
    }

    private func connected(_ wifi: CWInterface) throws -> AccessPoint? {
        guard let state = Self.read(), state.station == self, wifi.interfaceName == port,
              wifi.powerOn(), wifi.serviceActive() else { throw Issue.station }
        guard backupReady() else { throw Issue.backup }
        let ssid = wifi.ssidData(), bssid = wifi.bssid()
        if !state.active && ssid == nil && bssid == nil { return nil }
        guard state.active, let name = ssid, let address = bssid else { throw Issue.changed }
        return try AccessPoint(name, address)
    }

    func prepareSwitch(to name: Data) throws -> HotspotSwitch {
        let wifi = try interface(for: .browse)
        guard let origin = try connected(wifi) else { throw Issue.changed }
        guard origin.name != name else { throw Issue.already }
        let site = try match(name, for: .browse)
        guard try connected(wifi) == origin else { throw Issue.changed }
        return try HotspotSwitch(origin, AccessPoint(name, site.bssid), now: ProcessInfo.processInfo.systemUptime)
    }

    func join(_ name: Data, password: String, switching plan: HotspotSwitch? = nil,
              stillRequested: () -> Bool) throws {
        guard Choice.validName(name) else { throw Issue.name }
        guard Choice.validPassword(password) else { throw Issue.password }
        if let plan {
            let wifi = try interface(for: .browse)
            try plan.release(to: name, now: { ProcessInfo.processInfo.systemUptime },
                             current: { try connected(wifi) }, requested: stillRequested,
                             leave: { wifi.disassociate() }, pause: { Thread.sleep(forTimeInterval: 0.25) })
        }
        guard stillRequested() else { throw Issue.cancelled }
        // Never submit a network from a browse scan, even if the old link just dropped.
        let site = try match(name, for: .join)
        if let plan {
            try plan.checkTarget(name, site.bssid)
            guard backupReady() else { throw Issue.backup }
        }
        let wifi = try interface(for: .join)
        guard stillRequested() else { throw Issue.cancelled }
        try wifi.associate(to: site, password: password)
    }

    private static func usableIPv4(on port: String) -> Bool {
        var first: UnsafeMutablePointer<ifaddrs>?
        guard getifaddrs(&first) == 0, let first else { return false }
        defer { freeifaddrs(first) }
        var p: UnsafeMutablePointer<ifaddrs>? = first
        while let current = p {
            let row = current.pointee
            p = row.ifa_next
            guard let addr = row.ifa_addr, addr.pointee.sa_family == AF_INET,
                  addr.pointee.sa_len >= MemoryLayout<sockaddr_in>.size,
                  String(cString: row.ifa_name) == port else { continue }
            let address = addr.withMemoryRebound(to: sockaddr_in.self, capacity: 1) {
                UInt32(bigEndian: $0.pointee.sin_addr.s_addr)
            }
            if Self.usable(address) { return true }
        }
        return false
    }

    static func usable(_ value: UInt32) -> Bool {
        let first = value >> 24
        return first > 0 && first != 127 && first < 224 && value >> 16 != 0xa9fe
    }

    // Association can finish before DHCP. Never infer a link from another adapter.
    func verify(_ name: Data, switching plan: HotspotSwitch?) throws {
        guard let wifi = CWWiFiClient.shared().interface(withName: port) else { throw Issue.station }
        var matched = false
        for sample in 0...12 {
            guard let now = Self.read(), now.station == self, wifi.interfaceName == port else { throw Issue.station }
            if now.active, let connected = wifi.ssidData(), !connected.isEmpty {
                guard connected == name else { throw Issue.changed }
                try plan?.checkTarget(connected, wifi.bssid())
                matched = true
                if Self.usableIPv4(on: port), let final = Self.read(), final.station == self,
                   final.active, wifi.ssidData() == name {
                    try plan?.checkTarget(name, wifi.bssid())
                    return
                }
            } else if matched { throw Issue.changed }
            if sample < 12 { Thread.sleep(forTimeInterval: 1) }
        }
        throw matched ? Issue.ip : Issue.pending
    }
}

struct AccessPoint: Equatable {
    let name: Data
    let address: String

    init(_ name: Data, _ bssid: String?) throws {
        guard Choice.validName(name), let id = bssid?.lowercased(), id.utf8.count == 17,
              id.range(of: "^[0-9a-f][02468ace](:[0-9a-f]{2}){5}$", options: .regularExpression) != nil,
              id != "00:00:00:00:00:00", id != "02:00:00:00:00:00" else { throw Issue.redacted }
        self.name = name
        address = id
    }
}

// A user-confirmed switch may release only the exact link that was
// present during the scan. Never disconnect a newly auto-joined network.
struct HotspotSwitch {
    let origin: AccessPoint
    let target: AccessPoint
    let observed: TimeInterval

    init(_ origin: AccessPoint, _ target: AccessPoint, now: TimeInterval) throws {
        guard origin.name != target.name && origin.address != target.address else { throw Issue.changed }
        self.origin = origin
        self.target = target
        observed = now
    }

    func checkTarget(_ name: Data, _ bssid: String?) throws {
        guard try AccessPoint(name, bssid) == target else { throw Issue.changed }
    }

    func release(to name: Data, now: () -> TimeInterval, current: () throws -> AccessPoint?,
                 requested: () -> Bool, leave: () -> Void, pause: () -> Void) throws {
        guard target.name == name, requested(), try current() == origin else { throw Issue.changed }
        let start = now()
        guard start >= observed, start - observed < 30, requested() else { throw Issue.cancelled }
        leave()
        var down = false, previous = start
        for _ in 0..<16 {
            pause()
            let link = try current()
            let tick = now()
            guard requested(), tick >= previous, tick - start < 5 else { throw Issue.cancelled }
            previous = tick
            if let link {
                guard !down, link == origin else { throw Issue.changed }
            } else if down {
                return
            } else {
                down = true
            }
        }
        throw Issue.changed
    }
}

enum Issue: String, Error {
    case already = "Wi-Fi is already connected to this network."
    case backup = "No active backup connection. Disconnect the current network in the Wi-Fi menu first."
    case cancelled = "Switch cancelled or expired. No further request sent."
    case name = "Enter the name from Settings > General > About > Name."
    case changed = "The network changed. No further join attempted."
    case ip = "The Wi-Fi link is up. No usable IPv4 address yet."
    case pending = "macOS accepted the request. Network not confirmed."
    case station = "Native Wi-Fi is unavailable or changed."
    case active = "Wi-Fi is connected. To switch, disconnect the current network in the Wi-Fi menu first. Leave Wi-Fi on."
    case redacted = "Wi-Fi names unavailable. Check Location Services for Orchard Hotspot."
    case missing = "Network not visible. Keep Personal Hotspot open and refresh."
    case ambiguous = "Multiple access points share this name. No join attempted."
    case mode = "WPA2 Personal required. Try Maximize Compatibility on your iPhone."
    case mixed = "Mixed WPA2/WPA3 network found. Turn on Maximize Compatibility on the iPhone and refresh."
    case timeout = "Wi-Fi timed out. Keep Personal Hotspot open and try Find Networks."
    case full = "Hotspot is full. Disconnect another device before retrying."
    case denied = "The hotspot refused the connection. Check Allow Others to Join."
    case access = "macOS refused Wi-Fi access. Check Location Services for Orchard Hotspot."
    case password = "Personal Hotspot needs 8 to 63 printable ASCII characters."

    static func description(_ error: Error) -> String {
        if let issue = error as? Issue { return issue.rawValue }
        let failure = error as NSError
        // Framework descriptions can contain network identifiers.
        if failure.domain == CWErrorDomain {
            switch failure.code {
            case -3905, -3925: return timeout.rawValue
            case -3913: return full.rawValue
            case -3908, -3909: return denied.rawValue
            case -3910, -3923 ... -3918: return mode.rawValue
            case -3930: return access.rawValue
            default: break
            }
        }
        return "Wi-Fi request failed (\(failure.code))."
    }
}

struct Choice {
    let name: Data
    let title: String
    let eligible: Bool
    let transition: Bool

    init?(name: Data?, wpa2: Bool, other: Bool, supportedBand: Bool, transition: Bool = false) {
        guard let name, Self.validName(name) else { return nil }
        self.name = name
        title = String(decoding: name, as: UTF8.self)
        self.transition = transition
        eligible = wpa2 && !other && supportedBand && !transition
    }
    init?(_ site: CWNetwork) {
        let band = site.wlanChannel?.channelBand
        self.init(name: site.ssidData, wpa2: site.supportsSecurity(.wpa2Personal),
                  other: site.supportsSecurity(.wpa3Personal)
                    || site.supportsSecurity(.none) || site.supportsSecurity(.wpa2Enterprise),
                  supportedBand: band == .band2GHz || band == .band5GHz,
                  transition: site.supportsSecurity(.wpa3Transition))
    }
    static func titles(_ choices: [Choice]) -> [String] {
        Dictionary(grouping: choices, by: { $0.title }).values.compactMap {
            $0.count == 1 && $0.first?.eligible == true ? $0.first?.title : nil
        }.sorted { $0.localizedStandardCompare($1) == .orderedAscending }
    }
    static func uniqueMatch(_ name: Data, in choices: [Choice]) throws -> Int {
        guard validName(name) else { throw Issue.name }
        // The text field may show the same title for two distinct UTF-8 sequences.
        let title = String(decoding: name, as: UTF8.self)
        let hits = choices.indices.filter { choices[$0].title == title }
        guard let index = hits.first else { throw Issue.missing }
        guard hits.count == 1 else { throw Issue.ambiguous }
        guard choices[index].name == name else { throw Issue.missing }
        if choices[index].transition { throw Issue.mixed }
        guard choices[index].eligible else { throw Issue.mode }
        return index
    }
    static func validPassword(_ value: String) -> Bool {
        (8...63).contains(value.utf8.count) && value.utf8.allSatisfy { (32...126).contains($0) }
    }
    static func validName(_ name: Data) -> Bool {
        guard (1...32).contains(name.count), let title = String(data: name, encoding: .utf8) else { return false }
        return !title.unicodeScalars.contains(where: CharacterSet.controlCharacters.contains)
            && !title.trimmingCharacters(in: .whitespacesAndNewlines).isEmpty
    }
}
