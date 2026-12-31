import CoreWLAN
import Foundation
import IOKit
import IOKit.kext
import SystemConfiguration

// Only the existing Orchard station is eligible. Never toggle power, touch
// the fallback adapter, change service order or ask a driver to load.
struct Station: Equatable {
    let port: String
    let entry: UInt64
    let index: UInt32

    // Only these reviewed 24G720 builds include the mixed beacon parser.
    // A port name, native marker, or station revision alone isn't enough.
    private static let mixedDrivers = StationCatalog.keys(StationCatalog.mixed)
    static func supportsTransition(build: String, radio: Data?) -> Bool {
        guard build == "24G720", let radio, radio.count == 16 else { return false }
        return mixedDrivers.contains(radio.map { String(format: "%02x", $0) }.joined())
    }

    static func transitionDriver() -> Bool {
        let id = "brainworks.driver.MarvellW8897"
        var build = [CChar](repeating: 0, count: 32)
        var size = build.count
        guard sysctlbyname("kern.osversion", &build, &size, nil, 0) == 0, size > 1, size <= build.count,
              build[size - 1] == 0,
              let info = KextManagerCopyLoadedKextInfo([id] as CFArray, ["OSBundleUUID"] as CFArray)?
                .takeRetainedValue() as? [String: [String: Any]] else { return false }
        return supportsTransition(build: String(cString: build), radio: info[id]?["OSBundleUUID"] as? Data)
    }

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

    func scan(for action: Action) throws -> [(Choice, CWNetwork)] {
        let wifi = try interface(for: action)
        // A typo or the name of a phone that is not here should not become a directed probe.
        let results = try wifi.scanForNetworks(withSSID: nil, includeHidden: false)
        _ = try interface(for: action)
        guard results.isEmpty || results.contains(where: { $0.ssidData?.isEmpty == false })
              else { throw Issue.redacted }
        let mixed = Self.transitionDriver()
        return results.compactMap { site in Choice(site, mixedDriver: mixed).map { ($0, site) } }
    }

