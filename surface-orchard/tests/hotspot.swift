import CoreWLAN
import Foundation

private func testSwitch() throws {
    let old = try AccessPoint(Data("Original".utf8), "02:01:02:03:04:05")
    let phone = try AccessPoint(Data("Phone".utf8), "02:01:02:03:04:0A")
    let new = try AccessPoint(old.name, "02:01:02:03:04:06")
    precondition(phone.address.hasSuffix(":0a"))
    for id in [nil, "", "00:00:00:00:00:00", "02:00:00:00:00:00", "03:01:02:03:04:05",
               "01:01:02:03:04:05", "0z:01:02:03:04:05", "02:01:02:03:04:0A\n"] {
        precondition((try? AccessPoint(phone.name, id)) == nil)
    }
    precondition((try? HotspotSwitch(old, new, now: 1)) == nil)
    let alias = try AccessPoint(phone.name, old.address)
    precondition((try? HotspotSwitch(old, alias, now: 1)) == nil)
    let plan = try HotspotSwitch(old, phone, now: 10)
    try plan.checkTarget(phone.name, phone.address.uppercased())
    for (name, id, issue) in [(phone.name, old.address as String?, Issue.changed),
                              (old.name, phone.address, .changed), (phone.name, nil, .redacted)] {
        do { try plan.checkTarget(name, id); fatalError() }
        catch { precondition(error as? Issue == issue) }
    }
    func run(_ links: [AccessPoint?], _ expected: Issue?, leaves: Int,
             begin: Double = 12, cancelAt: Int = -1, lostAt: Int = -1,
             step: Double = 0.25, target: Data? = nil) {
        var ticks = 0, calls = 0
        do {
            try plan.release(to: target ?? phone.name, now: { begin + Double(ticks) * step },
                             current: {
                                 if ticks == lostAt { throw Issue.backup }
                                 return links[min(ticks, links.count - 1)]
                             }, requested: { ticks != cancelAt },
                             leave: { calls += 1 }, pause: { ticks += 1 })
            precondition(expected == nil && ticks >= 2)
        } catch { precondition(error as? Issue == expected && expected != nil) }
        precondition(calls == leaves && ticks <= 16)
    }
    run([old, nil, nil], nil, leaves: 1)
    run([old, old, old, nil, nil], nil, leaves: 1)
    run([old], .changed, leaves: 1)
    run([new], .changed, leaves: 0)
    run([nil], .changed, leaves: 0)
    run([old], .changed, leaves: 0, target: new.name)
    run([old], .cancelled, leaves: 0, begin: 9)
    run([old], .cancelled, leaves: 0, begin: 40)
    run([old], .changed, leaves: 0, cancelAt: 0)
    run([old, nil], .cancelled, leaves: 1, cancelAt: 2)
    run([old], .backup, leaves: 0, lostAt: 0)
    run([old, nil], .backup, leaves: 1, lostAt: 2)
    run([old, nil], .cancelled, leaves: 1, step: -1)
    run([old, nil], .cancelled, leaves: 1, step: 2.5)
    for joined in [old, new, phone] {
        run([old, nil, joined], .changed, leaves: 1)
    }
}

func testChoices() {
    try! testSwitch()
    let station = Station(port: "en9", entry: 123, index: 10)
    let replacements = [Station(port: "en8", entry: 123, index: 10),
                        Station(port: "en9", entry: 124, index: 10),
                        Station(port: "en9", entry: 123, index: 11)]
    for action in [Station.Action.browse, .join] {
        for active in [false, true] {
            do {
                try station.check((station, active), for: action)
                precondition(!active || action == .browse)
            } catch { precondition(active && action == .join && error as? Issue == .active) }
            for other in replacements {
                do { try station.check((other, active), for: action); fatalError() }
                catch { precondition(error as? Issue == .station) }
            }
        }
        do { try station.check(nil, for: action); fatalError() }
        catch { precondition(error as? Issue == .station) }
    }
    for length in 0...65 {
        let text = String(repeating: "x", count: length)
        precondition(Choice.validName(Data(text.utf8)) == (1...32).contains(length))
        precondition(Choice.validPassword(text) == (8...63).contains(length))
    }
    for invalid in [Data([0xff]), Data("  ".utf8), Data("first\nsecond".utf8), Data([1,2,3])] {
        precondition(!Choice.validName(invalid))
    }
    precondition(!Choice.validPassword("password\n"))
    precondition(!Choice.validPassword("12345678\u{00e9}"))
    let sample = Data("Sam\u{2019}s iPhone".utf8)
    for i in 0..<16 {
        let selection = Choice(name: sample, wpa2: i & 1 == 1, other: i & 2 == 2,
                               supportedBand: i & 4 == 4, transition: i & 8 == 8)
        precondition(selection?.name == sample && selection?.eligible == (i == 5))
    }
    for bad: UInt32 in [0, 0x00000001, 0x7f000001, 0xa9feabcd, 0xe0000001, 0xffffffff] {
        precondition(!Station.usable(bad))
    }
    precondition(Station.usable(0xac140a02))
    let phone = Choice(name: sample, wpa2: true, other: false, supportedBand: true)!
    let mixed = Choice(name: sample, wpa2: true, other: false, supportedBand: true, transition: true)!
    let cafe = Choice(name: Data("Caf\u{00e9}".utf8), wpa2: true, other: false, supportedBand: true)!
    let other = Choice(name: Data("Cafe\u{0301}".utf8), wpa2: false, other: true, supportedBand: true)!
    precondition(Choice.titles([phone, cafe, other]) == [phone.title])
    precondition(Choice.titles([phone, phone]).isEmpty)
    precondition(Choice.titles([mixed, cafe]) == [cafe.title])
    precondition((try? Choice.uniqueMatch(sample, in: [cafe, phone])) == 1)
    for (name, sites, reason) in [(sample, [phone, phone], Issue.ambiguous),
                                   (sample, [mixed, phone], .ambiguous), (sample, [cafe, mixed], .mixed),
                                   (sample, [cafe], .missing), (other.name, [other], .mode),
                                   (other.name, [cafe], .missing), (Data(), [phone], .name),
                                   (cafe.name, [cafe, other], .ambiguous)] {
        do { _ = try Choice.uniqueMatch(name, in: sites); fatalError() }
        catch { precondition(error as? Issue == reason) }
    }
    for (code, reason) in [(-3905, Issue.timeout), (-3909, .denied), (-3913, .full),
                            (-3920, .mode), (-3925, .timeout), (-3930, .access)] {
        let info = [NSLocalizedDescriptionKey: "redacted example"]
        precondition(Issue.description(NSError(domain: CWErrorDomain, code: code, userInfo: info)) == reason.rawValue)
        let fallback = Issue.description(NSError(domain: "other", code: code, userInfo: info))
        precondition(!fallback.contains("redacted") && fallback != reason.rawValue)
    }
}
