import Foundation

@main
enum Test {
    static func main() {
        let port = Link(present: true, interface: "en5", entry: 42, native: true)
        var state = BootPower()
        func observe(_ time: Double, _ link: Link, _ value: NativePower.Readiness,
                     allowed: Bool = true) -> BootPower.Action {
            state.observe(link, now: time, allowed: allowed, readiness: value)
        }
        precondition(observe(10, Link(), .waiting) == .wait)
        precondition(observe(20, port, .off) == .wait)
        precondition(observe(20.1, port, .off) == .wait)
        precondition(observe(20.5, port, .waiting) == .wait)
        precondition(observe(21, port, .off) == .wait)
        precondition(observe(21.5, port, .off) == .request)
        precondition(observe(22, port, .off) == .stop)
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
