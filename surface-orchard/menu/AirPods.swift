import AppKit
import CoreBluetooth
import IOBluetooth

// One attempt spans both the main-queue delay and the Bluetooth worker.
// Late power and late pairing records share one budget. Never retry a request.
final class AirPodsAttempt {
    enum Decision { case stop, wait, inspect }
    static let delays: [TimeInterval] = [4, 4, 8, 16, 32]
    private let delays: [TimeInterval]
    private let lock = NSLock()
    private var checks: Int
    private var cancelled = false
    private var inspected = false
    private var requested = false
    let manual: Bool

    init(manual: Bool, nativeLogin: Bool = false) {
        self.manual = manual
        // Only daily combo firmware may publish Bluetooth late. Keep
        // wake and manual checks short and never renew the request budget.
        delays = manual ? [] : Self.delays + (nativeLogin ? [36, 36, 36, 36] : [])
        checks = delays.count + 1
    }

    func cancel() {
        lock.lock(); defer { lock.unlock() }
        cancelled = true
    }

    var current: Bool {
        lock.lock(); defer { lock.unlock() }
        return !cancelled
    }

    func check(authorized: Bool, powered: Bool) -> Decision {
        lock.lock(); defer { lock.unlock() }
        guard !cancelled, !inspected, checks > 0 else { return .stop }
        if !authorized { checks = 0; return .stop }
        checks -= 1
        guard powered else { return checks > 0 ? .wait : .stop }
        inspected = true
        return .inspect
    }

    var nextDelay: TimeInterval? {
        lock.lock(); defer { lock.unlock() }
        guard !manual, !cancelled, !inspected, !requested, checks > 0,
              checks <= delays.count else { return nil }
        return delays[delays.count - checks]
    }

    func missingPair(otherAudio: Bool, ambiguous: Bool) -> Decision {
        lock.lock(); defer { lock.unlock() }
        guard !cancelled, inspected, !requested else { return .stop }
        inspected = false
        if ambiguous || otherAudio { checks = 0 }
        return checks > 0 ? .wait : .stop
    }

    func takeRequest(samePair: Bool, connected: Bool, otherAudio: Bool) -> Bool {
        lock.lock(); defer { lock.unlock() }
        guard !cancelled, inspected, !requested else { return false }
        requested = true
        return samePair && !connected && (manual || !otherAudio)
    }

    // A simultaneous macOS reconnect can return "connection exists".
    // Check the actual link, not the status of our own command.
    static func linkMessage(paired: Bool, connected: Bool) -> String {
        paired && connected ? "Selected AirPods link connected" :
            "AirPods did not connect; check Bluetooth Settings"
    }
}

final class AirPods {
    private let prefs = UserDefaults(suiteName: "art.lazying.surface-orchard.audio")!
    private let queue = DispatchQueue(label: "art.lazying.surface-orchard.audio-link", qos: .utility)
    private let key = "selectedPairedDevice"
    private var pending: AirPodsAttempt?
    var enabled: Bool { prefs.string(forKey: key) != nil }
    var notify: (String) -> Void = { _ in }

    private func report(_ text: String, _ attempt: AirPodsAttempt) {
        DispatchQueue.main.async {
            if attempt.current { self.notify(text) }
        }
    }
    func remember() {
        cancelTimer()
        let selection = AirPodsAttempt(manual: true)
        pending = selection
        queue.async {
            guard selection.current else { return }
            let devices = IOBluetoothDevice.pairedDevices() as? [IOBluetoothDevice] ?? []
            let matches = devices.filter { $0.isConnected() && $0.isPaired() &&
                ($0.name?.localizedCaseInsensitiveContains("AirPods") ?? false) }
            guard matches.count == 1, let address = matches[0].addressString, !address.isEmpty else {
                self.report("Connect exactly one pair named AirPods in Bluetooth Settings first", selection)
                return
            }
            DispatchQueue.main.async {
                guard selection.current else { return }
                self.prefs.set(address, forKey: self.key)
                self.notify("Selected AirPods: reconnect enabled for login and wake")
            }
        }
    }
    func forget() {
        cancelTimer()
        prefs.removeObject(forKey: key)
        notify("AirPods reconnect off; macOS pairing unchanged")
    }
    func cancelTimer() { pending?.cancel(); pending = nil }
    func schedule(_ delay: TimeInterval, nativeLogin: Bool) {
        cancelTimer()
        guard enabled else { return }
        let attempt = AirPodsAttempt(manual: false, nativeLogin: nativeLogin)
        pending = attempt
        dispatch(attempt, delay: delay)
    }
    func reconnect() {
        cancelTimer()
        let attempt = AirPodsAttempt(manual: true)
        pending = attempt
        dispatch(attempt, delay: 0)
    }
    private func dispatch(_ attempt: AirPodsAttempt, delay: TimeInterval) {
        queue.asyncAfter(deadline: .now()+delay) {
            guard attempt.current, let selected = self.prefs.string(forKey: self.key), !selected.isEmpty else { return }
            // Do not even query the controller on a background consent failure.
            let consent = CBManager.authorization
            let authorized = consent == .allowedAlways || (attempt.manual && consent == .notDetermined)
            let powered = authorized && IOBluetoothHostController.default()?.powerState == kBluetoothHCIPowerStateON
            switch attempt.check(authorized: authorized, powered: powered) {
            case .stop:
                if attempt.manual {
                    self.report(authorized ? "Bluetooth controller not ready" :
                        "Check Bluetooth access in Privacy & Security", attempt)
                }
                return
            case .wait:
                if let delay = attempt.nextDelay { self.dispatch(attempt, delay: delay) }
                return
            case .inspect: break
            }
            let devices = IOBluetoothDevice.pairedDevices() as? [IOBluetoothDevice] ?? []
            let matches = devices.filter { $0.addressString == selected && $0.isPaired() }
            let other = devices.contains { $0.addressString != selected && $0.isConnected() &&
                $0.deviceClassMajor == kBluetoothDeviceClassMajorAudio }
            guard matches.count == 1, let chosen = matches.first else {
                if attempt.missingPair(otherAudio: other, ambiguous: matches.count > 1) == .wait {
                    if let delay = attempt.nextDelay { self.dispatch(attempt, delay: delay) }
                } else {
                    self.report("Selected pair unavailable; check Bluetooth Settings", attempt)
                }
                return
            }
            let connected = chosen.isConnected()
            let same = self.prefs.string(forKey: self.key) == selected &&
                chosen.addressString == selected && chosen.isPaired()
            guard attempt.takeRequest(samePair: same,
                                      connected: connected, otherAudio: other) else {
                guard same else { return }
                if connected { self.report("Selected AirPods link connected", attempt) }
                else if other { self.report("Another Bluetooth audio device is connected", attempt) }
                return
            }
            // One authenticated link request, no inquiry, unpair, output switch or retry loop.
            _ = chosen.openConnection(nil, withPageTimeout: 0x1000, authenticationRequired: true)
            guard attempt.current else { return }
            self.report(AirPodsAttempt.linkMessage(paired: chosen.isPaired(), connected: chosen.isConnected()), attempt)
        }
    }
}
