import Foundation

// Observe a single boot attempt. Missing samples may settle, but an actual
// policy disagreement or I/O failure must not be retried.
enum StationWindow {
    typealias Owner = StationBoot.Owner
    enum Block: String, Error, CaseIterable {
        case power, console, configuration, registryChanged, route, platform, accelerator, mapper
        case profile, cover, cameraClient, cameraState, media, deadline

        var transient: Bool {
            switch self {
            case .power, .console, .configuration, .registryChanged: return true
            default: return false
            }
        }
    }

    // Do not forget an observed gate across a gap in power. The registry
    // reader additionally pins the PCI node while the gate first appears.
    static func preclaim(deadline: TimeInterval, now: () -> TimeInterval, pause: () -> Void,
                         ready: () throws -> Block?, owner: () throws -> Owner?,
                         note: (Block) -> Void) throws -> Owner {
        var prior: Owner?
        var last: Block?
        var consecutive = false
        for i in 0...180 {
            if i != 0 { pause() }
            guard now() < deadline else { break }
            if let block = try ready() {
                if block != last { note(block) }
                last = block
                consecutive = false
                continue
            }
            last = nil
            let observed = try owner()
            guard now() < deadline else { break }
            if let previous = prior, previous != observed { throw StationBoot.Rejected.changed }
            if let sample = observed {
                guard sample.controller == nil else { throw StationBoot.Rejected.changed }
                if consecutive { return sample }
                prior = sample
                consecutive = true
            }
        }
        throw Block.deadline
    }

    @discardableResult
    static func settle(_ expected: Owner, deadline: TimeInterval, now: () -> TimeInterval,
                       pause: () -> Void, ready: () throws -> Block?, owner: () throws -> Owner,
                       note: (Block) -> Void) throws -> Bool {
#if ORCHARD_SNAPSHOT
        let began = now()
        let normal = min(deadline, began + 30)
        var end = normal
        var registryOnly = true
#else
        let end = min(deadline, now() + 30)
#endif
        var waited = false, consecutive = false
        var last: Block?
        for i in 0...30 {
            if i != 0 { pause() }
            guard now() < end else { break }
            let block = try ready()
            if let block = block, !block.transient { throw block }
#if ORCHARD_SNAPSHOT
            // Allow a slow, changing I/O registry one extra window. Never
            // renew it, extend the boot deadline or relax other prerequisites.
            if let block = block {
                registryOnly = registryOnly && block == .registryChanged
                end = registryOnly ? min(deadline, began + 60) : normal
                guard now() < end else { break }
            }
#endif
            guard try owner() == expected else { throw StationBoot.Rejected.changed }
            guard now() < end else { break }
            if let block = block {
                if block != last { note(block) }
                last = block
                waited = true
                consecutive = false
            } else if !waited || consecutive {
                return waited
            } else {
                last = nil
                consecutive = true
            }
        }
        throw Block.deadline
    }
}
