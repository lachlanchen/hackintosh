import AppKit
import CoreLocation
import CoreWLAN

private final class NetworkNameCell: NSComboBoxCell {
    override func setUpFieldEditorAttributes(_ textObj: NSText) -> NSText {
        let field = super.setUpFieldEditorAttributes(textObj)
        // SSIDs are bytes. Do not turn an ASCII apostrophe into a different
        // network name, or replace two consecutive hyphens with one glyph.
        if let editor = field as? NSTextView {
            editor.isAutomaticQuoteSubstitutionEnabled = false
            editor.isAutomaticDashSubstitutionEnabled = false
            editor.isAutomaticTextReplacementEnabled = false
            editor.isAutomaticSpellingCorrectionEnabled = false
            editor.isAutomaticTextCompletionEnabled = false
        }
        return field
    }
}

private final class Hotspot: NSObject, NSApplicationDelegate, NSWindowDelegate, CLLocationManagerDelegate {
    private lazy var location = CLLocationManager()
    private let worker = DispatchQueue(label: "art.lazying.hotspot")
    private let window = NSWindow(contentRect: NSRect(x: 0, y: 0, width: 426, height: 256),
                                  styleMask: [.titled, .closable], backing: .buffered, defer: false)
    private let networks = NSComboBox(frame: NSRect(x: 115, y: 163, width: 289, height: 26))
    private let password = NSSecureTextField(frame: NSRect(x: 115, y: 126, width: 288, height: 24))
    private let status = NSTextField(wrappingLabelWithString: "")
    private let scan = NSButton(title: "Find Networks", target: nil, action: nil)
    private let join = NSButton(title: "Join", target: nil, action: nil)
    private let spinner = NSProgressIndicator(frame: NSRect(x: 22, y: 26, width: 16, height: 16))
    private enum Intent { case find, checkPassword, join }
    private var pendingPermission: Intent?
    private var busy = false
    private var request = UUID()

