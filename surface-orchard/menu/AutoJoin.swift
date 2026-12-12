import Foundation
import CryptoKit
import IOKit.kext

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

    // Match the normal radio service pins. Never join on an unqualified USB driver.
    static func supportedDriver() -> Bool {
        var build = [CChar](repeating: 0, count: 64)
        var size = build.count
        let id = "brainworks.driver.MarvellW8897"
        guard sysctlbyname("kern.osversion", &build, &size, nil, 0) == 0,
              String(cString: build) == "24G720",
              let info = KextManagerCopyLoadedKextInfo([id] as CFArray, ["OSBundleUUID"] as CFArray)?
                .takeRetainedValue() as? [String: [String: Any]],
              let uuid = info[id]?["OSBundleUUID"] as? Data else { return false }
        return uuid.map { String(format: "%02x", $0) }.joined() == "8c830d72379c38129b3a9b0b2d24f733"
    }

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
        return link.present && !link.interface.isEmpty ? .check : .wait
    }
    func credentials(_ names: [String], read: (String) -> Data?) -> (String, Data)? {
        guard let name = names.first(where: selected), (1...32).contains(name.utf8.count),
              !name.utf8.contains(where: { [0, 10, 13].contains($0) }),
              let pass = read(name), (8...63).contains(pass.count),
              !pass.contains(where: { [0, 10, 13].contains($0) }) else { return nil }
        return (name, pass)
    }
}
