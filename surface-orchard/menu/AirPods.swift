import AppKit
import CoreBluetooth
import IOBluetooth

final class AirPods {
    private let prefs = UserDefaults(suiteName: "art.lazying.surface-orchard.audio")!
    private let queue = DispatchQueue(label: "art.lazying.surface-orchard.audio-link", qos: .utility)
    private let key = "selectedPairedDevice"
    private var pending: DispatchWorkItem?
    var enabled: Bool { prefs.string(forKey: key) != nil }
    var notify: (String) -> Void = { _ in }

    private func report(_ text: String) {
        DispatchQueue.main.async { self.notify(text) }
    }
    func remember() {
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
        let task = DispatchWorkItem { [weak self] in self?.connect(manual: false) }
        pending = task
        DispatchQueue.main.asyncAfter(deadline: .now()+delay, execute: task)
    }
    func connect(manual: Bool) {
        queue.async {
            guard let selected = self.prefs.string(forKey: self.key) else { return }
            // A scheduled attempt must never trigger a Bluetooth consent dialog.
            if !manual && CBManager.authorization != .allowedAlways { return }
            let devices = IOBluetoothDevice.pairedDevices() as? [IOBluetoothDevice] ?? []
            guard let chosen = devices.first(where: { $0.addressString == selected && $0.isPaired() }) else {
                self.report("Selected pair unavailable; check Bluetooth Settings"); return
            }
            if chosen.isConnected() { self.report("Selected AirPods link connected"); return }
            if !manual && devices.contains(where: { $0.isConnected() && $0.deviceClassMajor == 4 }) {
                self.report("Another Bluetooth audio device is connected"); return
            }
            // One authenticated link request, no inquiry, unpair, output switch or retry loop.
            let result = chosen.openConnection(nil, withPageTimeout: 0x1000, authenticationRequired: true)
            self.report(result == kIOReturnSuccess && chosen.isConnected()
                ? "Selected AirPods link connected" : "AirPods did not connect; check Bluetooth Settings")
        }
    }
}
