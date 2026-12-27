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
        var iterator: io_iterator_t = 0
        guard IORegistryCreateIterator(kIOMainPortDefault, kIOServicePlane,
                                       IOOptionBits(kIORegistryIterateRecursively), &iterator) == KERN_SUCCESS,
              iterator != 0 else { throw Failure.registry }
        defer { IOObjectRelease(iterator) }
        while true {
            let entry = IOIteratorNext(iterator)
            if entry == 0 { break }
            defer { IOObjectRelease(entry) }
            for kind in Self.kinds where IOObjectConformsTo(entry, kind) != 0 {
                var id: UInt64 = 0
                var props: Unmanaged<CFMutableDictionary>?
                guard IORegistryEntryGetRegistryEntryID(entry, &id) == KERN_SUCCESS, id != 0,
                      IORegistryEntryCreateCFProperties(entry, &props, kCFAllocatorDefault, 0) == KERN_SUCCESS,
                      var row = props?.takeRetainedValue() as? Node else { throw Failure.registry }
                row["IORegistryEntryID"] = id
                rows[kind, default: []].append(row)
            }
        }
        guard IOIteratorIsValid(iterator) != 0 else { throw Failure.changed }
    }
}
