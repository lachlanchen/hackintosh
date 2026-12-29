import Foundation
import IOKit.ps
import SystemConfiguration

extension NativeBoot {
#if ORCHARD_EARLY_USB
    static let bootName = "native-boot"
    static let pendingPath = root + ".early-usb-pending"
#else
    static let bootName = "normal-boot"
    static let pendingPath = root + ".early-station-pending"
#endif

    static var now: TimeInterval { ProcessInfo.processInfo.systemUptime }

    static func powerBlock(_ early: Bool) -> StationWindow.Block? {
        guard EarlyStation.allowed(EarlyStation.console(), early: early) else { return .console }
        guard let src = IOPSCopyPowerSourcesInfo()?.takeRetainedValue(),
              IOPSGetProvidingPowerSourceType(src)?.takeUnretainedValue() as String? == "AC Power"
              else { return .power }
        return nil
    }

    static func readiness(_ early: Bool, beforeClaim: Bool) throws -> StationWindow.Block? {
        if beforeClaim, let cause = powerBlock(early) { return cause }
        guard platform() else { return .platform }
        guard let store = SCDynamicStoreCreate(nil, "OrchardStation" as CFString, nil, nil)
              else { return .configuration }
#if ORCHARD_EARLY_USB
        guard EarlyStation.backup(
            ipv4: SCDynamicStoreCopyValue(store, "State:/Network/Global/IPv4" as CFString) as? Node,
            link: SCDynamicStoreCopyValue(store, "State:/Network/Interface/en1/Link" as CFString) as? Node)
            else { return .route }
#if !ORCHARD_DIRECT
        guard try nodes("-k", "orchard,normal-station").isEmpty else { return .profile }
#endif
#else
        _ = store
#endif
#if ORCHARD_REGISTRY
        let sample: StationRegistry
        do { sample = try StationRegistry() }
        catch StationRegistry.Failure.changed { return .registryChanged }
        func rows(_ name: String) throws -> [Node] { sample[name] }
#else
        func rows(_ name: String) throws -> [Node] { try nodes("-c", name) }
#endif
#if ORCHARD_EARLY_USB
        if EarlyStation.console() == 0,
           try !EarlyStation.workCover(rows("SurfaceTypeCoverHIDEventDriver")) { return .cover }
#endif
        guard try rows("IntelAccelerator").count == 1 else { return .accelerator }
        guard try rows("IOMapper").isEmpty else { return .mapper }
#if ORCHARD_DIRECT
        guard !sample.lab, sample.normal == (StationBoot.marker == "orchard,normal-station")
            else { return .profile }
#else
        guard try nodes("-k", "orchard,lab-trial").isEmpty else { return .profile }
#endif
        guard try rows("OrchardFrontVideoClient").isEmpty else { return .cameraClient }
        guard try StationBoot.cameraIdle(rows("OrchardFrontVideo")) else { return .cameraState }
        guard try StationBoot.media(rows("IOUSBHostDevice")) else { return .media }
        try files()
        return powerBlock(early)
    }

    static func firstOwner(_ early: Bool, deadline: TimeInterval) throws -> StationBoot.Owner {
        var probe = EarlyStation.Preclaim()
        return try StationWindow.preclaim(deadline: deadline, now: { now }, pause: { sleep(1) },
            ready: { try readiness(early, beforeClaim: true) }, owner: {
#if ORCHARD_DIRECT
                let views = try StationOwner()
                return try probe.observe(pci: views.pci, gates: views.gates, controllers: views.controllers)
#else
                try probe.observe(pci: nodes("-k", "orchard,native-wifi-trial", 2),
                                  gates: nodes("-c", "OrchardNativeGate"),
                                  controllers: nodes("-c", "MarvellW8897Controller"))
#endif
            }, note: { EarlyStation.log("waiting before claim: " + $0.rawValue) })
    }

    static func checkWindow(_ early: Bool, deadline: TimeInterval, expected: StationBoot.Owner) throws -> Bool {
        let attached = expected.controller != nil
        let phase = attached ? "before firmware" : "before attachment"
        let waited = try StationWindow.settle(expected, deadline: deadline, now: { now }, pause: { sleep(1) },
            ready: { try readiness(early, beforeClaim: false) },
            owner: { try inspect(attached: attached) },
            note: { EarlyStation.log("waiting " + phase + ": " + $0.rawValue) })
        if waited { EarlyStation.log("stable " + phase) }
        return waited
    }
}
