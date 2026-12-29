import Foundation
import CryptoKit
import IOKit.kext

enum RadioBuild {
    case normal, scanList, retired, nativeTrial, compute, fusion, unknown
    var manualTrial: Bool { self == .compute || self == .fusion }
    enum Refresh { case none, snapshot, scan }
    static let recovery = "7fea12995fcf3d868d5e4526459c9cb3"
    static let independent: Set<String> = [
        "5c1d314c276b3a89a1138c0ed5fb4c48",
        "405b7f38073c362aadec1c4a0c2bff0d",
        "0648bd425e2132aa9163aea7bf60b2a6",
        "42ac50227a8134869da93f556b4505a1",
        "94acd24eb1ce348a9bf6ef09f62de9f8",
        "ca614538801e3b7e87e98ed405a14e18",
        "0e0aae4555ce35f2babadd1621fda0b2",
        "e6588b89b3f834d5855bf7b4c521d8cc",
        "c6f78cb2994a35d08ff4e202510e9caa",
        "4593175eb4b1352aad7b4b422f1434b3",
        "e6619b6190e239c294d131b42a53075a",
        "700e9ef601b23aa3a7673e074272b199",
        "fdb2e7775e82324cb6766380707393e0",
        "22196e31dbc73180971326d09cc366e6",
        "37be3e25816b3808af92a9ea56bd05a1",
        "f2fead520cf13ee3acccc95f1fd9e47f",
        "a1f1e18829343288b62e89ceb6d3889a",
        "d4bfc7d263c731398c5109fad4492688"
    ]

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
        // Match a complete GPU / camera / station build, not three independent allowlists.
        let known = [
            ["0400a2a77f8f3489aabfa7d53b5c4abb", "965cb1c5c0b13d678d93701104783c96", "54b1b99501243862a53657116ee3bf52"],
            ["0400a2a77f8f3489aabfa7d53b5c4abb", "98e03fa3d3113763b81657db95c856ba", "54b1b99501243862a53657116ee3bf52"],
            ["9638cdebfc8b3737998c1d1a406d7611", "5450cc83d72e3c48acb829cc284d1dba", "2e466262783a3edaa2f0fe442b88b161"],
            ["9638cdebfc8b3737998c1d1a406d7611", "5450cc83d72e3c48acb829cc284d1dba", "3b615436015330e1b071c36cd7108b0d"],
            ["c7ac51e589a633cf8dc22f0af5200660", "5450cc83d72e3c48acb829cc284d1dba", "3b615436015330e1b071c36cd7108b0d"],
            ["c7ac51e589a633cf8dc22f0af5200660", "5450cc83d72e3c48acb829cc284d1dba", "dc6435f6fc0c380e83db2362ee36a09c"],
            ["06b22c2fed3a3743848d0ad733c387e7", "5450cc83d72e3c48acb829cc284d1dba", "dc6435f6fc0c380e83db2362ee36a09c"],
            ["ef80866d103e32018301f04b9420da9f", "78e61957ef20392aad08bbbf287c2da9", "6a553c015c403766b6f3586e715b28a9"],
            ["ce2f8e74f679314caae7874855cfd709", "ccf7faca7c8d3d53b09110ad37dea07e", "1660d6a4e3c0305d8fbe8746418f7c7d"],
            ["37fefc73e20431beadf5cc57c5a88e3c", "62379b92b3673952b2b87f2a79bd5a80", "1cca3f5f28f93fd4a1c03f72a1e2dc09"],
            ["37fefc73e20431beadf5cc57c5a88e3c", "62379b92b3673952b2b87f2a79bd5a80", "521a2f5762523adab92c5aa5c0985059"],
            ["0d93402b648938eabdf8e09ec9ebeb2f", "62379b92b3673952b2b87f2a79bd5a80", "521a2f5762523adab92c5aa5c0985059"],
            ["5a912466d47c30de9c6a86c09b43e091", "62379b92b3673952b2b87f2a79bd5a80", "688dac9775333758b6842a6ae8708ddb"],
            ["630e8dc14ae336d9966b8880ca9b91be", "62379b92b3673952b2b87f2a79bd5a80", "882e3b4efc833bd0ab185b63b8b44199"],
            ["a0129db0abf732d7998e1b5967d12aaa", "62379b92b3673952b2b87f2a79bd5a80", "4898e418a0093ac9b65eccd1b9cd3938"],
            ["75e8c558311a3c4bacf0d98bcb111483", "62379b92b3673952b2b87f2a79bd5a80", "662b6196187330b2bcff512dc8070398"],
            ["31ee31bf9f443e0cb7f6a43e5695c16e", "62379b92b3673952b2b87f2a79bd5a80", "3006eb836b993df19980720df77b84d9"],
            ["9ae011e52d04363297155851dc71bd4a", "62379b92b3673952b2b87f2a79bd5a80", "1a697c56d3573b5da44c56d6a5404264"],
            ["01c594df438d3fd0975978dc979387dd", "17ff7587feca3fdb8079425da75d4fb5", "a4ca2075a7c13f6e8911278fcaa4f81f"],
            ["c1fd74e3b0933f68b647226a8006b44a", "17ff7587feca3fdb8079425da75d4fb5", "e129c60732993954bd60e6752fe76a9d"],
            ["c1fd74e3b0933f68b647226a8006b44a", "17ff7587feca3fdb8079425da75d4fb5", "6bd453b5ffdf38bebc053a0b828a97c7"]
        ]
        var ids = [String]()
        for name in [computeID, cameraID, stationID] {
            guard let data = drivers[name]?["OSBundleUUID"] as? Data, data.count == 16 else { return false }
            ids.append(data.map { String(format: "%02x", $0) }.joined())
        }
        return known.contains(ids)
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