    private func match(_ name: Data, for action: Action,
                       retryWhile current: () throws -> Bool = { false }) throws -> (Choice, CWNetwork) {
        let sites = try HotspotSearch.find(name, current: current, scan: { try scan(for: action) })
        return sites[try Choice.uniqueMatch(name, in: sites.map { $0.0 })]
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

    func prepareSwitch(to name: Data, stillRequested: () -> Bool) throws -> HotspotSwitch {
        let wifi = try interface(for: .browse)
        guard let origin = try connected(wifi) else { throw Issue.changed }
        guard origin.name != name else { throw Issue.already }
        let (choice, site) = try match(name, for: .browse) {
            guard stillRequested() else { return false }
            guard try connected(wifi) == origin else { throw Issue.changed }
            return true
        }
        guard try connected(wifi) == origin else { throw Issue.changed }
        return try HotspotSwitch(origin, AccessPoint(name, site.bssid), now: HotspotSwitch.now(),
                                 mode: choice.mode)
    }

    func join(_ name: Data, password: String, switching plan: HotspotSwitch? = nil,
              stillRequested: () -> Bool) throws -> AccessPoint {
        guard Choice.validName(name) else { throw Issue.name }
        guard Choice.validPassword(password) else { throw Issue.password }
        let confirmed: HotspotSwitch?
        if let plan {
            let wifi = try interface(for: .browse)
            confirmed = try plan.release(to: name, now: HotspotSwitch.now,
                current: { try connected(wifi) }, requested: stillRequested,
                confirm: {
                    let (choice, site) = try match(name, for: .browse)
                    return (choice, try AccessPoint(name, site.bssid))
                }, leave: { wifi.disassociate() }, pause: { Thread.sleep(forTimeInterval: 0.25) })
        } else {
            confirmed = nil
        }
        guard stillRequested() else { throw Issue.cancelled }
        // Never submit a network from a browse scan, even if the old link just dropped.
        // Never extend the disconnection interval for a confirmed switch.
        let (choice, site) = try match(name, for: .join) { confirmed == nil && stillRequested() }
        let target = try AccessPoint(name, site.bssid)
        let wifi = try interface(for: .join)
        if let confirmed {
            try confirmed.checkSelection(target, choice: choice)
            guard backupReady() else { throw Issue.backup }
        }
        guard stillRequested() else { throw Issue.cancelled }
        try confirmed?.checkTime(HotspotSwitch.now())
        try wifi.associate(to: site, password: password)
        return target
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
    func verify(_ target: AccessPoint) throws {
        guard let wifi = CWWiFiClient.shared().interface(withName: port) else { throw Issue.station }
        var matched = false
        for sample in 0...12 {
            guard let now = Self.read(), now.station == self, wifi.interfaceName == port else { throw Issue.station }
            if now.active, let connected = wifi.ssidData(), !connected.isEmpty {
                guard try AccessPoint(connected, wifi.bssid()) == target else { throw Issue.changed }
                matched = true
                if Self.usableIPv4(on: port), let final = Self.read(), final.station == self,
                   final.active, let name = wifi.ssidData() {
                    guard try AccessPoint(name, wifi.bssid()) == target else { throw Issue.changed }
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

enum PersonalMode { case wpa2, mixed, mixedPending }

// A user-confirmed switch may release only the exact link that was
// present during the scan. Never disconnect a newly auto-joined network.
struct HotspotSwitch {
    let origin: AccessPoint
    let target: AccessPoint
    let observed: TimeInterval
    let mode: PersonalMode

    init(_ origin: AccessPoint, _ target: AccessPoint, now: TimeInterval, mode: PersonalMode = .wpa2) throws {
        guard origin.name != target.name && origin.address != target.address else { throw Issue.changed }
        self.origin = origin
        self.target = target
        observed = now
        self.mode = mode
    }

    func checkSelection(_ current: AccessPoint, choice: Choice) throws {
        // After disassociation CoreWLAN can supply the previously omitted
        // beacon. Only upgrade a pending match; never lose a verified IE.
        guard current == target, choice.name == target.name, choice.eligible,
              mode == choice.mode || (mode == .mixedPending && choice.mode == .mixed)
              else { throw Issue.changed }
    }

    // Count time asleep too. A sheet that survives sleep is not fresh consent.
    private static let epoch = ContinuousClock.now
    static func now() -> TimeInterval {
        let elapsed = epoch.duration(to: .now).components
        return Double(elapsed.seconds) + Double(elapsed.attoseconds) / 1e18
    }

    func checkTime(_ time: TimeInterval) throws {
        guard time >= observed, time - observed < 30 else { throw Issue.cancelled }
    }

    func release(to name: Data, now: () -> TimeInterval, current: () throws -> AccessPoint?,
                 requested: () -> Bool, confirm: () throws -> (Choice, AccessPoint),
                 leave: () -> Void, pause: () -> Void) throws -> Self {
        guard target.name == name, requested(), try current() == origin else { throw Issue.changed }
        let before = now()
        try checkTime(before)
        // The phone may have stopped advertising while the confirmation
        // sheet was up. Check the destination before releasing the source.
        let (choice, ap) = try confirm()
        try checkSelection(ap, choice: choice)
        guard requested() else { throw Issue.cancelled }
        guard try current() == origin else { throw Issue.changed }
        let start = now()
        try checkTime(start)
        guard start >= before, requested() else { throw Issue.cancelled }
        let verified = try Self(origin, ap, now: start, mode: choice.mode)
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
                return verified
            } else {
                down = true
            }
        }
        throw Issue.changed
    }
}

enum HotspotSearch {
    // A recently enabled phone may miss the first wildcard scan. Repeat
    // once only for an absent user-entered name. A conflicting, ambiguous
    // or ineligible result must never be erased by a subsequent scan.
    static func find<T>(_ name: Data, now: () -> TimeInterval = HotspotSwitch.now,
                        pause: () -> Void = { Thread.sleep(forTimeInterval: 1.5) },
                        current: () throws -> Bool, scan: () throws -> [(Choice, T)]) throws -> [(Choice, T)] {
        let start = now()
        let first = try scan()
        guard Choice.validName(name) else { return first }
        let title = String(decoding: name, as: UTF8.self)
        guard !first.contains(where: { $0.0.title == title }), try current() else { return first }
        let before = now()
        guard before >= start, before - start < 10 else { return first }
        pause()
        guard try current() else { return first }
        let retry = now()
        guard retry >= before, retry - start < 12 else { return first }
        let second = try scan()
        guard try current() else { return first }
        let end = now()
        guard end >= retry, end - start < 12 else { throw Issue.cancelled }
        return second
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
    let mode: PersonalMode

    init?(name: Data?, wpa2: Bool, other: Bool, supportedBand: Bool, transition: Bool = false,
          mixedDriver: Bool = false, elements: Data? = nil, bssid: String? = nil,
          wpa3Personal: Bool = false) {
        guard let name, Self.validName(name) else { return nil }
        self.name = name
        title = String(decoding: name, as: UTF8.self)
        // A missing IE and a malformed one are distinct. For a named,
        // addressed AP with both modes reported, the driver can still
        // validate its own fresh beacon. Never rewrite the CWNetwork.
        let identified = (try? AccessPoint(name, bssid)) != nil
        mode = !transition ? .wpa2 : (elements == nil ? .mixedPending : .mixed)
        let confirmed = transition && mixedDriver && identified && Self.compatible(elements)
        // A transition-only report needs a complete PSK+SAE advertisement.
        // A separate WPA3 Personal claim still requires explicit WPA2 too.
        // Absent IEs are never enough to infer WPA2.
        let advertised = confirmed && (wpa2 || !wpa3Personal)
        let explicit = wpa2 && !wpa3Personal &&
            (!transition || (mixedDriver && identified && elements == nil))
        eligible = !other && supportedBand && (advertised || explicit)
    }
    static func compatible(_ elements: Data?) -> Bool {
        guard let elements else { return false }
        return elements.withUnsafeBytes {
            OrchardTransitionIE($0.bindMemory(to: UInt8.self).baseAddress, $0.count)
        }
    }
    init?(_ site: CWNetwork, mixedDriver: Bool) {
        let band = site.wlanChannel?.channelBand
        let mixed = site.supportsSecurity(.wpa3Transition)
        self.init(name: site.ssidData, wpa2: site.supportsSecurity(.wpa2Personal),
                  other: site.supportsSecurity(.none) || site.supportsSecurity(.wpa2Enterprise)
                    || site.supportsSecurity(.wpa3Enterprise),
                  supportedBand: band == .band2GHz || band == .band5GHz,
                  transition: mixed, mixedDriver: mixedDriver, elements: mixed ? site.informationElementData : nil,
                  bssid: mixed ? site.bssid : nil, wpa3Personal: site.supportsSecurity(.wpa3Personal))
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
        if choices[index].mode != .wpa2 && !choices[index].eligible { throw Issue.mixed }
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
