import Foundation
import IOKit

// One IOService-plane traversal per readiness sample. A class match API
// alone can omit an unregistered client. Never cache entries across samples.
struct StationRegistry {
    typealias Node = [String: Any]
    enum Failure: Error { case registry, changed }
    static let kinds = ["IntelAccelerator", "IOMapper", "OrchardFrontVideoClient",
                        "OrchardFrontVideo", "IOUSBHostDevice", "SurfaceTypeCoverHIDEventDriver"]
    private var rows: [String: [Node]] = [:]

    subscript(kind: String) -> [Node] {
        precondition(Self.kinds.contains(kind))
        return rows[kind] ?? []
    }

    init() throws {
#if ORCHARD_DIRECT
        do {
            var primary = 0
            try StationOwner.walk { entry in
                if StationOwner.has(entry, StationOwner.key) { primary += 1 }
                if StationOwner.has(entry, "orchard,lab-trial") { lab = true }
                if StationOwner.has(entry, "orchard,normal-station") { normal = true }
                for kind in Self.kinds where IOObjectConformsTo(entry, kind) != 0 {
                    rows[kind, default: []].append(try StationOwner.row(entry))
                }
            }
            // A missing primary marker cannot establish absence of other markers.
            guard primary == 1 else { throw Failure.registry }
        } catch StationOwner.Failure.changed { throw Failure.changed }
#else
        var iterator: io_iterator_t = 0
        guard IORegistryCreateIterator(kIOMainPortDefault, kIOServicePlane,
                                       IOOptionBits(kIORegistryIterateRecursively), &iterator) == KERN_SUCCESS,
              iterator != 0 else { throw Failure.registry }
        defer { IOObjectRelease(iterator) }
#if ORCHARD_SNAPSHOT
        // Keep the fragile iterator walk short. IOIteratorNext returns
        // retained entries. Discard the entire sample if traversal changed;
        // classify only after the walk, without dropping unregistered clients.
        var entries: [io_registry_entry_t] = []
        defer { for entry in entries { IOObjectRelease(entry) } }
        while true {
            let entry = IOIteratorNext(iterator)
            if entry == 0 { break }
            entries.append(entry)
            guard entries.count <= 4096 else { throw Failure.registry }
        }
        guard !entries.isEmpty, IOIteratorIsValid(iterator) != 0 else { throw Failure.changed }
        var snapshot = entries.makeIterator()
#endif
        while true {
#if ORCHARD_SNAPSHOT
            guard let entry = snapshot.next() else { break }
#else
            let entry = IOIteratorNext(iterator)
            if entry == 0 { break }
            defer { IOObjectRelease(entry) }
#endif
            for kind in Self.kinds where IOObjectConformsTo(entry, kind) != 0 {
                var id: UInt64 = 0
                var props: Unmanaged<CFMutableDictionary>?
                guard IORegistryEntryGetRegistryEntryID(entry, &id) == KERN_SUCCESS, id != 0,
                      IORegistryEntryCreateCFProperties(entry, &props, kCFAllocatorDefault, 0) == KERN_SUCCESS,
                      var row = props?.takeRetainedValue() as? Node else { throw Failure.registry }
                row["IORegistryEntryID"] = id
#if ORCHARD_SNAPSHOT
                guard IORegistryEntryInPlane(entry, kIOServicePlane) != 0 else { throw Failure.changed }
#endif
                rows[kind, default: []].append(row)
            }
        }
        guard IOIteratorIsValid(iterator) != 0 else { throw Failure.changed }
#endif
    }
#if ORCHARD_DIRECT
    private(set) var lab = false
    private(set) var normal = false
#endif
}
