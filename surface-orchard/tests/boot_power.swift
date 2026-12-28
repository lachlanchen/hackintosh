import Foundation

@main
enum Test {
    static func main() {
        let port = Link(present: true, interface: "en5", entry: 42, native: true)
        var state = BootPower()
        func observe(_ time: Double, _ link: Link, _ value: NativePower.Readiness,
                     allowed: Bool = true) -> BootPower.Action {
            state.observe(link, now: time, console: allowed ? .prelogin : .signedIn, ac: true, readiness: value)
        }
        precondition(observe(10, Link(), .waiting) == .wait)
        precondition(observe(20, port, .off) == .wait)
        precondition(observe(20.1, port, .off) == .wait)
        precondition(observe(20.5, port, .waiting) == .wait)
        precondition(observe(21, port, .off) == .wait)
        precondition(observe(21.5, port, .off) == .wait)
        precondition(observe(25, port, .off) == .request)
        precondition(observe(26, port, .off) == .stop)
        state = BootPower()
        for owner: uid_t? in [nil, 92, 0] {
            precondition(state.observe(Link(), now: 19, console: BootPower.console(owner), ac: true,
                                       readiness: .waiting) == .wait)
        }
        precondition(observe(22, port, .off) == .wait)
        precondition(state.observe(port, now: 27, console: .prelogin, ac: false, readiness: .off) == .wait)
        precondition(observe(28, port, .off) == .wait)
        precondition(state.observe(port, now: 29, console: .waiting, ac: true, readiness: .off) == .wait)
        precondition(observe(30, port, .off) == .wait)
        precondition(observe(31, port, .off) == .request)
        precondition(BootPower.console(500) == .signedIn && BootPower.console(501) == .signedIn)
        for i in 0..<10 {
            state = BootPower()
            precondition(observe(25, port, .off) == .wait)
            var next = port
            if i == 0 { next.active = true }
            if i == 1 { next.entry = 43 }
            if i == 2 { next.interface = "en4" }
            if i == 3 { next.native = false }
            if i == 4 { next.stationRejected = true }
            let t: Double = i == 5 ? 24 : i == 6 ? 180 : 26
            precondition(observe(t, next, i == 7 ? .on : i == 8 ? .changed : .off,
                                 allowed: i != 9) == .stop)
            precondition(observe(27, port, .off) == .stop)
        }
        state = BootPower()
        var alternate = port
        alternate.interface = "en1"
        precondition(observe(25, alternate, .off) == .stop)
        print("Boot power: stable off, single request, login handoff, port and timing changes passed.")
    }
}
