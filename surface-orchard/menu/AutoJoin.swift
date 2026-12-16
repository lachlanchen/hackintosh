import Foundation
import CryptoKit
import IOKit.kext

enum RadioBuild {
    case normal, scanList, retired, nativeTrial, compute, fusion, unknown
    var manualTrial: Bool { self == .compute || self == .fusion }
    enum Refresh { case none, snapshot, scan }
    static let recovery = "7fea12995fcf3d868d5e4526459c9cb3"

    static func identify(build: String, uuid: Data) -> RadioBuild {
        guard build == "24G720" else { return .unknown }
        switch uuid.map({ String(format: "%02x", $0) }).joined() {
        case "8c830d72379c38129b3a9b0b2d24f733": return .normal
        case "858ead68ca1f37ad880b770e1636fdd7": return .scanList
        case "98a29d6c5de2341382a540ec6997b469": return .retired
        case "8e44602cc6f631af88f22002bcf086a5", "3f988b3dc6b93082acd202d81cf9a67c": return .nativeTrial
        case "4837a751737a377dac5d90686bf07382": return .nativeTrial
        case "9e810f10d9c73ba9ae542d0026a182f2", "e5f60eda7a0234cabd4a91ec5eb23d85": return .nativeTrial
        case "605d4a0f7ca436478eacf6e7b8b13cb9", "094be1f2fdd437b7815af7dff02bf9c3": return .nativeTrial
        case "68fd9e773dfd39e3be4ba4aeb8245dd6": return .nativeTrial
        case "f916b2e07dda3178af2be7209c9626ad": return .nativeTrial
        case recovery: return .nativeTrial
        default: return .unknown
        }
    }

    private static let stationID = "brainworks.driver.MarvellW8897"
    private static let computeID = "art.lazying.driver.OrchardGP106Qualification"
    private static let mapperID = "art.lazying.driver.OrchardRadioQualification"
    private static let cameraID = "art.lazying.driver.OrchardFrontVideo"

    // Display only. A combined test never grants Orchard login power, join or scan privileges.
    static func combined(build: String, drivers: [String: [String: Any]]) -> Bool {
        guard build == "24G720", drivers[mapperID] == nil else { return false }
        let pinned = [stationID: "54b1b99501243862a53657116ee3bf52",
                      cameraID: "965cb1c5c0b13d678d93701104783c96",
                      computeID: "0400a2a77f8f3489aabfa7d53b5c4abb"]
        return pinned.allSatisfy { name, uuid in
            guard let data = drivers[name]?["OSBundleUUID"] as? Data, data.count == 16 else { return false }
            return data.map { String(format: "%02x", $0) }.joined() == uuid
        }
    }

    static func computeOnly(build: String, drivers: [String: [String: Any]]) -> Bool {
        guard build == "24G720", drivers[stationID] == nil,
              let id = drivers[computeID]?["OSBundleUUID"] as? Data else { return false }
        // The companion mapper on pair.cfg never publishes a Wi-Fi station.
        return ["afcccd76e3173f538abd77cf3524ab0c", "039c3028a99d30c19fccf01c52f38d48",
                "63461224074634f0acd2a3a146bf0d81", "0400a2a77f8f3489aabfa7d53b5c4abb"]
            .contains(id.map { String(format: "%02x", $0) }.joined())
    }

    private static func loaded() -> (String, [String: [String: Any]])? {
        var build = [CChar](repeating: 0, count: 64)
        var size = build.count
        guard sysctlbyname("kern.osversion", &build, &size, nil, 0) == 0,
              let info = KextManagerCopyLoadedKextInfo([stationID, computeID, mapperID, cameraID] as CFArray, ["OSBundleUUID"] as CFArray)?
                .takeRetainedValue() as? [String: [String: Any]] else { return nil }
        return (String(cString: build), info)
    }

    static func running() -> RadioBuild {
        guard let (build, info) = loaded() else { return .unknown }
        if computeOnly(build: build, drivers: info) { return .compute }
        if combined(build: build, drivers: info) { return .fusion }
        guard info[computeID] == nil, info[mapperID] == nil,
              let uuid = info[stationID]?["OSBundleUUID"] as? Data else { return .unknown }
        return identify(build: build, uuid: uuid)
    }

    static func loginPowerSupported() -> Bool {
        guard let (build, info) = loaded() else { return false }
        return loginPowerSupported(build: build, drivers: info)
    }

