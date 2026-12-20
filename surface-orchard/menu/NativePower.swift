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

    static func needsScan(_ link: Link, _ original: Link) -> Bool {
        link.firstScanPending && original.firstScanPending && matches(link, original)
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

    enum Readiness { case waiting, changed, on, off }

    // A missing service isn't a power decision. Observe the same off port
    // twice before spending this boot's single request.
    static func settled(read: () -> Readiness, pause: () -> Void) -> Readiness {
        let first = read()
        guard first == .off else { return first }
        pause()
        return read()
    }

    func authorize(_ ticket: DispatchWorkItem, _ result: Readiness, until deadline: TimeInterval) -> Bool {
        guard pending === ticket, !ticket.isCancelled else { return false }
        guard waiting, ProcessInfo.processInfo.systemUptime <= deadline else { cancel(); return false }
        switch result {
        case .waiting: notReady(ticket)
        case .changed: cancel()
        case .on: _ = consume()
        case .off: return consume()
        }
        return false
    }

    func observe(_ original: Link, until deadline: TimeInterval) {
        guard let ticket = beginCheck(original) else { return }
        DispatchQueue.global(qos: .utility).async { [weak self] in
            let client = CWWiFiClient.shared()
            let name = original.interface
            let port = client.interface(withName: name)
            let result = NativePower.settled(read: {
                guard !ticket.isCancelled else { return .changed }
                guard let profile = RadioBuild.snapshot() else { return .waiting }
                guard profile.power else { return .changed }
                let current = Link.read()
                guard current.native, current.validPort, current.entry == original.entry,
                      current.interface == name else { return .changed }
                if current.active { return .on }
                guard client.interfaceNames() == [name], let port = port,
                      port.interfaceName == name, port.serviceActive() else { return .waiting }
                return port.powerOn() ? .on : .off
            }, pause: { Thread.sleep(forTimeInterval: 0.25) })
            let request = DispatchQueue.main.sync {
                self?.authorize(ticket, result, until: deadline) == true
            }
            guard let port = port, !ticket.isCancelled else { return }
            if request {
                guard !port.powerOn(), client.interfaceNames() == [name], port.serviceActive(),
                      RadioBuild.loginPowerSupported(), NativePower.matches(Link.read(), original),
                      !ticket.isCancelled, ProcessInfo.processInfo.systemUptime <= deadline else { return }
                do { try port.setPower(true) }
                catch { NSLog("Orchard: Apple Wi-Fi power request failed. No retry."); return }
            } else if result != .on {
                return
            }
            // One undirected CoreWLAN scan only on an otherwise idle automatic
            // mapped station. Never inspect names, choose a network, or retry.
            guard original.firstScanPending else { return }
            DispatchQueue.global(qos: .utility).asyncAfter(deadline: .now() + 8) {
                guard !ticket.isCancelled, ProcessInfo.processInfo.systemUptime <= deadline,
                      RadioBuild.loginPowerSupported(), client.interfaceNames() == [name],
                      port.interfaceName == name, port.serviceActive(), port.powerOn(),
                      NativePower.needsScan(Link.read(), original), !ticket.isCancelled else { return }
                _ = try? port.scanForNetworks(withName: nil)
            }
        }
    }
}
