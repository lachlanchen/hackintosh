import Foundation

@main enum DailyBluetoothTest {
    typealias Daily = DailyBluetooth

    static func main() throws {
        precondition(getuid() != 0)
        let sample = Daily.Identity(pci:1, gate:2, controller:3)
        for time in [52, 100, 182, 184, 238, 240, 242] {
            var tick: TimeInterval = 52
            var observed = 0
            let result = try? Daily.published(now: { tick }, awake: { true }, observe: {
                observed += 1
                return tick >= Double(time) ? sample : nil
            }, pause: { tick += 2 })
            precondition(result == (time < 240 ? sample : nil))
            precondition(observed <= 94)
        }
        for stop in 0..<5 {
            var reads = 0
            var tick = 52.0
            var awake = true
            let result = try? Daily.published(now: { tick }, awake: { awake }, observe: {
                reads += 1
                if stop == 0 { throw Daily.Stop.changed }
                if stop == 1 { awake = false }
                if stop == 2 { tick = 51 }
                if stop == 3 { tick = 240 }
                return stop == 4 ? nil : sample
            }, pause: {})
            precondition(result == nil && reads == (stop == 4 ? 96 : 1))
        }
        print("Host wait: publication, expiry, wake, invalidation, backwards and frozen clock checks passed.")
        guard CommandLine.arguments.dropFirst().elementsEqual(["--read-only"]) else {
            precondition(CommandLine.arguments.count == 1)
            return
        }
        let view = try StationOwner()
        guard let actual = try Daily.observed(view.pci, view.gates, view.controllers) else {
            throw Daily.Stop.changed
        }
        let repeated = try Daily.snapshot()
        precondition(repeated == actual)
        for marker in ["orchard,station-start", "orchard,lab-trial", "orchard,fusion"] {
            var pci = view.pci
            pci[0][marker] = Data([1])
            precondition((try? Daily.observed(pci, view.gates, view.controllers)) == nil)
        }
        let card = view.controllers[0]
        for name in ["OrchardNativePort", "IORegistryEntryID", "CFBundleIdentifier",
                     "MarvellFirmwareBands", "OrchardNativeController"] {
            var other = card
            other.removeValue(forKey:name)
            precondition((try? Daily.observed(view.pci, view.gates, [other])) == nil)
        }
        precondition((try? Daily.observed(view.pci, view.gates, [card, card])) == nil)
        precondition((try? Daily.observed(view.pci, view.gates + view.gates, [card])) == nil)
        print("Matched one live binding-12 owner twice. Altered profiles and controller identities refused.")
    }
}