    static func loginPowerSupported(build: String, drivers: [String: [String: Any]]) -> Bool {
        guard drivers[computeID] == nil, drivers[mapperID] == nil,
              let uuid = drivers[stationID]?["OSBundleUUID"] as? Data,
              identify(build: build, uuid: uuid) == .nativeTrial else { return false }
        return uuid.map { String(format: "%02x", $0) }.joined() == recovery
    }

    func ready(_ link: Link) -> Bool {
        (self == .normal || self == .scanList) && !link.native && link.validPort
    }

    func title(_ link: Link) -> String {
        switch self {
        case .compute: return "GPU test: built-in Wi-Fi off"
        case .fusion:
            guard link.native, link.validPort else {
                return link.present ? "Fusion: Wi-Fi station not ready" : "Fusion: waiting for manual Wi-Fi startup"
            }
            return link.active ? "Fusion: Apple Wi-Fi active" : "Fusion: Apple Wi-Fi not connected"
        case .retired: return "Wi-Fi paused: retired driver after a kernel panic"
        case .nativeTrial:
            guard link.native, link.validPort else { return "Apple Wi-Fi: station not ready" }
            return link.active ? "Apple Wi-Fi: link active" : "Apple Wi-Fi: not connected"
        case .unknown: return link.present ? "Unsupported Marvell driver" : "Marvell driver unavailable"
        default: break
        }
        guard link.present else { return "Marvell controller unavailable" }
        guard ready(link) else {
            return self == .scanList ? "Wi-Fi trial: waiting for radio startup" : "Marvell Wi-Fi: port not ready"
        }
        if !link.active { return "Marvell Wi-Fi: not connected" }
        return "Connected: \(link.interface)" + (link.channel > 0 ? ", channel \(link.channel)" : "")
    }

    // The normal driver cannot return names. Its count-only scan would block a manual join.
    func onOpen(link: Link, saved: Bool, busy: Bool) -> Refresh {
        guard self == .scanList, ready(link), !busy else { return .none }
        return link.active || saved ? .snapshot : .scan
    }
}

// Main-thread policy. One saved WPA2 network, one attempt per login or wake.
final class AutoJoin {
    private let prefs: UserDefaults
    private let key = "selectedWPA2Digest"
    private var pending: DispatchWorkItem?
    private var generation = 0

    init(_ prefs: UserDefaults) { self.prefs = prefs }
    var enabled: Bool { prefs.data(forKey: key)?.count == 32 }

    private func digest(_ name: String) -> Data { Data(SHA256.hash(data: Data(name.utf8))) }
    func selected(_ name: String) -> Bool { prefs.data(forKey: key) == digest(name) }
    func select(_ name: String?) {
        cancel()
        if let name = name { prefs.set(digest(name), forKey: key) }
        else { prefs.removeObject(forKey: key) }
    }
    func forgot(_ name: String) { if selected(name) { select(nil) } }

    func cancel() {
        generation &+= 1
        pending?.cancel()
        pending = nil
    }
    func schedule(_ delay: TimeInterval, attempt: @escaping (Int, Int) -> Void) {
        cancel()
        guard enabled else { return }
        after(delay, generation, 3, attempt)
    }
    func current(_ ticket: Int) -> Bool { ticket == generation && enabled }
    func after(_ delay: TimeInterval, _ ticket: Int, _ remaining: Int,
               _ attempt: @escaping (Int, Int) -> Void) {
        guard current(ticket), remaining > 0 else { return }
        let task = DispatchWorkItem { [weak self] in
            guard let self = self, self.current(ticket) else { return }
            self.pending = nil
            attempt(ticket, remaining)
        }
        pending = task
        DispatchQueue.main.asyncAfter(deadline: .now() + delay, execute: task)
    }

    enum Decision: Equatable { case stop, wait, check }
    func decision(_ ticket: Int, link: Link, busy: Bool) -> Decision {
        guard current(ticket), !busy, !link.active else { return .stop }
        return link.present && link.validPort ? .check : .wait
    }
    func candidate(_ names: [String]) -> String? {
        guard let name = names.first(where: selected), (1...32).contains(name.utf8.count),
              !name.utf8.contains(where: { [0, 10, 13].contains($0) }) else { return nil }
        return name
    }
    func credentials(_ names: [String], read: (String) -> Data?) -> (String, Data)? {
        guard let name = candidate(names), let pass = read(name), (8...63).contains(pass.count),
              !pass.contains(where: { [0, 10, 13].contains($0) }) else { return nil }
        return (name, pass)
    }
}
