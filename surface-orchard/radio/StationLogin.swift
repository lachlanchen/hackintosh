import Foundation

// After an interrupted early boot, wait for a real console owner without
// touching PCI, the firmware client, or the one-shot claim. Never wait after
// the radio checks have started, and never resume a deferred start on wake.
struct StationLogin {
    let uid: uid_t?
    let deadline: TimeInterval

    static func noWake() -> Bool {
        var wake = timeval()
        var size = MemoryLayout.size(ofValue: wake)
        return sysctlbyname("kern.waketime", &wake, &size, nil, 0) == 0 &&
            size == MemoryLayout<timeval>.size && wake.tv_sec == 0 && wake.tv_usec == 0
    }

    static func wait(early: Bool, now: () -> TimeInterval, pause: () -> Void,
                     console: () -> uid_t?, awake: () -> Bool) throws -> Self {
        let start = now()
        guard start >= 0, start < 900 else { throw StationWindow.Block.deadline }
        if early { return Self(uid: nil, deadline: start + 180) }
        var previous = start
        var candidate: uid_t?
        for i in 0...1800 {
            if i != 0 { pause() }
            let time = now()
            guard time >= previous, time < 3600 else { throw StationWindow.Block.deadline }
            previous = time
            guard awake() else { throw StationWindow.Block.platform }
            let owner = console()
            if let uid = candidate {
                guard owner == uid else { throw StationWindow.Block.console }
                return Self(uid: uid, deadline: time + 180)
            }
            if let uid = owner, EarlyStation.allowed(uid, early: false) { candidate = uid }
        }
        throw StationWindow.Block.deadline
    }

    func validate(console: () -> uid_t? = EarlyStation.console,
                  awake: () -> Bool = StationLogin.noWake) throws {
        guard let uid = uid else { return }
        guard awake() else { throw StationWindow.Block.platform }
        guard console() == uid else { throw StationWindow.Block.console }
    }
}
