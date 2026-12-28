import CoreWLAN
import Foundation
import IOKit.ps

// An opt-in launchd job, independent of firmware startup. At login the
// existing user job takes over. No loop may issue a second power request.
struct BootPower {
    enum Action: Equatable { case wait, stop, request }
    private var first: Link?
    private var offSince: TimeInterval?
    private var previous: TimeInterval = 0
    private var finished = false

    mutating func observe(_ link: Link, now: TimeInterval, allowed: Bool,
                          readiness: NativePower.Readiness) -> Action {
        guard !finished else { return .stop }
        finished = true
        guard allowed, previous <= now, now < 180, !link.active, !link.stationRejected,
              readiness != .changed, readiness != .on else { return .stop }
        previous = now
        if let first = first, !NativePower.matches(link, first) { return .stop }
        if link.native && link.validPort {
            guard link.interface != "en1" else { return .stop }
            first = link
            if readiness == .off {
                if let start = offSince {
                    if now - start >= 0.5 { return .request }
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

    static func prelogin() -> Bool {
        var console = stat()
        return lstat("/dev/console", &console) == 0 && console.st_uid == 0 &&
            (console.st_mode & S_IFMT) == S_IFCHR && ProcessInfo.processInfo.systemUptime < 180
    }

    static func onAC() -> Bool {
        guard let info = IOPSCopyPowerSourcesInfo()?.takeRetainedValue() else { return false }
        return IOPSGetProvidingPowerSourceType(info)?.takeUnretainedValue() as String? == "AC Power"
    }

    static func readiness(_ link: Link) -> (NativePower.Readiness, CWInterface?) {
        guard link.native, link.validPort, link.interface != "en1" else { return (.waiting, nil) }
        guard RadioBuild.loginPowerSupported() else { return (.changed, nil) }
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
                  "prelogin:", prelogin(), "AC:", onAC(), "no request")
            if state != .on && state != .off { exit(77) }
            return
        }
        guard CommandLine.arguments == [path], getppid() == 1, getuid() == 0, geteuid() == 0,
              prelogin() else { exit(77) }
        var policy = BootPower()
        // Also bound time inside a blocking CoreWLAN call. No KeepAlive.
        alarm(185)
        for _ in 0..<360 {
            guard prelogin() else { return }
            let action: BootPower.Action = autoreleasepool {
                let link = Link.read()
                let state = readiness(link).0
                let step = policy.observe(link, now: ProcessInfo.processInfo.systemUptime,
                                          allowed: prelogin(), readiness: state)
                guard step == .request else { return step }
                let (check, port) = readiness(link)
                guard check == .off, let port = port, onAC(), NativePower.matches(Link.read(), link),
                      !port.powerOn(), prelogin() else { return .stop }
                do {
                    try port.setPower(true)
                    NSLog("Orchard boot: requested native Wi-Fi power once")
                } catch {
                    NSLog("Orchard boot: Wi-Fi request refused; deferring to login")
                }
                return .stop
            }
            if action != .wait { return }
            Thread.sleep(forTimeInterval: 0.5)
        }
    }
}
#endif
