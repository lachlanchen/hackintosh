import AppKit
import CoreBluetooth
import IOBluetooth

// One attempt spans both the main-queue delay and the Bluetooth worker.
// A late controller may be checked again, a device connection may not.
final class AirPodsAttempt {
    enum Decision { case stop, wait, inspect }
    private let lock = NSLock()
    private var checks: Int
    private var cancelled = false
    private var inspected = false
    private var requested = false
    let manual: Bool

    init(manual: Bool) {
        self.manual = manual
        checks = manual ? 1 : 3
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

    func takeRequest(samePair: Bool, connected: Bool, otherAudio: Bool) -> Bool {
        lock.lock(); defer { lock.unlock() }
        guard !cancelled, inspected, !requested else { return false }
        requested = true
        return samePair && !connected && (manual || !otherAudio)
    }
}

final class AirPods {
    private let prefs = UserDefaults(suiteName: "art.lazying.surface-orchard.audio")!
    private let queue = DispatchQueue(label: "art.lazying.surface-orchard.audio-link", qos: .utility)
    private let key = "selectedPairedDevice"
    private var pending: AirPodsAttempt?
    var enabled: Bool { prefs.string(forKey: key) != nil }
    var notify: (String) -> Void = { _ in }

    private func report(_ text: String, _ attempt: AirPodsAttempt? = nil) {
        DispatchQueue.main.async {
            if attempt?.current != false { self.notify(text) }
        }
    }
    func remember() {
        cancelTimer()
        queue.async {
            let devices = IOBluetoothDevice.pairedDevices() as? [IOBluetoothDevice] ?? []
            let matches = devices.filter { $0.isConnected() && $0.isPaired() &&
                ($0.name?.localizedCaseInsensitiveContains("AirPods") ?? false) }
            guard matches.count == 1, let address = matches[0].addressString else {
                self.report("Connect exactly one pair named AirPods in Bluetooth Settings first")
                return
            }
            self.prefs.set(address, forKey: self.key)
            self.report("Selected AirPods: reconnect enabled for login and wake")
        }
    }
    func forget() {
        cancelTimer()
        queue.async {
            self.prefs.removeObject(forKey: self.key)
            self.report("AirPods reconnect off; macOS pairing unchanged")
        }
    }
    func cancelTimer() { pending?.cancel(); pending = nil }
    func schedule(_ delay: TimeInterval) {
        cancelTimer()
        guard enabled else { return }
        let attempt = AirPodsAttempt(manual: false)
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
            guard attempt.current, let selected = self.prefs.string(forKey: self.key) else { return }
            // Do not even query the controller on a background consent failure.
            let authorized = attempt.manual || CBManager.authorization == .allowedAlways
            let powered = authorized && IOBluetoothHostController.default()?.powerState == kBluetoothHCIPowerStateON
            switch attempt.check(authorized: authorized, powered: powered) {
            case .stop:
                if attempt.manual { self.report("Bluetooth controller not ready", attempt) }
                return
            case .wait:
                self.dispatch(attempt, delay: 4)
                return
            case .inspect: break
            }
            let devices = IOBluetoothDevice.pairedDevices() as? [IOBluetoothDevice] ?? []
            guard let chosen = devices.first(where: { $0.addressString == selected && $0.isPaired() }) else {
                self.report("Selected pair unavailable; check Bluetooth Settings", attempt); return
            }
            let other = devices.contains { $0.addressString != selected && $0.isConnected() && $0.deviceClassMajor == 4 }
            let connected = chosen.isConnected()
            guard attempt.takeRequest(samePair: self.prefs.string(forKey: self.key) == selected,
                                      connected: connected, otherAudio: other) else {
                if connected { self.report("Selected AirPods link connected", attempt) }
                else if other { self.report("Another Bluetooth audio device is connected", attempt) }
                return
            }
            // One authenticated link request, no inquiry, unpair, output switch or retry loop.
            let result = chosen.openConnection(nil, withPageTimeout: 0x1000, authenticationRequired: true)
            self.report(result == kIOReturnSuccess && chosen.isConnected()
                ? "Selected AirPods link connected" : "AirPods did not connect; check Bluetooth Settings", attempt)
        }
    }
}
