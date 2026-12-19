import CoreWLAN
import Foundation

// Only a published Apple station is eligible. Firmware startup and network
// selection stay outside this user-session preference.
final class NativePower {
    private let prefs: UserDefaults
    private let key = "powerOnAppleWiFiAtLogin"
    private let completed = "appleWiFiPowerBoot"
    private let boot: String?
    private var pending: DispatchWorkItem?
    private var finished = false
    // The port and CoreWLAN's service can arrive at different times.
    // Bound the login window; a readiness check is not a power retry.
    // EarlyStation can spend 180s waiting for hardware and another 20s
    // confirming publication. Stop as soon as the first decision is made.
    static let loginWindow: TimeInterval = 240
    static let offsets: [TimeInterval] = [0, 2, 5, 10] +
        stride(from: 20.0, to: loginWindow, by: 15.0).map { $0 }
    private var checksLeft = offsets.count
    private var firstPort: Link?

    init(_ prefs: UserDefaults, boot: String? = NativePower.session()) {
        self.prefs = prefs
        self.boot = boot
    }

    private static func session() -> String? {
        var bytes = [CChar](repeating: 0, count: 64)
        var count = bytes.count
        guard sysctlbyname("kern.bootsessionuuid", &bytes, &count, nil, 0) == 0,
              count == 37, bytes[36] == 0 else { return nil }
        return UUID(uuidString: String(cString: bytes))?.uuidString
    }

    var enabled: Bool {
        get { prefs.object(forKey: key) == nil || prefs.bool(forKey: key) }
        set {
            prefs.set(newValue, forKey: key)
            if !newValue { cancel() }
        }
    }

    func cancel() {
        pending?.cancel()
        pending = nil
        finished = true
    }

    static func matches(_ link: Link, _ original: Link) -> Bool {
        link.native && link.validPort && link.entry == original.entry && original.native &&
            original.validPort && link.interface == original.interface && !link.active && !original.active
    }

    // Consume before asking CoreWLAN, even on an already-on port or a
    // rejected request. Menu restarts must not undo a manual power-off.
    func consume() -> Bool {
        guard !finished, enabled, let boot = boot, prefs.string(forKey: completed) != boot else { return false }
        finished = true
        prefs.set(boot, forKey: completed)
        return true
    }

    var waiting: Bool {
        guard let boot = boot else { return false }
        return !finished && enabled && prefs.string(forKey: completed) != boot
    }

    func beginCheck(_ original: Link) -> DispatchWorkItem? {
        guard waiting else { return nil }
        if let first = firstPort, !original.native || !original.validPort ||
            first.entry != original.entry || first.interface != original.interface {
            cancel()
            return nil
        }
        guard original.native, original.validPort else { return nil }
        firstPort = original
        // An automatic join can win the race with the last readiness query.
        // Remember it even when no further power queries are allowed.
        if original.active {
            _ = consume()
            cancel()
            return nil
        }
        guard checksLeft > 0, pending == nil else { return nil }
        checksLeft -= 1
        let ticket = DispatchWorkItem {}
        pending = ticket
        return ticket
    }

    func notReady(_ ticket: DispatchWorkItem) {
        if pending === ticket { pending = nil }
    }

    func observe(_ original: Link) {
        guard let ticket = beginCheck(original) else { return }
        DispatchQueue.global(qos: .utility).async {
            let client = CWWiFiClient.shared()
            let name = original.interface
            let port = client.interface(withName: name)
            let ready = !ticket.isCancelled && client.interfaceNames() == [name] &&
                port?.interfaceName == name && port?.serviceActive() == true &&
                RadioBuild.loginPowerSupported() && NativePower.matches(Link.read(), original)
            DispatchQueue.main.async { [weak self] in
                guard let self = self, self.pending === ticket else { return }
                guard ready, let port = port else { self.notReady(ticket); return }
                guard self.consume() else { self.cancel(); return }
                DispatchQueue.global(qos: .utility).async {
                    guard !ticket.isCancelled, client.interfaceNames() == [name],
                          port.serviceActive(), !port.powerOn(), RadioBuild.loginPowerSupported(),
                          NativePower.matches(Link.read(), original), !ticket.isCancelled else { return }
                    do { try port.setPower(true) }
                    catch { NSLog("Orchard: Apple Wi-Fi power request failed. No retry.") }
                }
            }
        }
    }
}