    func applicationDidFinishLaunching(_ notification: Notification) {
        prepareWindow()
        location.delegate = self
        NSWorkspace.shared.notificationCenter.addObserver(self, selector: #selector(clear),
            name: NSWorkspace.willSleepNotification, object: nil)
        NSWorkspace.shared.notificationCenter.addObserver(self, selector: #selector(clear),
            name: NSWorkspace.sessionDidResignActiveNotification, object: nil)
        window.center()
        window.makeKeyAndOrderFront(nil)
        NSApp.activate(ignoringOtherApps: true)
        window.makeFirstResponder(networks)
    }
    private func prepareWindow() {
        window.title = "Orchard Hotspot"
        window.isReleasedWhenClosed = false
        window.isRestorable = false
        window.delegate = self
        let content = window.contentView!
        let icon = NSImageView(frame: NSRect(x: 22, y: 206, width: 28, height: 28))
        icon.image = NSImage(systemSymbolName: "personalhotspot", accessibilityDescription: nil)
        icon.contentTintColor = .controlAccentColor
        icon.imageScaling = .scaleProportionallyUpOrDown
        let title = NSTextField(labelWithString: "Join with Wi-Fi password")
        title.font = .systemFont(ofSize: 17, weight: .semibold)
        title.frame = NSRect(x: 59, y: 208, width: 336, height: 24)
        for (text, y) in [("Network", 167), ("Password", 128)] {
            let label = NSTextField(labelWithString: text)
            label.frame = NSRect(x: 20, y: y, width: 85, height: 20)
            label.alignment = .right
            content.addSubview(label)
        }
        networks.cell = NetworkNameCell(textCell: "")
        networks.isBezeled = true
        networks.isEditable = true
        networks.placeholderString = "iPhone name"
        networks.usesSingleLineMode = true
        networks.completes = false
        networks.nextKeyView = password
        password.nextKeyView = join
        networks.setAccessibilityLabel("Network")
        password.placeholderString = "Personal Hotspot password"
        password.setAccessibilityLabel("Wi-Fi password")
        password.usesSingleLineMode = true
        password.target = self
        password.action = #selector(connect)
        status.frame = NSRect(x: 21, y: 63, width: 384, height: 48)
        status.font = .systemFont(ofSize: 12)
        status.textColor = .secondaryLabelColor
        scan.frame = NSRect(x: 172, y: 15, width: 143, height: 33)
        scan.target = self
        scan.action = #selector(find)
        join.frame = NSRect(x: 311, y: 15, width: 99, height: 33)
        join.target = self
        join.action = #selector(connect)
        spinner.style = .spinning
        spinner.controlSize = .small
        spinner.isDisplayedWhenStopped = false
        for view in [icon, title, networks, password, status, spinner, scan, join] as [NSView] {
            content.addSubview(view)
        }
        let menu = NSMenu()
        let app = NSMenu()
        app.addItem(withTitle: "Quit Orchard Hotspot", action: #selector(NSApplication.terminate(_:)), keyEquivalent: "q")
        menu.addItem(withTitle: "Orchard Hotspot", action: nil, keyEquivalent: "").submenu = app
        let edit = NSMenu(title: "Edit")
        edit.addItem(withTitle: "Paste", action: #selector(NSText.paste(_:)), keyEquivalent: "v")
        edit.addItem(withTitle: "Select All", action: #selector(NSText.selectAll(_:)), keyEquivalent: "a")
        menu.addItem(withTitle: "Edit", action: nil, keyEquivalent: "").submenu = edit
        NSApp.mainMenu = menu
        update("Manual Wi-Fi connection. For password-free Instant Hotspot, use the Apple Wi-Fi menu.")
    }

    @objc private func clear() {
        pendingPermission = nil
        request = UUID()
        if let sheet = window.attachedSheet { window.endSheet(sheet, returnCode: .cancel) }
        window.endEditing(for: nil)
        password.stringValue = ""
        if busy { update(Issue.cancelled.rawValue) }
    }
    func windowWillClose(_ notification: Notification) { clear() }
    func applicationShouldTerminateAfterLastWindowClosed(_ sender: NSApplication) -> Bool { true }
    private var authorized: Bool {
        location.authorizationStatus == .authorizedAlways
    }
    private func update(_ text: String, busy: Bool = false, finding: Bool = false) {
        self.busy = busy
        networks.isEnabled = !busy || finding
        join.isEnabled = !busy
        password.isEnabled = !busy || finding
        scan.isEnabled = !busy
        join.keyEquivalent = join.isEnabled ? "\r" : ""
        status.stringValue = text
        if busy { spinner.startAnimation(nil) } else { spinner.stopAnimation(nil) }
    }
    func locationManagerDidChangeAuthorization(_ manager: CLLocationManager) {
        guard let pending = pendingPermission, manager.authorizationStatus != .notDetermined else { return }
        pendingPermission = nil
        // A permission prompt can outlive an edit. Never resume a Join
        // with different text; recheck the named network first.
        browse(pending == .find ? .find : .checkPassword)
    }
    private func permitted(_ intent: Intent) -> Bool {
        if location.authorizationStatus == .notDetermined {
            update("macOS requires Location access for Wi-Fi names.")
            pendingPermission = intent
            location.requestWhenInUseAuthorization()
            return false
        }
        guard authorized else { clear(); update(Issue.redacted.rawValue); return false }
        return true
    }
    @objc private func find() {
        browse(.find)
    }
    private func browse(_ intent: Intent) {
        guard !busy, permitted(intent) else { return }
        request = UUID()
        let id = request
        let name = Data(networks.stringValue.utf8)
        replaceNetworks([])
        update("Looking for Wi-Fi networks…", busy: true, finding: true)
        worker.async {
            do {
                guard let start = Station.read() else { throw Issue.station }
                let choices = try HotspotSearch.find(name, current: {
                    DispatchQueue.main.sync {
                        self.request == id && self.window.isVisible && self.authorized &&
                            Data(self.networks.stringValue.utf8) == name
                    }
                }, scan: { try start.station.scan(for: .browse) }).map { $0.0 }
                let current = Station.read()
                try start.station.check(current, for: .browse)
                DispatchQueue.main.async {
                    guard self.request == id, self.window.isVisible else { return }
                    guard self.authorized else { self.clear(); self.update(Issue.redacted.rawValue); return }
                    self.show(choices, active: current?.active == true, checkPassword: intent == .checkPassword)
                }
            } catch { self.failure(error, id) }
        }
    }
    private func replaceNetworks(_ list: [String]) {
        let typed = networks.stringValue
        networks.removeAllItems()
        networks.addItems(withObjectValues: list)
        if !networks.stringValue.utf8.elementsEqual(typed.utf8) { networks.stringValue = typed }
    }
    private func show(_ choices: [Choice], active: Bool, checkPassword: Bool = false) {
        let list = Choice.titles(choices)
        replaceNetworks(list)
        // The phone can be absent or incompatible even if other networks
        // are usable. Check the name as edited during this scan, not before it.
        let typed = Data(networks.stringValue.utf8)
        if !typed.isEmpty {
            do {
                let index = try Choice.uniqueMatch(typed, in: choices)
                if checkPassword {
                    let pending = choices[index].mode == .mixedPending
                    let hint = pending ? "WPA2/WPA3. Compatibility is checked during Join." : "Matching network found."
                    update(hint + (password.stringValue.isEmpty
                        ? " Enter the iPhone Wi-Fi password." : " Ready to join."))
                    if password.stringValue.isEmpty { window.makeFirstResponder(password) }
                    return
                }
                if choices[index].mode == .mixedPending {
                    update("WPA2/WPA3 found. The driver will check compatibility during Join.")
                    return
                }
                let mode = choices[index].mode == .mixed ? "WPA2/WPA3" : "WPA2"
                update(active ? "Matching \(mode) network found. Join will ask before switching Wi-Fi."
                              : "Matching \(mode) network found. Not connected yet.")
            } catch { update(Issue.description(error)) }
            return
        }
        if choices.isEmpty { update(Issue.missing.rawValue) }
        else if list.isEmpty { update("No unique WPA2 network. Try Maximize Compatibility on the iPhone.") }
        else if active { update("Wi-Fi is connected. Join will ask before switching networks.") }
        else { update("Showing WPA2 networks with unique names.") }
    }
    @objc private func connect() {
        guard !busy else { return }
        let name = Data(networks.stringValue.utf8)
        guard Choice.validName(name) else {
            update(Issue.name.rawValue)
            window.makeFirstResponder(networks)
            return
        }
        let secret = password.stringValue
        if secret.isEmpty {
            // Browse only: no directed search, disassociation or empty-password attempt.
            browse(.checkPassword)
            return
        }
        guard Choice.validPassword(secret) else {
            update(Issue.password.rawValue)
            window.makeFirstResponder(password)
            return
        }
        guard permitted(.join) else { return }
        guard let current = Station.read() else { clear(); update(Issue.station.rawValue); return }
        clear()
        let id = request
        let start = current.station
        guard current.active else {
            submit(id, start, name, secret, nil)
            return
        }
        update("Checking the hotspot and backup connection…", busy: true)
        worker.async {
            do {
                let plan = try start.prepareSwitch(to: name) {
                    DispatchQueue.main.sync { self.request == id && self.window.isVisible && self.authorized }
                }
                DispatchQueue.main.async {
                    guard self.request == id else { return }
                    guard self.window.isVisible, self.authorized else {
                        self.update(Issue.cancelled.rawValue)
                        return
                    }
                    let alert = NSAlert()
                    alert.messageText = "Switch Wi-Fi networks?"
                    alert.informativeText = plan.mode == .mixedPending
                        ? "The Surface will leave Wi-Fi before the driver can confirm hotspot compatibility. Wi-Fi may stay disconnected. The backup adapter will stay connected."
                        : "The Surface will leave the current Wi-Fi network to join the selected hotspot. The backup adapter will stay connected."
                    alert.addButton(withTitle: "Cancel")
                    alert.addButton(withTitle: "Switch")
                    self.update("Waiting for confirmation…", busy: true)
                    alert.beginSheetModal(for: self.window) { response in
                        guard self.request == id else { return }
                        guard response == .alertSecondButtonReturn else {
                            self.update(Issue.cancelled.rawValue)
                            return
                        }
                        self.submit(id, start, name, secret, plan)
                    }
                    DispatchQueue.main.asyncAfter(deadline: .now() + 30) { [weak alert] in
                        if let sheet = alert?.window, self.window.attachedSheet === sheet {
                            self.window.endSheet(sheet, returnCode: .cancel)
                        }
                    }
                }
            } catch { self.failure(error, id) }
        }
    }
    private func submit(_ id: UUID, _ start: Station, _ name: Data, _ secret: String, _ plan: HotspotSwitch?) {
        update("Joining Wi-Fi…", busy: true)
        worker.async {
            do {
                let target = try start.join(name, password: secret, switching: plan) {
                    DispatchQueue.main.sync { self.request == id && self.window.isVisible && self.authorized }
                }
                DispatchQueue.main.async {
                    if self.request == id { self.update("Checking the Wi-Fi link and IP address…", busy: true) }
                }
                try start.verify(target)
                DispatchQueue.main.async {
                    if self.request == id { self.update("Connected with IPv4. Internet access not tested.") }
                }
            } catch { self.failure(error, id) }
        }
    }
    private func failure(_ error: Error, _ id: UUID) {
        let message = Issue.description(error)
        DispatchQueue.main.async { if self.request == id { self.update(message) } }
    }

#if HOTSPOT_TEST
    func testFields() {
        prepareWindow()
        precondition(!window.isVisible && networks.isEnabled && networks.isEditable)
        precondition(password.isEnabled && password.isEditable && join.isEnabled)
        precondition(window.makeFirstResponder(networks))
        guard let nameEditor = networks.currentEditor() as? NSTextView else { fatalError() }
        precondition(!nameEditor.isAutomaticQuoteSubstitutionEnabled &&
                     !nameEditor.isAutomaticDashSubstitutionEnabled &&
                     !nameEditor.isAutomaticTextReplacementEnabled &&
                     !nameEditor.isAutomaticSpellingCorrectionEnabled &&
                     !nameEditor.isAutomaticTextCompletionEnabled)
        let exact = "Test's--phone"
        nameEditor.insertText(exact, replacementRange: NSRange(location: 0, length: 0))
        window.endEditing(for: networks)
        precondition(networks.stringValue.utf8.elementsEqual(exact.utf8))
        networks.stringValue = ""
        for (field, sample) in [(networks as NSTextField, "Test phone"), (password as NSTextField, "Example123")] {
            precondition(window.makeFirstResponder(field))
            guard let editor = window.fieldEditor(true, for: field) as? NSTextView else { fatalError() }
            editor.insertText(sample, replacementRange: NSRange(location: 0, length: 0))
            precondition(field.stringValue == sample)
            window.endEditing(for: field)
        }
        update("Finding", busy: true, finding: true)
        precondition(networks.isEnabled && password.isEnabled && !join.isEnabled && !scan.isEnabled)
        precondition(window.makeFirstResponder(password))
        guard let editor = password.currentEditor() as? NSTextView else { fatalError() }
        editor.setSelectedRange(NSRange(location: 3, length: 0))
        let other = Choice(name: Data("Other".utf8), wpa2: true, other: false, supportedBand: true)!
        let phone = Choice(name: Data("Test phone".utf8), wpa2: true, other: false, supportedBand: true)!
        let mixed = Choice(name: phone.name, wpa2: true, other: false, supportedBand: true, transition: true)!
        show([other], active: true)
        precondition(status.stringValue == Issue.missing.rawValue && networks.numberOfItems == 1)
        replaceNetworks([])
        precondition(networks.numberOfItems == 0 && networks.stringValue == phone.title)
        show([other, mixed], active: true)
        precondition(status.stringValue == Issue.mixed.rawValue && networks.numberOfItems == 1)
        let pending = Choice(name: phone.name, wpa2: true, other: false, supportedBand: true,
                             transition: true, mixedDriver: true, bssid: "02:01:02:03:04:05")!
        show([pending], active: true)
        precondition(status.stringValue.contains("during Join") && networks.numberOfItems == 1)
        precondition(password.currentEditor() === editor && editor.selectedRange().location == 3)
        show([pending, phone], active: true)
        precondition(status.stringValue == Issue.ambiguous.rawValue && networks.numberOfItems == 0)
        show([other, mixed, phone], active: false)
        precondition(status.stringValue == Issue.ambiguous.rawValue && networks.numberOfItems == 1)
        show([phone], active: true)
        precondition(status.stringValue.contains("ask before switching"))
        show([phone], active: false)
        precondition(status.stringValue.contains("Not connected yet."))
        precondition(networks.stringValue == "Test phone" && password.stringValue == "Example123")
        precondition(password.currentEditor() === editor && editor.selectedRange().location == 3)
        window.endEditing(for: password)
        precondition(networks.numberOfItems == 1 && join.isEnabled)
        networks.stringValue = ""
        show([other], active: true)
        precondition(status.stringValue.contains("ask before switching") && networks.stringValue.isEmpty)
        update("Pending", busy: true)
        precondition(!networks.isEnabled && !join.isEnabled && !password.isEnabled)
        update("Done")
        let old = request
        clear()
        precondition(request != old)
        precondition(networks.isEnabled && password.isEnabled && password.stringValue.isEmpty)
        precondition(!window.isVisible && pendingPermission == nil)
        networks.stringValue = phone.title
        show([mixed], active: true, checkPassword: true)
        precondition(status.stringValue == Issue.mixed.rawValue && password.stringValue.isEmpty)
        show([pending, phone], active: true, checkPassword: true)
        precondition(status.stringValue == Issue.ambiguous.rawValue)
        show([pending], active: true, checkPassword: true)
        precondition(status.stringValue.contains("during Join") && status.stringValue.contains("password"))
        guard let field = password.currentEditor() as? NSTextView else { fatalError() }
        field.insertText("TestTest1", replacementRange: NSRange(location: 0, length: 0))
        precondition(password.stringValue == "TestTest1")
        show([phone], active: false, checkPassword: true)
        precondition(status.stringValue.contains("Ready to join") && password.stringValue == "TestTest1")
        let stale = request
        update("Checking", busy: true, finding: true)
        pendingPermission = .join
        clear()
        failure(Issue.password, stale)
        RunLoop.main.run(until: Date(timeIntervalSinceNow: 0.05))
        precondition(!busy && password.isEnabled && join.isEnabled && scan.isEnabled)
        precondition(status.stringValue == Issue.cancelled.rawValue && password.stringValue.isEmpty)
        precondition(request != stale && pendingPermission == nil)
    }
#endif
}

guard getuid() != 0, geteuid() == getuid() else { exit(77) }
#if HOTSPOT_TEST
NSApplication.shared.setActivationPolicy(.prohibited)
private let testController = Hotspot()
testController.testFields()
testChoices()
print("Hotspot: editable secure fields, validation and link checks passed. No radio request.")
#else
if CommandLine.arguments == [CommandLine.arguments[0], "--compatibility"] {
    do {
        guard let first = Station.read() else { throw Issue.station }
        let wifi = try first.station.interface(for: .browse)
        let enabled = Station.transitionDriver()
        let cache = wifi.cachedScanResults() ?? []
        let mixed = cache.filter { $0.supportsSecurity(.wpa3Transition) }
        let personal = mixed.filter { $0.supportsSecurity(.wpa2Personal) }
        let matched = personal.filter { Choice.compatible($0.informationElementData) }
        guard let last = Station.read(), first.station == last.station, first.active == last.active else {
            throw Issue.changed
        }
        print("Mixed advertisement parser:", enabled ? "available" : "not confirmed")
        print("Cached records:", cache.count, "mixed:", mixed.count, "also WPA2:", personal.count)
        print("Matching elements:", matched.count, "unavailable:", personal.filter { $0.informationElementData == nil }.count)
        print("No scan, network names, connection attempt or phone identification.")
        exit(0)
    } catch { print("Station not ready or changed."); exit(77) }
}
if CommandLine.arguments == [CommandLine.arguments[0], "--probe"] {
    guard let current = Station.read() else { print("Station unavailable"); exit(77) }
    do {
        _ = try current.station.interface(for: .browse)
        _ = try current.station.interface(for: .join)
    } catch Issue.active {
        print("Active link; switching requires confirmation. Backup route:", current.station.backupReady())
        print("No scan, disconnection or join.")
        exit(0)
    } catch { print("Station not ready"); exit(77) }
    print("Native station ready. No scan, password or association.")
    exit(0)
}
guard CommandLine.arguments.count == 1 else { exit(2) }
let application = NSApplication.shared
private let delegate = Hotspot()
application.setActivationPolicy(.regular)
application.delegate = delegate
application.run()
#endif
