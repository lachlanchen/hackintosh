import AppKit
import Darwin

enum AppleSharing {
    private static let location = URL(fileURLWithPath:
        "/System/Library/CoreServices/Finder.app/Contents/Applications/AirDrop.app")
    static let finder: URL? = Bundle(url: location)?.bundleIdentifier == "com.apple.finder.Open-AirDrop"
        ? location : nil

    static func peerName(_ name: String) -> Bool {
        guard name.hasPrefix("awdl"), let index = Int32(name.dropFirst(4)), index >= 0 else { return false }
        return name == "awdl" + String(index)
    }

    // A BSD name can rule out a missing interface, not establish an AirDrop link.
    static func peerStatus() -> String {
        var head: UnsafeMutablePointer<ifaddrs>?
        guard getifaddrs(&head) == 0, let first = head else { return "Peer Wi-Fi status unknown" }
        defer { freeifaddrs(first) }
        var next = head
        while let record = next {
            let entry = record.pointee
            if let name = entry.ifa_name, peerName(String(cString: name)) {
                return "Peer interface present, link unverified"
            }
            next = entry.ifa_next
        }
        return "Peer Wi-Fi not detected"
    }

}
