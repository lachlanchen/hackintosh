import Foundation
import IOKit

// Read one station ownership boundary without spawning three ioreg processes.
// Class matching alone misses services which have not yet registered.
struct StationOwner {
    typealias Node = [String: Any]
    enum Failure: Error { case registry, changed }
    static let key = "orchard,native-wifi-trial"
    static let gate = "OrchardNativeGate"
    static let controller = "MarvellW8897Controller"
    private(set) var pci: [Node] = []
    private(set) var gates: [Node] = []
    private(set) var controllers: [Node] = []

    static func row(_ entry: io_registry_entry_t) throws -> Node {
        var id: UInt64 = 0
        var properties: Unmanaged<CFMutableDictionary>?
        guard IORegistryEntryGetRegistryEntryID(entry, &id) == KERN_SUCCESS, id != 0,
              let name = IOObjectCopyClass(entry)?.takeRetainedValue(),
              IORegistryEntryCreateCFProperties(entry, &properties, kCFAllocatorDefault, 0) == KERN_SUCCESS,
              var result = properties?.takeRetainedValue() as? Node else { throw Failure.registry }
        guard IORegistryEntryInPlane(entry, kIOServicePlane) != 0 else { throw Failure.changed }
        result["IORegistryEntryID"] = id
        result["IOObjectClass"] = name as String
        result.removeValue(forKey: "IORegistryEntryChildren")
        return result
    }

    private static func tree(_ entry: io_registry_entry_t) throws -> Node {
        var result = try row(entry)
        guard result[key] != nil else { throw Failure.changed }
        var iterator: io_iterator_t = 0
        guard IORegistryEntryGetChildIterator(entry, kIOServicePlane, &iterator) == KERN_SUCCESS,
              iterator != 0 else { throw Failure.registry }
        defer { IOObjectRelease(iterator) }
        var children: [Node] = []
        while true {
            let child = IOIteratorNext(iterator)
            if child == 0 { break }
            defer { IOObjectRelease(child) }
            guard children.count < 2 else { throw Failure.changed }
            children.append(try row(child))
        }
        guard IOIteratorIsValid(iterator) != 0, IORegistryEntryInPlane(entry, kIOServicePlane) != 0
            else { throw Failure.changed }
        if !children.isEmpty { result["IORegistryEntryChildren"] = children }
        return result
    }

    init() throws {
        try Self.walk { entry in
            if Self.has(entry, Self.key) {
                guard pci.isEmpty else { throw Failure.changed }
                pci.append(try Self.tree(entry))
            }
            // Read the global views independently of the PCI subtree. Never
            // substitute one for the other when a driver attaches or departs.
            if IOObjectConformsTo(entry, Self.gate) != 0 {
                guard gates.isEmpty else { throw Failure.changed }
                gates.append(try Self.row(entry))
            }
            if IOObjectConformsTo(entry, Self.controller) != 0 {
                guard controllers.isEmpty else { throw Failure.changed }
                controllers.append(try Self.row(entry))
            }
        }
    }

    static func has(_ entry: io_registry_entry_t, _ key: String) -> Bool {
        IORegistryEntryCreateCFProperty(entry, key as CFString, kCFAllocatorDefault, 0)?.takeRetainedValue() != nil
    }

    static func walk(_ visit: (io_registry_entry_t) throws -> Void) throws {
        try capture { try pass(visit) }
    }

    // Only retry an invalidated iterator *before* observing any service.
    // An identity disagreement or a change during classification is final.
    static func capture(_ collect: () throws -> Bool) throws {
        for _ in 0..<3 {
            if try collect() { return }
        }
        throw Failure.changed
    }

    private static func pass(_ visit: (io_registry_entry_t) throws -> Void) throws -> Bool {
        var iterator: io_iterator_t = 0
        guard IORegistryCreateIterator(kIOMainPortDefault, kIOServicePlane,
                                       IOOptionBits(kIORegistryIterateRecursively), &iterator) == KERN_SUCCESS,
              iterator != 0 else { throw Failure.registry }
        defer { IOObjectRelease(iterator) }
        var entries: [io_registry_entry_t] = []
        defer { for entry in entries { IOObjectRelease(entry) } }
        while true {
            let entry = IOIteratorNext(iterator)
            if entry == 0 { break }
            entries.append(entry)
            guard entries.count <= 4096 else { throw Failure.registry }
        }
        guard IOIteratorIsValid(iterator) != 0 else { return false }
        guard !entries.isEmpty else { throw Failure.registry }
        for entry in entries { try visit(entry) }
        guard IOIteratorIsValid(iterator) != 0 else { throw Failure.changed }
        return true
    }
}
