import CoreWLAN
import Foundation

private func testSearch() throws {
    let name = Data("Caf\u{e9}".utf8)
    let alias = Data("Cafe\u{301}".utf8)
    func ap(_ bytes: Data, _ allowed: Bool = true) -> Choice {
        Choice(name: bytes, wpa2: allowed, other: false, supportedBand: true)!
    }
    let phone = ap(name), other = ap(Data("Other".utf8))
    for first in [[phone], [ap(name, false)], [ap(alias)], [phone, phone], [other, phone]] {
        let answer = try HotspotSearch.find(name, pause: { fatalError() }, current: { fatalError() },
                                            scan: { first.map { ($0, 1) } })
        precondition(answer.count == first.count && answer.first?.0.name == first.first?.name)
    }
    let blank = try HotspotSearch.find(Data(), pause: { fatalError() },
                                       current: { fatalError() }, scan: { [(other, 1)] })
    precondition(blank.first?.1 == 1)
    for fault in 0...15 {
        var time = 10.0, attempts = 0, checks = 0, pauses = 0
        do {
            let answer: [(Choice, Int)] = try HotspotSearch.find(name, now: { time }, pause: {
                pauses += 1
                time += fault == 4 ? 12 : fault == 5 ? -1 : 1.5
            }, current: {
                checks += 1
                if fault == 14 && checks == 2 { throw Issue.changed }
                return checks != fault
            }, scan: {
                attempts += 1
                if attempts == 1 {
                    if fault == 6 { time += 10 }
                    if fault == 7 { time -= 1 }
                    if fault == 8 { throw Issue.redacted }
                    if fault == 9 { return [] }
                    return [(other, 1)]
                }
                if fault == 10 { time += 12 }
                if fault == 11 { time -= 1 }
                if fault == 12 { throw Issue.station }
                if fault == 13 { return [(phone, 2), (phone, 3)] }
                if fault == 15 { return [(other, 2)] }
                return [(phone, 2)]
            })
            precondition(![8,10,11,12,14].contains(fault))
            if [0,9,13,15].contains(fault) {
                precondition(answer.first?.1 == 2 && answer.count == (fault == 13 ? 2 : 1))
                do {
                    let index = try Choice.uniqueMatch(name, in: answer.map { $0.0 })
                    precondition((fault == 0 || fault == 9) && index == 0)
                } catch { precondition(error as? Issue == (fault == 13 ? .ambiguous : .missing)) }
            } else { precondition(answer.count == 1 && answer.first?.1 == 1) }
        } catch {
            let expected: [Int: Issue] = [8: .redacted, 10: .cancelled, 11: .cancelled, 12: .station, 14: .changed]
            precondition(expected[fault] != nil && expected[fault] == error as? Issue)
        }
        precondition(attempts == ([1,2,4,5,6,7,8,14].contains(fault) ? 1 : 2))
        precondition(pauses == ([1,6,7,8].contains(fault) ? 0 : 1))
    }
    print("Hotspot search: six single results, 16 late or interrupted searches. No radio request.")
}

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
    let ie = Data([48,24, 1,0, 0,15,172,4, 1,0, 0,15,172,4, 2,0,
                   0,15,172,2, 0,15,172,8, 0x80,0])
    func pick(_ mode: PersonalMode, _ ap: AccessPoint, corrupt: Bool = false) -> Choice {
        Choice(name: ap.name, wpa2: true, other: false, supportedBand: true,
               transition: mode != .wpa2, mixedDriver: true,
               elements: mode == .mixed ? (corrupt ? Data() : ie) : nil, bssid: ap.address)!
    }
    try plan.checkSelection(AccessPoint(phone.name, phone.address.uppercased()), choice: pick(.wpa2, phone))
    let modes: [PersonalMode] = [.wpa2, .mixed, .mixedPending]
    for mode in modes {
        let switchPlan = try HotspotSwitch(old, phone, now: 10, mode: mode)
        try switchPlan.checkSelection(phone, choice: pick(mode, phone))
        for invalid in [pick(mode, old), pick(.mixed, phone, corrupt: true)] {
            do { try switchPlan.checkSelection(phone, choice: invalid); fatalError() }
            catch { precondition(error as? Issue == .changed) }
        }
        for changed in modes where changed != mode {
            if mode == .mixedPending && changed == .mixed {
                try switchPlan.checkSelection(phone, choice: pick(changed, phone))
                do { try switchPlan.checkSelection(alias, choice: pick(changed, alias)); fatalError() }
                catch { precondition(error as? Issue == .changed) }
                continue
            }
            do { try switchPlan.checkSelection(phone, choice: pick(changed, phone)); fatalError() }
            catch { precondition(error as? Issue == .changed) }
        }
    }
    for (name, id, issue) in [(phone.name, old.address as String?, Issue.changed),
                              (old.name, phone.address, .changed), (phone.name, nil, .redacted)] {
        do { try plan.checkSelection(AccessPoint(name, id), choice: pick(.wpa2, phone)); fatalError() }
        catch { precondition(error as? Issue == issue) }
    }
    func run(_ links: [AccessPoint?], _ expected: Issue?, leaves: Int,
             begin: Double = 12, cancelAt: Int = -1, lostAt: Int = -1,
             step: Double = 0.25, target: Data? = nil) {
        var ticks = 0, calls = 0
        do {
            _ = try plan.release(to: target ?? phone.name, now: { begin + Double(ticks) * step },
                             current: {
                                 if ticks == lostAt { throw Issue.backup }
                                 return links[min(ticks, links.count - 1)]
                             }, requested: { ticks != cancelAt },
                             confirm: { (pick(.wpa2, phone), phone) },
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

    // A missing hotspot, changed BSSID, fresh ambiguity or expired sheet
    // must not interrupt the currently usable connection.
    let errors: [Issue] = [.missing, .ambiguous, .backup, .changed, .changed, .changed, .changed,
                           .cancelled, .cancelled, .cancelled, .redacted]
    for (test, expected) in errors.enumerated() {
        var time = 12.0, scans = 0, leaves = 0
        do {
            _ = try plan.release(to: phone.name, now: { time }, current: {
                if scans == 1 && test == 2 { throw Issue.backup }
                return scans == 1 && test == 3 ? new : old
            }, requested: { test != 7 || scans == 0 }, confirm: {
                scans += 1
                switch test {
                case 0: throw Issue.missing
                case 1: throw Issue.ambiguous
                case 4: return (pick(.wpa2, phone), alias)
                case 5: return (pick(.mixed, phone), phone)
                case 6: return (pick(.wpa2, old), phone)
                case 8: time = 40
                case 9: time = 11
                case 10: throw Issue.redacted
                default: break
                }
                return (pick(.wpa2, phone), phone)
            }, leave: { leaves += 1 }, pause: { fatalError() })
            fatalError()
        } catch { precondition(error as? Issue == expected) }
        precondition(scans == 1 && leaves == 0)
    }
    let pending = try HotspotSwitch(old, phone, now: 10, mode: .mixedPending)
    var time = 12.0, leaves = 0
    let confirmed = try pending.release(to: phone.name, now: { time },
        current: { leaves == 0 ? old : nil }, requested: { true }, confirm: {
            time += 1
            return (pick(.mixed, phone), phone)
        }, leave: { leaves += 1 }, pause: { time += 0.25 })
    precondition(leaves == 1 && confirmed.mode == .mixed && confirmed.observed == 13)
    try confirmed.checkSelection(phone, choice: pick(.mixed, phone))
    do { try confirmed.checkSelection(phone, choice: pick(.mixedPending, phone)); fatalError() }
    catch { precondition(error as? Issue == .changed) }
    try confirmed.checkTime(42.99)
    for stale in [12.99, 43.0, Double.infinity, Double.nan] {
        do { try confirmed.checkTime(stale); fatalError() }
        catch { precondition(error as? Issue == .cancelled) }
    }
    let tick = HotspotSwitch.now()
    precondition(tick >= 0 && HotspotSwitch.now() >= tick)
    print("Hotspot switch: 11 interruptions before release, stronger confirmation and expiry verified.")
}

private func testMixed() {
    let ssid = Data("Test phone".utf8)
    let id = "02:01:02:03:04:05"
    let pending = Choice(name: ssid, wpa2: true, other: false, supportedBand: true, transition: true,
                         mixedDriver: true, bssid: id)!
    precondition(pending.mode == .mixedPending && pending.eligible)
    for flags in 0..<32 {
        let item = Choice(name: ssid, wpa2: flags & 1 != 0, other: flags & 2 != 0,
                          supportedBand: flags & 4 != 0, transition: true,
                          mixedDriver: flags & 8 != 0, bssid: flags & 16 != 0 ? id : nil)!
        precondition(item.eligible == (flags == 29))
    }
    for (data, address) in [(Data?.none, "02:00:00:00:00:00"), (Data(), id), (Data([48, 2]), id)] {
        let entry = Choice(name: ssid, wpa2: true, other: false, supportedBand: true, transition: true,
                           mixedDriver: true, elements: data, bssid: address)!
        precondition(!entry.eligible)
    }
    let psk: [UInt8] = [0, 15, 172, 2], sae: [UInt8] = [0, 15, 172, 8]
    let prefix: [UInt8] = [1,0, 0,15,172,4, 1,0, 0,15,172,4, 2,0]
    let endings: [[UInt8]] = [[], [0,0], [0,0,0,15,172,6]]
    precondition(!Choice.compatible(nil) && !Choice.compatible(Data()))
    for id in StationCatalog.independent {
        var raw = UUID(uuidString: id)!.uuid
        var radio = Data(bytes: &raw, count: 16)
        precondition(Station.supportsTransition(build: "24G720", radio: radio) == StationCatalog.mixed.contains(id))
        precondition(!Station.supportsTransition(build: "24G721", radio: radio))
        radio[0] ^= 1
        precondition(!Station.supportsTransition(build: "24G720", radio: radio))
    }
    for pair in [psk + sae, sae + psk] {
        for end in endings {
            let body = prefix + pair + [0x80, 0] + end
            let rsn = Data([48, UInt8(body.count)] + body)
            precondition(Choice.compatible(rsn))
            for flags in 0..<32 {
                for data in [nil, rsn, Data(), rsn + rsn, rsn.dropLast()] {
                    let site = Choice(name: ssid, wpa2: false, other: flags & 1 != 0,
                                      supportedBand: flags & 2 != 0, transition: flags & 4 != 0,
                                      mixedDriver: flags & 8 != 0, elements: data,
                                      bssid: flags & 16 != 0 ? id : nil)!
                    precondition(site.eligible == (flags == 30 && data == rsn))
                    if site.eligible {
                        precondition(site.mode == .mixed && Choice.titles([site]).count == 1)
                        precondition((try? Choice.uniqueMatch(ssid, in: [site, site])) == nil)
                    }
                }
            }
            for flags in 0..<64 {
                for data in [nil, rsn, Data(), rsn + rsn] {
                    let choice = Choice(name: ssid, wpa2: flags & 1 != 0, other: flags & 2 != 0,
                                        supportedBand: flags & 4 != 0, transition: flags & 8 != 0,
                                        mixedDriver: flags & 16 != 0, elements: data,
                                        bssid: flags & 32 != 0 ? id : nil, wpa3Personal: true)!
                    precondition(choice.eligible == (flags == 61 && data == rsn))
                }
            }
            precondition(Choice.compatible(Data([3, 1, 44]) + rsn + Data([0, 0])))
            for i in 0..<rsn.count { precondition(!Choice.compatible(rsn.prefix(i))) }
            for invalid in [rsn + rsn, rsn + Data([3]), rsn + Data([3, 1]),
                            rsn + Data([221,4,0,80,242,1]), Data(count: 2048) + rsn] {
                precondition(!Choice.compatible(invalid))
            }
            for i in Array(0...24) + Array(26..<rsn.count) {
                var malformed = rsn
                malformed[i] ^= (i == 24 ? 0x40 : 1)
                precondition(!Choice.compatible(malformed))
            }
            for flags in 0..<16 {
                let entry = Choice(name: ssid, wpa2: flags & 1 != 0, other: flags & 2 != 0,
                                   supportedBand: flags & 4 != 0, transition: true,
                                   mixedDriver: flags & 8 != 0, elements: rsn, bssid: id)!
                precondition(entry.mode == .mixed)
                precondition(entry.eligible == (flags == 13 || flags == 12))
                precondition(((try? Choice.uniqueMatch(ssid, in: [entry])) != nil) == entry.eligible)
            }
        }
    }
}

func testChoices() {
    testMixed()
    try! testSearch()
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
