import Foundation
import LocalAuthentication
import Security

// The menu serializes quiet and interactive operations. Never wait on this
// queue from AppKit. A canceled wake session drops both queued work and late results.
final class MenuKeychain {
    private let io = DispatchQueue(label: "art.lazying.surface-orchard.saved", qos: .utility)
    private let store = WiFiKeychain()
    private var refresh: DispatchWorkItem?

    func submit<T>(_ awake: DispatchWorkItem, latestOnly: Bool = false,
                   _ body: @escaping (WiFiKeychain) -> T, done: @escaping (T) -> Void) {
        dispatchPrecondition(condition: .onQueue(.main))
        let ticket = DispatchWorkItem {}
        if latestOnly {
            refresh?.cancel()
            refresh = ticket
        }
        io.async { [store] in
            guard !awake.isCancelled, !ticket.isCancelled else { return }
            let result = body(store)
            DispatchQueue.main.async {
                if !awake.isCancelled && !ticket.isCancelled { done(result) }
            }
        }
    }

    func cancelRefresh() {
        dispatchPrecondition(condition: .onQueue(.main))
        refresh?.cancel()
        refresh = nil
    }
}

struct WiFiKeychain {
    let service: String
    init(_ service: String = "art.lazying.surface-orchard.wifi.wpa2") { self.service = service }
    private func query(_ ssid: String? = nil) -> [String: Any] {
        var q: [String: Any] = [kSecClass as String: kSecClassGenericPassword, kSecAttrService as String: service]
        if let ssid = ssid { q[kSecAttrAccount as String] = Data(ssid.utf8).base64EncodedString() }
        return q
    }
    private func quietCopy(_ query: [String: Any], _ result: inout CFTypeRef?) -> OSStatus {
        // Existing Orchard items use the file-based login Keychain. Its access
        // dialogs predate LAContext. MenuKeychain serializes all menu operations;
        // standalone CLI checks run synchronously in their own process.
        var q = query
        let context = LAContext()
        context.interactionNotAllowed = true
        q[kSecUseAuthenticationContext as String] = context
        var allowed = DarwinBoolean(false)
        guard SecKeychainGetUserInteractionAllowed(&allowed) == errSecSuccess,
              SecKeychainSetUserInteractionAllowed(false) == errSecSuccess else { return errSecInteractionNotAllowed }
        defer { SecKeychainSetUserInteractionAllowed(allowed.boolValue) }
        return SecItemCopyMatching(q as CFDictionary, &result)
    }
    func namesIfAvailable() -> [String]? {
        var q = query()
        q[kSecReturnAttributes as String] = true
        q[kSecMatchLimit as String] = kSecMatchLimitAll
        var result: CFTypeRef?
        let status = quietCopy(q, &result)
        if status == errSecItemNotFound { return [] }
        guard status == errSecSuccess, let rows = result as? [[String: Any]] else { return nil }
        return rows.compactMap { row -> String? in
            guard let key = row[kSecAttrAccount as String] as? String, let data = Data(base64Encoded: key)
                else { return nil }
            return String(data: data, encoding: .utf8)
        }.sorted { $0.localizedStandardCompare($1) == .orderedAscending }
    }
    func names() -> [String] { namesIfAvailable() ?? [] }
    func password(_ ssid: String, interactive: Bool = true) -> Data? {
        var q = query(ssid)
        q[kSecReturnData as String] = true
        var result: CFTypeRef?
        let status = interactive ? SecItemCopyMatching(q as CFDictionary, &result) : quietCopy(q, &result)
        guard status == errSecSuccess else { return nil }
        return result as? Data
    }
    func save(_ ssid: String, _ secret: Data) -> OSStatus {
        guard (1...32).contains(ssid.utf8.count), (8...63).contains(secret.count),
              ![UInt8(0),10,13].contains(where: {secret.contains($0) || ssid.utf8.contains($0)}) else {
            return errSecParam
        }
        var item = query(ssid)
        item[kSecValueData as String] = secret
        item[kSecAttrLabel as String] = "Orchard Wi-Fi: " + ssid
        item[kSecAttrSynchronizable as String] = false
        let status = SecItemAdd(item as CFDictionary, nil)
        if status != errSecDuplicateItem { return status }
        return SecItemUpdate(query(ssid) as CFDictionary, [kSecValueData as String:secret] as CFDictionary)
    }
    func forget(_ ssid: String) -> OSStatus {
        let status = SecItemDelete(query(ssid) as CFDictionary)
        return status == errSecItemNotFound ? errSecSuccess : status
    }
}