    struct Profile: Equatable {
        let radio: RadioBuild
        let power: Bool
        var background: Bool { radio == .nativeTrial || radio == .normal || radio == .scanList }
        init(_ radio: RadioBuild, power: Bool = false) {
            self.radio = radio
            self.power = radio == .nativeTrial && power
        }

        // A menu refresh can withdraw a login decision, never grant one.
        func refreshed(with current: Profile?) -> Profile {
            guard let current = current else { return self }
            return current == self ? self : Profile(.unknown)
        }
    }

    static func profile(build: String, drivers info: [String: [String: Any]]) -> Profile {
        // This kernel build owns firmware startup. Neither a GPU test nor
        // camera availability determines whether its native port can power on.
        if build == "24G720", info[mapperID] == nil,
           let id = info[stationID]?["OSBundleUUID"] as? Data, id.count == 16,
           independent.contains(id.map({ String(format: "%02x", $0) }).joined()) {
            return Profile(.nativeTrial, power: true)
        }
        if computeOnly(build: build, drivers: info) { return Profile(.compute) }
        if combined(build: build, drivers: info) { return Profile(.fusion) }
        guard info[computeID] == nil, info[mapperID] == nil,
              let uuid = info[stationID]?["OSBundleUUID"] as? Data else { return Profile(.unknown) }
        return Profile(identify(build: build, uuid: uuid),
                       power: uuid.map { String(format: "%02x", $0) }.joined() == recovery)
    }

    static func snapshot() -> Profile? {
        guard let (build, info) = loaded() else { return nil }
        return profile(build: build, drivers: info)
    }

    // Retry a failed metadata read, never an unsupported or mixed driver
    // set. No CoreWLAN call, saved network lookup or power request here.
    static func resolveLogin(read: @escaping () -> Profile? = snapshot,
                             after: @escaping (TimeInterval, @escaping () -> Void) -> Void,
                             start: @escaping (Profile) -> Void) {
        func resolve(_ attempt: Int) {
            if let current = read() { start(current) }
            else if attempt < 2 { after(attempt == 0 ? 2 : 6) { resolve(attempt + 1) } }
            else { start(Profile(.unknown)) }
        }
        resolve(0)
    }

    static func running() -> RadioBuild { snapshot()?.radio ?? .unknown }
    static func loginPowerSupported() -> Bool { snapshot()?.power == true }

    func ready(_ link: Link) -> Bool {
        (self == .normal || self == .scanList) && !link.native && link.validPort
    }

    func title(_ link: Link) -> String {
        switch self {
        case .compute: return "GPU test: built-in Wi-Fi off"
        case .fusion:
            guard link.native, link.validPort else {
                if link.boardReadFailed { return "Wi-Fi off: GTX test stopped" }
                if link.stationRejected { return "Wi-Fi off: firmware rejected startup" }
                return link.present ? "Test boot: Wi-Fi station not ready" : "Test boot: Wi-Fi starts manually"
            }
            return link.active ? "Test boot: Apple Wi-Fi active" : "Test boot: Apple Wi-Fi not connected"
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
