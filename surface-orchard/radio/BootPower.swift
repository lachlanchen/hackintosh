import CoreWLAN
import Foundation
import IOKit.ps
import os.log

// An opt-in launchd job, independent of firmware startup. At login the
// existing user job takes over. No loop may issue a second power request.
struct BootPower {
    enum Action: Equatable { case wait, stop, request }
    enum Console { case waiting, prelogin, signedIn }
    private var first: Link?
    private var offSince: TimeInterval?
    private var publishedAt: TimeInterval?
    private var previous: TimeInterval = 0
    private var finished = false

    static func console(_ owner: uid_t?) -> Console {
        guard let uid = owner else { return .waiting }
        if uid == 0 { return .prelogin }
        // loginwindow and system services can briefly own /dev/console.
        // A temporary owner is not permission to send a power request.
        return uid < 500 ? .waiting : .signedIn
    }

    mutating func observe(_ link: Link, now: TimeInterval, console: Console, ac: Bool,
                          readiness: NativePower.Readiness) -> Action {
        guard !finished else { return .stop }
        finished = true
        guard console != .signedIn, previous <= now, now < 180, !link.active, !link.stationRejected,
              readiness != .changed, readiness != .on else { return .stop }
        previous = now
        if let first = first, !NativePower.matches(link, first) { return .stop }
        if link.native && link.validPort {
            guard link.interface != "en1" else { return .stop }
            first = link
            if publishedAt == nil { publishedAt = now }
            if readiness == .off && ac && console == .prelogin {
                if let start = offSince {
                    // Allow airportd to complete its own boot transition first.
                    if let seen = publishedAt, now - seen >= 5, now - start >= 0.5 { return .request }
                } else {
                    offSince = now
                }
            } else {
                offSince = nil
            }
        }
        finished = false
        return .wait
    }
}

#if !BOOT_POWER_TEST
@main
enum Startup {
    static let path = "/Library/Application Support/SurfaceOrchard/boot-power"

    static func consoleState() -> BootPower.Console {
        var console = stat()
        guard lstat("/dev/console", &console) == 0, (console.st_mode & S_IFMT) == S_IFCHR
            else { return .waiting }
        return BootPower.console(console.st_uid)
    }

    static func report(_ reason: String) {
        os_log("Orchard Wi-Fi boot: %{public}@ at %.1f s", type: .default,
               reason, ProcessInfo.processInfo.systemUptime)
    }

    static func onAC() -> Bool {
        guard let info = IOPSCopyPowerSourcesInfo()?.takeRetainedValue() else { return false }
        return IOPSGetProvidingPowerSourceType(info)?.takeUnretainedValue() as String? == "AC Power"
    }

    static func readiness(_ link: Link) -> (NativePower.Readiness, CWInterface?) {
        guard link.native, link.validPort, link.interface != "en1" else { return (.waiting, nil) }
        guard let build = RadioBuild.snapshot() else { return (.waiting, nil) }
        guard build.power else { return (.changed, nil) }
        let client = CWWiFiClient.shared()
        guard let names = client.interfaceNames(), !names.isEmpty else { return (.waiting, nil) }
        guard names == [link.interface] else { return (.changed, nil) }
        guard let port = client.interface(withName: link.interface),
              port.interfaceName == link.interface, port.serviceActive() else { return (.waiting, nil) }
        return (port.powerOn() ? .on : .off, port)
    }

    static func main() {
        var model = [CChar](repeating: 0, count: 64)
        var length = model.count
        guard sysctlbyname("hw.model", &model, &length, nil, 0) == 0,
              String(cString: model) == "MacBookPro16,3" else { exit(77) }
        if CommandLine.arguments.dropFirst() == ["--inspect"] {
            let link = Link.read()
            let state = readiness(link).0
            print("Native:", link.native, "link:", link.active, "power:", state,
                  "console:", consoleState(), "AC:", onAC(), "no request")
            if state != .on && state != .off { exit(77) }
            return
        }
        guard CommandLine.arguments == [path], getppid() == 1, getuid() == 0, geteuid() == 0 else { exit(77) }
        report("waiting for native station")
        var policy = BootPower()
        var seen = false
        // Also bound time inside a blocking CoreWLAN call. No KeepAlive.
        alarm(185)
        for _ in 0..<360 {
            guard consoleState() != .signedIn else { report("handed off to login"); return }
            let action: BootPower.Action = autoreleasepool {
                let link = Link.read()
                if !seen && link.native && link.validPort {
                    seen = true
                    report("station published")
                }
                let state = readiness(link).0
                let step = policy.observe(link, now: ProcessInfo.processInfo.systemUptime,
                                          console: consoleState(), ac: state == .off && onAC(), readiness: state)
                if step == .stop {
                    report(link.active || state == .on ? "already on" : "handoff or changed station")
                }
                guard step == .request else { return step }
                let (check, port) = readiness(link)
                guard check == .off, let port = port, onAC(), NativePower.matches(Link.read(), link),
                      !port.powerOn(), consoleState() == .prelogin, ProcessInfo.processInfo.systemUptime < 180
                    else { report("final readiness changed"); return .stop }
                do {
                    try port.setPower(true)
                    report("requested native power once")
                } catch {
                    report("request refused; deferring to login")
                }
                return .stop
            }
            if action != .wait { return }
            Thread.sleep(forTimeInterval: 0.5)
        }
    }
}
#endif
