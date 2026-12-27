import AppKit
import IOKit
import Security

private let client = "/Library/Application Support/SurfaceOrchard/Radio/marvell_fwupload"

struct Link {
    struct Port: Equatable {
        let driver: RadioBuild
        let name: String
        let entry: UInt64
    }
    var present = false
    var active = false
    var channel = 0
    var interface = ""
    var entry: UInt64 = 0
    var native = false
    var boardReadFailed = false
    var stationRejected = false
    var firstScanPending = false
    static func failedBoardRead() -> Bool {
        let service = IOServiceGetMatchingService(kIOMainPortDefault, IOServiceMatching("OrchardGP106Qualification"))
        guard service != IO_OBJECT_NULL else { return false }
        defer { IOObjectRelease(service) }
        let state = IORegistryEntryCreateCFProperty(service, "OrchardBoardState" as CFString,
                                                   kCFAllocatorDefault, 0)?.takeRetainedValue()
        return state as? String == "read-not-confirmed"
    }
    func port(_ driver: RadioBuild) -> Port? {
        driver.ready(self) ? Port(driver: driver, name: interface, entry: entry) : nil
    }
    var validPort: Bool {
        let bytes = interface.utf8
        return present && entry != 0 && (3...15).contains(bytes.count) && bytes.starts(with: "en".utf8) &&
            bytes.dropFirst(2).allSatisfy { (48...57).contains($0) }
    }

    static func read() -> Link {
        var result = Link()
        var controllers: io_iterator_t = 0
        guard IOServiceGetMatchingServices(kIOMainPortDefault, IOServiceMatching("MarvellW8897Controller"),
                                           &controllers) == KERN_SUCCESS, controllers != IO_OBJECT_NULL else { return result }
        defer { IOObjectRelease(controllers) }
        let dev = IOIteratorNext(controllers)
        guard dev != IO_OBJECT_NULL else { return result }
        defer { IOObjectRelease(dev) }
        let extra = IOIteratorNext(controllers)
        if extra != IO_OBJECT_NULL { IOObjectRelease(extra); return result }
        guard IOIteratorIsValid(controllers) != 0 else { return result }
        func property(_ object: io_registry_entry_t, _ key: String) -> Any? {
            IORegistryEntryCreateCFProperty(object, key as CFString, kCFAllocatorDefault, 0)?.takeRetainedValue()
        }
        func number(_ key: String) -> Int {
            (property(dev, key) as? NSNumber)?.intValue ?? 0
        }
        result.present = true
        if number("OrchardStationRoleResult") == 3 {
            result.stationRejected = true
            return result
        }
        guard (1...0xffff).contains(number("MarvellFirmwareBands")) else { return result }
        let status = number("IOLinkStatus")
        var stations = [String]()
        var stationReady = false
        var iterator: io_iterator_t = 0
        if IORegistryEntryGetChildIterator(dev, kIOServicePlane, &iterator) == KERN_SUCCESS {
            defer { IOObjectRelease(iterator) }
            var count = 0
            while case let child = IOIteratorNext(iterator), child != 0 {
                defer { IOObjectRelease(child) }
                if IOObjectConformsTo(child, "OrchardInfra") != 0 {
                    stations.append(property(child, "IOInterfaceName") as? String ?? "")
                } else if IOObjectConformsTo(child, "OrchardPeerPort") != 0 {
                    // The separate BSD peer must never become the Wi-Fi power target.
                    continue
                } else if IOObjectConformsTo(child, "IONetworkInterface") != 0 {
                    count += 1
                    let kind = property(child, "IOInterfaceType") as? NSNumber
                    guard IOObjectConformsTo(child, "IOEthernetInterface") != 0, kind?.intValue == 6,
                          IORegistryEntryGetRegistryEntryID(child, &result.entry) == KERN_SUCCESS else {
                        return Link(present: true)
                    }
                    result.interface = property(child, "BSD Name") as? String ?? ""
                    result.native = IOObjectConformsTo(child, "OrchardPort") != 0
                    stationReady = property(child, "OrchardStationReady") as? Bool == true
                }
            }
            if count != 1 || IOIteratorIsValid(iterator) == 0 { return Link(present: true) }
        }
        // The data port is an IOEthernetInterface subclass even when Apple
        // owns Wi-Fi. Never offer Orchard joins on that station.
        if result.native || !stations.isEmpty || property(dev, "OrchardNativeController") != nil ||
            property(dev, "OrchardNativePort") != nil {
            guard result.native, stationReady, stations == [result.interface],
                  property(dev, "OrchardNativeController") as? Bool == true,
                  property(dev, "OrchardNativePort") as? Bool == true,
                  property(dev, "OrchardNoticeError") == nil, property(dev, "OrchardStationStopped") == nil,
                  status & 1 == 1 else { return Link(present: true) }
        }
        result.active = status & 2 != 0
        result.firstScanPending = result.native && !result.active &&
            property(dev, "OrchardBootPolicy") as? String == "independent-ac-v1" &&
            property(dev, "IOPCIUseDeviceMapper") as? Bool == true &&
            number("OrchardStationRoleResult") == 1 && property(dev, "OrchardScanTotals") == nil
        result.channel = number("MarvellAssociatedChannel")
        return result
    }
}

struct Network {
    let name: String
    let protected: Bool

    static func canJoinOpen(_ name: String, rows: [Network], saved: [String]) -> Bool {
        let bytes = Data(name.utf8)
        return !rows.contains { $0.protected && Data($0.name.utf8) == bytes } &&
            !saved.contains { Data($0.utf8) == bytes }
    }

    static func stillOpen(_ name: String, visible: Bool, selectedMode: Int, field: String) -> Bool {
        visible && selectedMode == 1 && field.utf8.elementsEqual(name.utf8)
    }

    static func savedNotListed(_ names: [String], nearby: [Network]) -> [String] {
        let listed = Set(nearby.filter { $0.protected }.map { Data($0.name.utf8) })
        return names.filter { !listed.contains(Data($0.utf8)) }
    }

    static func decode(_ data: Data) -> [Network]? {
        let bytes = [UInt8](data)
        guard bytes.count == 3266, bytes[0] == 1, bytes[1] <= 96 else { return nil }
        var result = [Network]()
        for i in 0..<Int(bytes[1]) {
            let start = 2 + 34*i, length = Int(bytes[start]), flag = bytes[start+1]
            guard (1...32).contains(length), flag <= 1 else { return nil }
            let field = bytes[(start+2)..<(start+2+length)]
            guard let name = String(bytes: field, encoding: .utf8),
                  name.unicodeScalars.allSatisfy({ !CharacterSet.controlCharacters.contains($0) })
                  else { continue }
            result.append(Network(name: name, protected: flag == 1))
        }
        return result.sorted { $0.name.localizedStandardCompare($1.name) == .orderedAscending }
    }
}

final class JoinPanel: NSObject, NSWindowDelegate {
    let window = NSWindow(contentRect: NSRect(x: 0, y: 0, width: 362, height: 228),
                          styleMask: [.titled, .closable], backing: .buffered, defer: false)
    let name = NSTextField(frame: NSRect(x: 112,y: 180,width: 230,height: 24))
    let mode = NSPopUpButton(frame: NSRect(x: 110,y: 142,width: 234,height: 28), pullsDown: false)
    let secret = NSSecureTextField(frame: NSRect(x: 112,y: 104,width: 230,height: 24))
    let remember = NSButton(checkboxWithTitle: "Remember this network", target: nil, action: nil)
    let feedback = NSTextField(labelWithString: "")
    var submit: ((String, String?, Bool) -> String?)?
    override init() {
        super.init()
        window.title = "Join Wi-Fi"
        window.isReleasedWhenClosed = false
        window.collectionBehavior = [.moveToActiveSpace, .fullScreenAuxiliary]
        window.level = .floating
        window.delegate = self
        let view = window.contentView!
        mode.addItems(withTitles: ["WPA2 Personal", "Open (no password)"])
        mode.target = self; mode.action = #selector(modeChanged)
        let securityLabel = NSTextField(labelWithString: "Security")
        securityLabel.frame = NSRect(x: 16,y: 147,width: 94,height: 19)
        mode.setAccessibilityLabel("Security")
        view.addSubview(securityLabel); view.addSubview(mode)
        for (label, field) in [("Network name",name),("Password",secret)] {
            let text = NSTextField(labelWithString: label)
            text.frame = NSRect(x: 16,y: field.frame.minY+3,width: 94,height: 19)
            field.setAccessibilityLabel(label)
            view.addSubview(text); view.addSubview(field)
        }
        feedback.font = .systemFont(ofSize: 11)
        remember.frame = NSRect(x: 112,y: 76,width: 230,height: 22)
        view.addSubview(remember)
        feedback.frame = NSRect(x: 16,y: 47,width: 330,height: 22)
        view.addSubview(feedback)
        for (label, action, x, key) in [("Cancel",#selector(cancel),176,"\u{1b}"),
                                         ("Join",#selector(join),263,"\r")] {
            let b = NSButton(title: label, target: self, action: action)
            b.bezelStyle = .rounded; b.keyEquivalent = key
            b.frame = NSRect(x: x,y: 10,width: 82,height: 32)
            view.addSubview(b)
        }
        name.nextKeyView = secret
    }
    @objc func modeChanged() {
        let secured = mode.indexOfSelectedItem == 0
        secret.stringValue = ""; secret.isEnabled = secured
        remember.isEnabled = secured; remember.state = secured ? .on : .off
        feedback.stringValue = ""
    }
    func show(_ network: String?) {
        if !window.isVisible || network != nil || !name.isEditable {
            name.stringValue = network ?? ""; secret.stringValue = ""; feedback.stringValue = ""
            mode.selectItem(at: 0); modeChanged()
        }
        name.isEditable = network == nil
        mode.isEnabled = network == nil
        window.center()
        NSApp.activate(ignoringOtherApps: true)
        window.makeKeyAndOrderFront(nil); window.orderFrontRegardless()
        window.makeFirstResponder(name.stringValue.isEmpty ? name : secret)
    }
    @objc func cancel() { window.close() }
    func windowWillClose(_ notification: Notification) { secret.stringValue = "" }
    @objc func join() {
        let n = name.stringValue, p = secret.stringValue
        let secured = mode.indexOfSelectedItem == 0
        guard (1...32).contains(n.utf8.count), (!secured || (8...63).contains(p.utf8.count)),
              ![n,p].contains(where: { $0.utf8.contains(0) || $0.contains("\n") || $0.contains("\r") })
              else { feedback.stringValue = secured ? "Name: 1-32 bytes. Password: 8-63 bytes." : "Name: 1-32 bytes."; return }
        if let error = submit?(n,secured ? p : nil,remember.state == .on) { feedback.stringValue = error; return }
        window.close()
    }
}

final class Menu: NSObject, NSApplicationDelegate, NSMenuDelegate {
    private var item: NSStatusItem!
    private let menu = NSMenu(), panel = JoinPanel()
    private let pods = AirPods()
    private let testing = CommandLine.arguments.contains { $0.hasPrefix("--test-") }
    private lazy var autoJoin = AutoJoin(UserDefaults(suiteName: testing ? "test." + UUID().uuidString :
        "art.lazying.surface-orchard.wifi")!)
    private var scanPort: Link.Port?
    private var listPort: Link.Port?
    private var scanning: Bool { scanPort != nil }
    private var joining = false, note = "", networks = [Network]()
    private var lastScan = Date.distantPast
    private var lastSnapshot = Date.distantPast
    private var radio = RadioBuild.unknown
    private lazy var nativePower = NativePower(UserDefaults(suiteName: "art.lazying.surface-orchard.wifi")!)
    private var powerSupported = false
    private let keychain = MenuKeychain()
    private var menuPresented = false
    private var saved = [String]()
    private var pending: (name: String, pass: Data?, remove: Bool, port: Link.Port)?
    // Never overlap calls to the driver's single client. A command already in
    // the kernel can finish on wake, but its result must not change Keychain.
    private let commands = DispatchQueue(label: "art.lazying.surface-orchard.radio", qos: .utility)
    private var awake = DispatchWorkItem {}
    private var timer: Timer?
    private func linkState() -> Link {
        if testing { return Link(present: true, interface: "en7", entry: 42) }
        var link = Link.read()
        if radio == .fusion && !link.present { link.boardReadFailed = Link.failedBoardRead() }
        return link
    }
    private func joinable(_ link: Link) -> Bool {
        !awake.isCancelled && radio.ready(link) && !link.active && !joining && !scanning
    }
    private func later(_ delay: TimeInterval = 0, _ action: @escaping () -> Void) {
        DispatchQueue.main.asyncAfter(deadline: .now() + delay) { [awake] in
            if !awake.isCancelled { action() }
        }
    }

    private func loadRadio(wake: Bool) {
        radio = testing ? .scanList : .unknown
        powerSupported = false
        if testing { rebuild(); return }
        RadioBuild.resolveLogin(after: later) { [weak self] profile in
            guard let self = self, !self.awake.isCancelled else { return }
            self.radio = profile.radio
            self.powerSupported = profile.power
            if !wake && profile.power {
                let deadline = ProcessInfo.processInfo.systemUptime + NativePower.loginWindow
                for offset in NativePower.offsets {
                    self.later(offset) { [weak self] in
                        guard let self = self, self.powerSupported, self.radio == .nativeTrial,
                              self.nativePower.waiting, ProcessInfo.processInfo.systemUptime <= deadline else { return }
                        let link = Link.read()
                        self.icon(link)
                        self.nativePower.observe(link, until: deadline)
                    }
                }
            }
            self.rebuild()
            guard profile.background else { return }
            self.pods.schedule(wake ? 8 : 12, nativeLogin: !wake && profile.power)
            self.scheduleAutoJoin(wake ? 8 : 10)
            // Apple owns network selection. Old Orchard entries are
            // only needed when the user opens the Forget menu.
            if profile.radio != .nativeTrial || self.menuPresented { self.refreshSaved() }
        }
    }

    func applicationDidFinishLaunching(_ notification: Notification) {
        item = NSStatusBar.system.statusItem(withLength: NSStatusItem.variableLength)
        item.button?.title = " Orchard"
        item.button?.imagePosition = .imageLeading
        menu.delegate = self; menu.autoenablesItems = false
        rebuild(); item.menu = menu
        pods.notify = { [weak self] text in self?.note = text; self?.rebuild() }
        let center = NSWorkspace.shared.notificationCenter
        center.addObserver(self, selector: #selector(woke), name: NSWorkspace.didWakeNotification, object: nil)
        center.addObserver(self, selector: #selector(sleeping), name: NSWorkspace.willSleepNotification, object: nil)
        let testingChoice = CommandLine.arguments.contains("--test-choice")
        let testingSaved = CommandLine.arguments.contains("--test-saved-menu")
        loadRadio(wake: false)
        panel.submit = { [weak self] n,p,remember in
            guard let self = self, !self.testing, !self.awake.isCancelled else { return "No connection requested." }
            let link = self.linkState()
            guard let port = link.port(self.radio) else { return self.radio.title(link) }
            guard !self.joining else { return "A join is in progress." }
            guard !self.scanning else { return "Scan in progress. Try Join in a moment." }
            guard !link.active else { return "Marvell already has an active connection." }
            if let p = p { self.connect(n,Data(p.utf8),remember: remember, on: port) }
            else {
                guard Network.canJoinOpen(n,rows: self.networks,saved: self.saved) else {
                    return "This name is also protected. Select WPA2 Personal."
                }
                self.checkOpen(n, fromPanel: true)
                return "Checking saved networks..."
            }
            return nil
        }
        if !testing {
            DistributedNotificationCenter.default().addObserver(self, selector: #selector(showJoin),
                name: .init("art.lazying.surface-orchard.show-join"), object: nil)
        }
        timer = Timer.scheduledTimer(withTimeInterval: 20, repeats: true) { [weak self] _ in
            guard let self = self else { return }
            let link = self.linkState()
            self.icon(link)
        }
        timer?.tolerance = 5
        if CommandLine.arguments.contains("--test-radio-menu") {
            saved = ["Remembered"]
            radio = .compute
            rebuild()
            precondition(menu.items.first?.title == "GPU test: built-in Wi-Fi off")
            precondition(!menu.items.contains { $0.title == "Remembered" || $0.action == #selector(showJoin)
                || $0.action == #selector(scan) || $0.action == #selector(joinSaved(_:)) })
            precondition(item.button?.image != nil)
            radio = .fusion
            rebuild()
            precondition(menu.items.first?.title == "Test boot: Wi-Fi station not ready")
            precondition(menu.items.filter { $0.action == #selector(openAirDrop) }.count == 1)
            precondition(!menu.items.contains { $0.title == "Remembered" || $0.action == #selector(showJoin)
                || $0.action == #selector(scan) || $0.action == #selector(joinSaved(_:))
                || $0.action == #selector(toggleLoginPower) || $0.action == #selector(wifiSettings) })
            for driver in [RadioBuild.normal, .scanList, .unknown, .nativeTrial, .retired] {
                radio = driver
                rebuild()
                let available = driver == .normal || driver == .scanList
                let apple = driver == .nativeTrial
                precondition(menu.items.contains { $0.action == #selector(openAirDrop) } == apple)
                precondition((menu.items.first { $0.action == #selector(wifiSettings) }?.isEnabled == true) == apple)
                for action in [#selector(joinSaved(_:)), #selector(showJoin), #selector(scan)] {
                    let entry = menu.items.first { $0.action == action }
                    precondition(apple ? entry == nil : entry?.isEnabled == available)
                }
                let change = menu.items.first { $0.title == "Join with New Password..." }
                precondition(apple ? change == nil : change?.isEnabled == available)
                if apple { precondition(!menu.items.contains { $0.title == "Auto-Join" }) }
                let forget = apple ? "Forget an Orchard Network" : "Forget a Network"
                precondition(menu.items.first { $0.title == forget }?.isEnabled == true)
                precondition(menu.items.contains { $0.action == #selector(bluetooth) && $0.isEnabled })
                precondition(item.button?.image != nil && item.button?.toolTip == "Orchard: " + radio.title(linkState()))
            }
            radio = .scanList
            rebuild()
            networks = [Network(name: "Old list", protected: false)]
            listPort = Link.Port(driver: .scanList, name: "en7", entry: 41)
            rebuild()
            precondition(networks.isEmpty && listPort == linkState().port(.scanList))
            networks = [Network(name: "Synthetic", protected: true)]
            joining = true; pending = ("Synthetic", Data([1]), true, linkState().port(radio)!)
            lastScan = Date(); lastSnapshot = Date()
            later { preconditionFailure("previous wake callback escaped") }
            sleeping()
            precondition(!joinable(linkState()) && pending == nil && networks.isEmpty)
            precondition(!joining && !scanning && lastScan == .distantPast && lastSnapshot == .distantPast)
            woke()
            later(0.05) {
                precondition(self.joinable(self.linkState()) && self.saved == ["Remembered"])
                print("PASS: approved menu joins only, disabled trial controls, Forget available, sleep cancels outstanding work")
                exit(0)
            }
        }
        if testingSaved {
            saved = ["Remembered", "Visible", "Open collision"]
            networks = [Network(name: "Visible", protected: true), Network(name: "Open collision", protected: false)]
            rebuild()
            let known = menu.items.filter { $0.action == #selector(joinSaved(_:)) }.map { $0.title }
            let open = menu.items.first { ($0.representedObject as? Network)?.protected == false }
            precondition(known == ["Remembered", "Open collision"] && open?.isEnabled == false)
            precondition(menu.items.first { $0.title == "Forget a Network" }?.submenu?.numberOfItems == 3)
            let choices = menu.items.first { $0.title == "Auto-Join" }!.submenu!
            precondition(choices.numberOfItems == 5 && choices.items[0].state == .on)
            choices.performActionForItem(at: 2)
            let updated = menu.items.first { $0.title == "Auto-Join" }!.submenu!
            precondition(autoJoin.selected("Remembered") && updated.items[2].state == .on && updated.items[0].state == .off)
            updated.performActionForItem(at: 0)
            precondition(!autoJoin.enabled)
            print("PASS: saved WPA2 joins, scoped forget, no open downgrade, opt-in auto-join and off")
            exit(0)
        }
        if testingChoice {
            networks = [Network(name: "Orchard test network", protected: true)]
            rebuild()
            guard let index = menu.items.firstIndex(where: { $0.action == #selector(choose(_:)) })
                else { exit(1) }
            menu.performActionForItem(at: index)
            verifyPanel("selected SSID opens secure password input") {
                self.panel.window.isVisible && self.panel.name.stringValue == "Orchard test network"
                    && !self.panel.name.isEditable && self.panel.secret.currentEditor() != nil
                    && self.panel.secret.stringValue.isEmpty
            }
        }
        if CommandLine.arguments.contains("--test-new-password") {
            saved = ["Orchard test network"]
            radio = .normal
            rebuild()
            precondition(menu.items.first { $0.title == "Count Nearby Networks" } != nil)
            let change = menu.items.first { $0.title == "Join with New Password..." }!.submenu!
            precondition(change.numberOfItems == 1 && change.items[0].title == saved[0])
            change.performActionForItem(at: 0)
            verifyPanel("saved password replacement starts blank, locked to WPA2 and the selected network") {
                self.panel.window.isVisible && self.panel.name.stringValue == self.saved[0] &&
                    !self.panel.name.isEditable && !self.panel.mode.isEnabled &&
                    self.panel.mode.indexOfSelectedItem == 0 && self.panel.remember.state == .on &&
                    self.panel.secret.stringValue.isEmpty && self.panel.secret.currentEditor() != nil
            }
        }
        if CommandLine.arguments.contains("--test-ui") {
            guard let row = menu.items.firstIndex(where: { $0.action == #selector(showJoin) }) else { exit(1) }
            menu.performActionForItem(at: row)
            verifyPanel("visible join form with focused SSID and secure password field") {
                self.panel.window.isVisible && self.panel.name.currentEditor() != nil &&
                    !self.panel.secret.isHidden && self.panel.secret.frame.width >= 200
            }
        }
    }
    private func verifyPanel(_ description: String, ready: @escaping () -> Bool) {
        let deadline = DispatchTime.now() + .seconds(5)
        func check() {
            let passed = ready()
            if !passed && DispatchTime.now() < deadline {
                DispatchQueue.main.asyncAfter(deadline: .now()+0.1) { check() }
                return
            }
            panel.cancel()
            print((passed ? "PASS: " : "FAIL: ") + description)
            exit(passed ? 0 : 1)
        }
        DispatchQueue.main.async { check() }
    }
    private func icon(_ link: Link) {
        let label = "Orchard: " + radio.title(link)
        let symbol = radio.manualTrial ? "cpu" : radio == .nativeTrial ? "leaf" :
            (!radio.ready(link) ? "wifi.exclamationmark" : (link.active ? "wifi" : "wifi.slash"))
        let image = NSImage(systemSymbolName: symbol, accessibilityDescription: label)
        image?.isTemplate = true; item.button?.image = image; item.button?.toolTip = label
    }
    func menuNeedsUpdate(_ sender: NSMenu) { rebuild() }
    func menuDidClose(_ sender: NSMenu) { menuPresented = false }
    func menuWillOpen(_ sender: NSMenu) {
        guard !testing, !awake.isCancelled else { return }
        menuPresented = true
        refreshSaved()
    }
    private func refreshSaved() {
        let expected = RadioBuild.Profile(radio, power: powerSupported)
        guard expected.background else { return }
        keychain.submit(awake, latestOnly: true, { store in
            (store.namesIfAvailable(), RadioBuild.snapshot())
        }) { [weak self] result in
            guard let self = self,
                  RadioBuild.Profile(self.radio, power: self.powerSupported) == expected else { return }
            let profile = expected.refreshed(with: result.1)
            guard result.1 != nil && profile.background else {
                self.saved.removeAll()
                if profile != expected {
                    self.radio = profile.radio
                    self.powerSupported = false
                    self.nativePower.cancel()
                    self.pods.cancelTimer()
                    self.autoJoin.cancel()
                }
                self.rebuild()
                return
            }
            self.saved = result.0 ?? []
            let link = self.linkState()
            self.rebuild()
            if self.menuPresented { self.refreshNearby(link, unknown: result.0 == nil) }
        }
    }
    private func refreshNearby(_ link: Link, unknown: Bool) {
        let refresh = radio.onOpen(link: link, saved: unknown || !saved.isEmpty,
                                   busy: joining || scanning || panel.window.isVisible)
        if refresh == .snapshot, let port = link.port(radio), Date().timeIntervalSince(lastSnapshot) > 30 {
            lastSnapshot = Date()
            run([], reader: true, on: port) { code, data in
                if self.listPort == port, !self.scanning && !self.joining && code == 0, let rows = Network.decode(data) {
                    self.networks = rows; self.rebuild()
                }
            }
        }
        // A radio scan occupies the join client. Keep saved joins immediately available.
        if refresh == .scan && Date().timeIntervalSince(lastScan) > 60 {
            later { if self.menuPresented { self.scan() } }
        }
    }
    private func rebuild() {
        let link = linkState()
        if listPort != link.port(radio) {
            networks.removeAll()
            lastScan = .distantPast; lastSnapshot = .distantPast
            listPort = link.port(radio)
        }
        let canJoin = joinable(link)
        icon(link); menu.removeAllItems()
        @discardableResult func row(_ title: String, _ action: Selector? = nil, _ enabled: Bool = true) -> NSMenuItem {
            let entry = menu.addItem(withTitle: title, action: action, keyEquivalent: "")
            entry.target = self; entry.isEnabled = action != nil && enabled
            return entry
        }
        row(radio.title(link))
        if radio == .nativeTrial || radio == .fusion {
            menu.addItem(.separator())
            let sharing = row("AirDrop in Finder...", #selector(openAirDrop), AppleSharing.finder != nil)
            sharing.image = NSImage(systemSymbolName: "airdrop", accessibilityDescription: nil)
            if sharing.image == nil, let url = AppleSharing.finder {
                let image = NSWorkspace.shared.icon(forFile: url.path)
                image.size = NSSize(width: 16, height: 16)
                sharing.image = image
            }
            sharing.toolTip = "Open Apple's AirDrop window without changing visibility"
            row(testing ? "Peer Wi-Fi not detected" : AppleSharing.peerStatus())
        }
        if radio.manualTrial {
            menu.addItem(.separator())
            if radio == .fusion && link.native && link.validPort {
                row("Wi-Fi Settings...", #selector(wifiSettings))
            }
            row("Network Settings...", #selector(networkSettings))
            row("Bluetooth Settings...", #selector(bluetooth))
            return
        }
        if !note.isEmpty { row(note) }
        menu.addItem(.separator())
        let apple = radio == .nativeTrial
        if apple {
            let settings = row("Wi-Fi Settings...", #selector(wifiSettings))
            settings.image = NSImage(systemSymbolName: "wifi", accessibilityDescription: nil)
            if powerSupported {
                let power = row("Turn On Wi-Fi at Login", #selector(toggleLoginPower))
                power.state = nativePower.enabled ? .on : .off
            }
        }
        for network in networks where !apple {
            let available = network.protected || Network.canJoinOpen(network.name, rows: networks, saved: saved)
            let entry = row(network.name, #selector(choose(_:)), canJoin && available)
            entry.representedObject = network
            entry.image = NSImage(systemSymbolName: network.protected ? "lock" : "wifi", accessibilityDescription: nil)
            entry.toolTip = network.protected ? "Join with a WPA2-Personal password" :
                (available ? "Join open network without a password" : "This name is also protected")
        }
        let known = apple ? [] : Network.savedNotListed(saved, nearby: networks)
        if !known.isEmpty {
            row("Saved WPA2 Networks")
            for name in known {
                let entry = row(name, #selector(joinSaved(_:)), canJoin)
                entry.representedObject = name
                entry.image = NSImage(systemSymbolName: "lock", accessibilityDescription: nil)
                entry.toolTip = "Join with the password in your login Keychain"
            }
        }
        if !apple {
            row("Join Other Network...", #selector(showJoin), canJoin)
            row(radio == .normal ? "Count Nearby Networks" : "Scan Nearby", #selector(scan), canJoin)
        }
        if !apple && (!saved.isEmpty || autoJoin.enabled) {
            let parent = row("Auto-Join")
            parent.isEnabled = !joining
            let sub = NSMenu()
            let off = sub.addItem(withTitle: "Off", action: #selector(selectAutoJoin(_:)), keyEquivalent: "")
            off.target = self; off.state = autoJoin.enabled ? .off : .on
            if autoJoin.enabled && !saved.contains(where: autoJoin.selected) {
                let missing = sub.addItem(withTitle: "Saved network unavailable", action: nil, keyEquivalent: "")
                missing.state = .on
            }
            if !saved.isEmpty { sub.addItem(.separator()) }
            for name in saved {
                let choice = sub.addItem(withTitle: name, action: #selector(selectAutoJoin(_:)), keyEquivalent: "")
                choice.target = self; choice.representedObject = name
                choice.state = autoJoin.selected(name) ? .on : .off
                choice.image = NSImage(systemSymbolName: "lock", accessibilityDescription: "WPA2")
            }
            parent.submenu = sub
        }
        if !apple && !saved.isEmpty {
            let retry = row("Join with New Password...")
            retry.isEnabled = canJoin
            let edit = NSMenu()
            for name in saved {
                let choice = edit.addItem(withTitle: name, action: #selector(newPassword(_:)), keyEquivalent: "")
                choice.target = self; choice.representedObject = name
            }
            retry.submenu = edit
        }
        if !saved.isEmpty {
            let parent = row(apple ? "Forget an Orchard Network" : "Forget a Network")
            parent.isEnabled = !joining
            let sub = NSMenu()
            for name in saved {
                let choice = sub.addItem(withTitle: name, action: #selector(forgetNetwork(_:)), keyEquivalent: "")
                choice.target = self; choice.representedObject = name
            }
            parent.submenu = sub
        }
        menu.addItem(.separator())
        row("Bluetooth Settings...",#selector(bluetooth))
        if !testing && pods.enabled {
            row("Reconnect Selected AirPods",#selector(reconnect))
            row("Turn Off AirPods Reconnect",#selector(forget))
        } else { row("Remember Connected AirPods for Login and Wake",#selector(remember)) }
    }
    @objc func networkSettings() {
        guard !testing, radio.manualTrial else { return }
        NSWorkspace.shared.open(URL(string: "x-apple.systempreferences:com.apple.Network-Settings.extension")!)
    }
    @objc func remember() { if !testing { pods.remember() } }
    @objc func forget() { if !testing { pods.forget() } }
    @objc func reconnect() { if !testing { pods.reconnect() } }
    @objc func woke() {
        if !awake.isCancelled { sleeping() }
        awake = DispatchWorkItem {}
        loadRadio(wake: true)
    }
    @objc func sleeping() {
        if !testing { nativePower.cancel() }
        awake.cancel()
        menuPresented = false
        keychain.cancelRefresh()
        pods.cancelTimer(); autoJoin.cancel()
        if panel.window.isVisible { panel.cancel() }
        pending = nil; joining = false; scanPort = nil; note = ""
        listPort = nil; networks.removeAll(); lastScan = .distantPast; lastSnapshot = .distantPast
    }
    @objc func selectAutoJoin(_ sender: NSMenuItem) {
        guard !joining else { return }
        let choice = sender.representedObject as? String
        if let name = choice, !saved.contains(where: { $0.utf8.elementsEqual(name.utf8) }) { return }
        autoJoin.select(choice)
        note = choice == nil ? "Auto-Join off" : "Auto-Join enabled for login and wake"
        rebuild()
    }
    private func scheduleAutoJoin(_ delay: TimeInterval) {
        guard radio == .normal else { return }
        autoJoin.schedule(delay) { [weak self] in self?.tryAutoJoin($0, $1) }
    }
    private func tryAutoJoin(_ ticket: Int, _ left: Int) {
        func decision() -> AutoJoin.Decision {
            autoJoin.decision(ticket, link: Link.read(), busy: joining || scanning || panel.window.isVisible)
        }
        func retryReadiness() {
            autoJoin.after(5, ticket, left - 1) { [weak self] in self?.tryAutoJoin($0, $1) }
        }
        switch decision() {
        case .stop: return
        case .wait: retryReadiness(); return
        case .check: break
        }
        guard radio == .normal, let port = linkState().port(radio) else { return }
        run(["--status"], on: port) { code, data in
            guard decision() == .check, self.linkState().port(self.radio) == port else { return }
            guard code == 0, self.value("registered", data) == 1, self.value("initComplete", data) == 1,
                  self.value("initStatus", data) == 0, self.value("hwSpecStatus", data) == 0
                else { retryReadiness(); return }
            self.keychain.submit(self.awake, { $0.names() }) { names in
                guard decision() == .check, self.linkState().port(self.radio) == port else { return }
                guard let name = self.autoJoin.candidate(names) else {
                    self.note = "Auto-Join needs a manual connection"; self.rebuild(); return
                }
                self.keychain.submit(self.awake, { $0.password(name, interactive: false) }) { secret in
                    guard decision() == .check, self.linkState().port(self.radio) == port else { return }
                    guard let (_, pass) = self.autoJoin.credentials([name], read: { _ in secret }) else {
                        self.note = "Auto-Join needs a manual connection"; self.rebuild(); return
                    }
                    self.connect(name, pass, remember: nil, on: port)
                }
            }
        }
    }
    @objc func openAirDrop() {
        guard !testing, radio == .nativeTrial || radio == .fusion, let url = AppleSharing.finder else { return }
        NSWorkspace.shared.openApplication(at: url, configuration: NSWorkspace.OpenConfiguration())
    }
    @objc func bluetooth() {
        guard !testing else { return }
        NSWorkspace.shared.open(URL(string: "x-apple.systempreferences:com.apple.BluetoothSettings")!)
    }
    @objc func toggleLoginPower() {
        guard !testing, powerSupported else { return }
        nativePower.enabled.toggle()
        rebuild()
    }
    @objc func wifiSettings() {
        guard !testing, radio == .nativeTrial || radio == .fusion else { return }
        if !NSWorkspace.shared.open(URL(string: "x-apple.systempreferences:com.apple.wifi-settings-extension")!) {
            note = "Wi-Fi Settings unavailable"
            rebuild()
        }
    }
    @objc func choose(_ sender: NSMenuItem) {
        guard let network = sender.representedObject as? Network, let port = listPort else { return }
        autoJoin.cancel()
        let ssid = network.name
        later {
            let link = self.linkState()
            guard self.joinable(link), link.port(self.radio) == port else { self.rebuild(); return }
            if !network.protected {
                guard !self.testing else { return }
                self.checkOpen(ssid)
            } else if self.saved.contains(where: { Data($0.utf8) == Data(ssid.utf8) }) {
                self.joinRemembered(ssid)
            } else { self.panel.show(ssid) }
        }
    }
    @objc func joinSaved(_ sender: NSMenuItem) {
        guard let name = sender.representedObject as? String else { return }
        autoJoin.cancel()
        later { self.joinRemembered(name) }
    }
    @objc func newPassword(_ sender: NSMenuItem) {
        guard let name = sender.representedObject as? String,
              saved.contains(where: { $0.utf8.elementsEqual(name.utf8) }) else { return }
        autoJoin.cancel()
        later {
            guard self.joinable(self.linkState()) else { self.rebuild(); return }
            self.panel.show(name)
        }
    }
    private func lookup<T>(_ read: @escaping (WiFiKeychain) -> T, done: @escaping (T, Link.Port) -> Void) {
        let before = linkState()
        guard !testing, joinable(before), let port = before.port(radio) else { return }
        autoJoin.cancel()
        keychain.cancelRefresh()
        joining = true; note = "Checking saved networks..."; rebuild()
        keychain.submit(awake, { (read($0), RadioBuild.running()) }) { result in
            self.joining = false; self.note = ""
            let link = self.linkState()
            guard self.joinable(link), result.1 == self.radio, link.port(self.radio) == port else {
                self.note = "Wi-Fi changed; try again"
                if self.panel.window.isVisible { self.panel.feedback.stringValue = self.note }
                self.rebuild(); return
            }
            done(result.0,port)
            self.rebuild()
        }
    }
    private func checkOpen(_ name: String, fromPanel: Bool = false) {
        lookup({ $0.namesIfAvailable() }) { names,port in
            if fromPanel {
                self.panel.feedback.stringValue = ""
                guard Network.stillOpen(name, visible: self.panel.window.isVisible,
                                        selectedMode: self.panel.mode.indexOfSelectedItem,
                                        field: self.panel.name.stringValue) else { return }
            }
            self.saved = names ?? []
            guard let names = names, Network.canJoinOpen(name,rows: self.networks,saved: names) else {
                self.note = names == nil ? "Unlock the login Keychain first" : "This name is protected. Use WPA2 Personal."
                if fromPanel { self.panel.feedback.stringValue = self.note }
                return
            }
            if fromPanel { self.panel.cancel() }
            self.connect(name,nil,remember: nil, on: port)
        }
    }
    private func joinRemembered(_ name: String) {
        lookup({ $0.password(name) }) { pass,port in
            if let pass = pass { self.connect(name,pass,remember: nil, on: port) }
            else { self.panel.show(name) } // Never reinterpret a missing secret as an open join.
        }
    }
    @objc func forgetNetwork(_ sender: NSMenuItem) {
        guard !testing, !awake.isCancelled, let name = sender.representedObject as? String, !joining else { return }
        autoJoin.cancel()
        keychain.cancelRefresh()
        joining = true; note = "Forgetting network..."; rebuild()
        keychain.submit(awake, { store in (store.forget(name),store.names()) }) { status, names in
            self.saved = names
            if status == errSecSuccess {
                self.autoJoin.forgot(name)
                self.joined(self.radio == .nativeTrial ? "Orchard password removed" : "Network forgotten")
            } else { self.joined("Could not remove password from Keychain") }
        }
    }
    @objc func showJoin() {
        autoJoin.cancel()
        later {
            guard self.joinable(self.linkState()) else { self.rebuild(); return }
            self.panel.show(nil)
        }
    }

    // Only fixed root-installed clients are invoked. Passwords travel on stdin.
    private func run(_ args: [String], reader: Bool = false, input: Data? = nil,
                     on expected: Link.Port? = nil,
                     done: @escaping (Int32,Data) -> Void) {
        guard !testing, !awake.isCancelled, let port = linkState().port(radio),
              !reader || radio == .scanList, expected == nil || expected == port,
              pending == nil || pending?.port == port, scanPort == nil || scanPort == port else {
            done(-1, Data()); return
        }
        commands.async { [awake] in
            guard !awake.isCancelled else { return }
            let driver = RadioBuild.running(), link = Link.read()
            let joining = args.first == "--connect" || args.first == "--connect-open"
            guard link.port(driver) == port, !joining || !link.active else {
                DispatchQueue.main.async { if !awake.isCancelled { done(-1,Data()) } }
                return
            }
            guard !awake.isCancelled else { return }
            let p = Process(), out = Pipe(), stdin = Pipe()
            p.executableURL = URL(fileURLWithPath: "/usr/bin/sudo")
            p.arguments = ["-n",reader ? "/Library/Application Support/SurfaceOrchard/Radio/orchard_scan_reader" : client] + args
            p.standardOutput = out; p.standardError = FileHandle.nullDevice; p.standardInput = stdin
            var status: Int32 = -1, data = Data()
            do {
                try p.run()
                if let bytes = input, !awake.isCancelled { try? stdin.fileHandleForWriting.write(contentsOf: bytes) }
                try? stdin.fileHandleForWriting.close()
                data = out.fileHandleForReading.readDataToEndOfFile()
                p.waitUntilExit(); status = p.terminationStatus
            } catch { try? stdin.fileHandleForWriting.close() }
            let result = (status,data)
            DispatchQueue.main.async {
                guard !awake.isCancelled else { return }
                guard self.linkState().port(self.radio) == port else { done(-1,Data()); return }
                done(result.0,result.1)
            }
        }
    }
    private func value(_ key: String, _ data: Data) -> Int? {
        let prefix = key+"="
        return String(decoding: data, as: UTF8.self).split(whereSeparator: { $0.isWhitespace })
            .first(where: { $0.hasPrefix(prefix) }).flatMap { Int($0.dropFirst(prefix.count)) }
    }
    @objc func scan() {
        let link = linkState()
        guard !testing, joinable(link), let port = link.port(radio), !panel.window.isVisible else { return }
        autoJoin.cancel()
        lastScan = Date(); scanPort = port; note = "Scanning nearby..."; rebuild()
        run(["--scan"]) { code,_ in
            if code == 0 { self.pollScan(12) } else { self.scanned("Scan unavailable; check radio and admin access") }
        }
    }
    private func scanned(_ text: String) { scanPort = nil; note = text; rebuild() }
    private func pollScan(_ left: Int) {
        later(1) {
            self.run(["--scan-status"]) { code,data in
                if code == 0 && self.value("resultPhase",data) == 2 && self.value("mlanStatus",data) == 0,
                   let count = self.value("bssCount",data) {
                    if self.radio == .normal {
                        self.scanned("\(count) access points; this driver does not return names")
                        return
                    }
                    self.run([],reader: true) { status,payload in
                        if status == 0, let names = Network.decode(payload) {
                            self.networks = names
                            self.scanned(names.isEmpty ? "No named networks found" : "Nearby networks")
                        } else if status == 3 {
                            self.scanned("\(count) access points; this driver does not return names")
                        } else { self.scanned("\(count) access points; network list unavailable") }
                    }
                } else if code == 0 && left > 1 { self.pollScan(left-1) }
                else { self.scanned("No completed scan") }
            }
        }
    }
    private func connect(_ name: String, _ pass: Data?, remember: Bool?, on port: Link.Port) {
        let link = linkState()
        guard !testing, joinable(link), link.port(radio) == port else {
            note = "Wi-Fi changed; try again"; rebuild(); return
        }
        autoJoin.cancel()
        pending = (name, remember == true ? pass : nil, remember == false, port)
        joining = true; note = "Joining..."; rebuild()
        let request = JoinRequest(name, pass)
        let open = pass == nil
        run(request.arguments,input: request.input) { code,_ in
            if code == 0 { self.pollJoin(50,openNetwork: open) }
            else { self.joined("Join rejected; check driver and admin access") }
        }
    }
    private func joined(_ text: String) { pending = nil; joining = false; note = text; rebuild() }
    private func pollJoin(_ left: Int, openNetwork: Bool) {
        later(1) {
            self.run(["--connect-status"]) { code,data in
                let link = self.linkState()
                guard let port = self.pending?.port, link.port(self.radio) == port else {
                    self.joined("Wi-Fi port changed; password unchanged"); return
                }
                if code == 0 && link.active && self.value("associated",data) == 1 && self.value("connectPhase",data) == 11 {
                    guard let item = self.pending, item.pass != nil || item.remove else {
                        self.joined("Wi-Fi associated"); return
                    }
                    self.pending = nil
                    self.keychain.cancelRefresh()
                    self.note = "Wi-Fi associated; updating Keychain..."; self.rebuild()
                    let awake = self.awake
                    self.keychain.submit(awake, { store -> (OSStatus, [String])? in
                        let driver = RadioBuild.running(), active = Link.read()
                        guard active.active, active.port(driver) == item.port, !awake.isCancelled else { return nil }
                        let status = item.pass.map { store.save(item.name,$0) } ?? store.forget(item.name)
                        return (status,store.names())
                    }) { result in
                        guard let (status,names) = result else {
                            self.joined("Wi-Fi port changed; password unchanged"); return
                        }
                        if item.remove && status == errSecSuccess { self.autoJoin.forgot(item.name) }
                        self.saved = names
                        self.joined(status == errSecSuccess ? "Wi-Fi associated" : "Wi-Fi associated; Keychain update failed")
                    }
                } else if code != 0 || self.value("connectPhase",data) == 12 || left <= 1 {
                    self.joined(openNetwork ? "Open network did not accept the connection" : "Join did not complete; check password and WPA2-Personal mode")
                } else { self.pollJoin(left-1,openNetwork: openNetwork) }
            }
        }
    }
}

struct JoinRequest {
    let arguments: [String]
    let input: Data?
    init(_ name: String, _ password: Data?) {
        arguments = [password == nil ? "--connect-open" : "--connect", name]
        input = password.map { $0 + Data([10]) }
    }
}

if CommandLine.arguments.contains("--radio-status") {
    let link = Link.read(), driver = RadioBuild.running()
    print(driver.title(link))
    exit(driver.ready(link) ? 0 : 77)
}

if CommandLine.arguments.contains("--test-refresh") {
    func identify(_ build: String, _ id: String) -> RadioBuild {
        var uuid = UUID(uuidString: id)!.uuid
        return RadioBuild.identify(build: build, uuid: Data(bytes: &uuid, count: 16))
    }
    let legacy = "8C830D72-379C-3812-9B3A-9B0B2D24F733"
    let trial = "858EAD68-CA1F-37AD-880B-770E1636FDD7"
    precondition(identify("24G720", legacy) == .normal && identify("24G720", trial) == .scanList)
    precondition(identify("24G999", legacy) == .unknown && identify("24G999", trial) == .unknown)
    precondition(RadioBuild.identify(build: "24G720", uuid: Data()) == .unknown)
    precondition(identify("24G720","98A29D6C-5DE2-3413-82A5-40EC6997B469") == .retired)
    precondition(identify("24G720","8E5EFA30-35A7-308F-9521-6984E761F71B") == .unknown)
    precondition(identify("24G720","770A797A-50BD-3CF3-9695-878C52CFCCDD") == .unknown)
    precondition(identify("24G720","8E44602C-C6F6-31AF-88F2-2002BCF086A5") == .nativeTrial)
    precondition(identify("24G720","3F988B3D-C6B9-3082-ACD2-02D81CF9A67C") == .nativeTrial)
    precondition(identify("24G720","4837A751-737A-377D-AC5D-90686BF07382") == .nativeTrial)
    for uuid in ["9E810F10-D9C7-3BA9-AE54-2D0026A182F2", "E5F60EDA-7A02-34CA-BD4A-91EC5EB23D85",
                 "605D4A0F-7CA4-3647-8EAC-F6E7B8B13CB9", "094BE1F2-FDD4-37B7-815A-F7DFF02BF9C3",
                 "68FD9E77-3DFD-39E3-BE4B-A4AEB8245DD6", "F916B2E0-7DDA-3178-AF2B-E7209C9626AD"] {
        precondition(identify("24G720", uuid) == .nativeTrial)
        precondition(identify("24G999", uuid) == .unknown)
    }
    precondition(identify("24G999","3F988B3D-C6B9-3082-ACD2-02D81CF9A67C") == .unknown)
    let idle = Link(present: true, interface: "en5", entry: 18)
    let online = Link(present: true, active: true, interface: "en5", entry: 18)
    var native = idle
    native.native = true
    precondition(RadioBuild.nativeTrial.title(idle) == "Apple Wi-Fi: station not ready")
    precondition(RadioBuild.nativeTrial.title(native) == "Apple Wi-Fi: not connected")
    for uuid in ["AFCCCD76-E317-3F53-8ABD-77CF3524AB0C", "039C3028-A99D-30C1-9FCC-F01C52F38D48",
                 "63461224-0746-34F0-ACD2-A3A146BF0D81", "0400A2A7-7F8F-3489-AABF-A7D53B5C4ABB"] {
        var value = UUID(uuidString: uuid)!.uuid
        var info = ["art.lazying.driver.OrchardGP106Qualification": ["OSBundleUUID": Data(bytes: &value, count: 16)]]
        precondition(RadioBuild.computeOnly(build: "24G720", drivers: info))
        precondition(!RadioBuild.computeOnly(build: "24G999", drivers: info))
        var station = UUID(uuidString: "7FEA1299-5FCF-3D86-8D5E-4526459C9CB3")!.uuid
        info["brainworks.driver.MarvellW8897"] = ["OSBundleUUID": Data(bytes: &station, count: 16)]
        precondition(!RadioBuild.computeOnly(build: "24G720", drivers: info))
        precondition(RadioBuild.profile(build: "24G720", drivers: info) == .init(.unknown))
        info.removeValue(forKey: "art.lazying.driver.OrchardGP106Qualification")
        precondition(RadioBuild.profile(build: "24G720", drivers: info) == .init(.nativeTrial, power: true))
        precondition(RadioBuild.profile(build: "24G999", drivers: info) == .init(.unknown))
        info["art.lazying.driver.OrchardRadioQualification"] = [:]
        precondition(RadioBuild.profile(build: "24G720", drivers: info) == .init(.unknown))
    }
    let fusion = ["art.lazying.driver.OrchardGP106Qualification": "0400A2A7-7F8F-3489-AABF-A7D53B5C4ABB",
                  "art.lazying.driver.OrchardFrontVideo": "965CB1C5-C0B1-3D67-8D93-701104783C96",
                  "brainworks.driver.MarvellW8897": "54B1B995-0124-3862-A536-57116EE3BF52"].mapValues { text in
        var id = UUID(uuidString: text)!.uuid
        return ["OSBundleUUID": Data(bytes: &id, count: 16)]
    }
    precondition(RadioBuild.combined(build: "24G720", drivers: fusion))
    precondition(!RadioBuild.combined(build: "24G999", drivers: fusion))
    precondition(RadioBuild.profile(build: "24G720", drivers: fusion) == .init(.fusion))
    let handoff = ["art.lazying.driver.OrchardGP106Qualification": "37FEFC73-E204-31BE-ADF5-CC57C5A88E3C",
                   "art.lazying.driver.OrchardFrontVideo": "62379B92-B367-3952-B2B8-7F2A79BD5A80",
                   "brainworks.driver.MarvellW8897": "521A2F57-6252-3ADA-B92C-5AA5C0985059"].mapValues { text in
        var id = UUID(uuidString: text)!.uuid
        return ["OSBundleUUID": Data(bytes: &id, count: 16)]
    }
    var pace = handoff
    var timed = UUID(uuidString: "0D93402B-6489-38EA-BDF8-E09EC9EBEB2F")!.uuid
    pace["art.lazying.driver.OrchardGP106Qualification"] = ["OSBundleUUID": Data(bytes: &timed, count: 16)]
    var owner = pace
    var reader = UUID(uuidString: "5A912466-D47C-30DE-9C6A-86C09B43E091")!.uuid
    var station = UUID(uuidString: "688DAC97-7533-3758-B684-2A6AE8708DDB")!.uuid
    let gpuKey = "art.lazying.driver.OrchardGP106Qualification"
    let wifiKey = "brainworks.driver.MarvellW8897"
    owner[gpuKey] = ["OSBundleUUID": Data(bytes: &reader, count: 16)]
    owner[wifiKey] = ["OSBundleUUID": Data(bytes: &station, count: 16)]
    for name in [gpuKey, wifiKey] {
        var mixed = owner
        mixed[name] = pace[name]
        precondition(RadioBuild.profile(build: "24G720", drivers: mixed) == .init(.unknown))
    }
    var mirror = owner
    var fullReader = UUID(uuidString: "630E8DC1-4AE3-36D9-966B-8880CA9B91BE")!.uuid
    var selection = UUID(uuidString: "882E3B4E-FC83-3BD0-AB18-5B63B8B44199")!.uuid
    mirror[gpuKey] = ["OSBundleUUID": Data(bytes: &fullReader, count: 16)]
    mirror[wifiKey] = ["OSBundleUUID": Data(bytes: &selection, count: 16)]
    for name in [gpuKey, wifiKey] {
        var mixed = mirror
        mixed[name] = owner[name]
        precondition(RadioBuild.profile(build: "24G720", drivers: mixed) == .init(.unknown))
    }
    var span = mirror
    var shared = UUID(uuidString: "A0129DB0-ABF7-32D7-998E-1B5967D12AAA")!.uuid
    var physical = UUID(uuidString: "4898E418-A009-3AC9-B65E-CCD1B9CD3938")!.uuid
    span[gpuKey] = ["OSBundleUUID": Data(bytes: &shared, count: 16)]
    span[wifiKey] = ["OSBundleUUID": Data(bytes: &physical, count: 16)]
    for name in [gpuKey, wifiKey] {
        var mixed = span
        mixed[name] = mirror[name]
        precondition(RadioBuild.profile(build: "24G720", drivers: mixed) == .init(.unknown))
    }
    var proof = span
    var evidence = UUID(uuidString: "75E8C558-311A-3C4B-ACF0-D98BCB111483")!.uuid
    var startup = UUID(uuidString: "662B6196-1873-30B2-BCFF-512DC8070398")!.uuid
    proof[gpuKey] = ["OSBundleUUID": Data(bytes: &evidence, count: 16)]
    proof[wifiKey] = ["OSBundleUUID": Data(bytes: &startup, count: 16)]
    for name in [gpuKey, wifiKey] {
        var mixed = proof
        mixed[name] = span[name]
        precondition(RadioBuild.profile(build: "24G720", drivers: mixed) == .init(.unknown))
    }
    var step = proof
    var banks = UUID(uuidString: "31EE31BF-9F44-3E0C-B7F6-A43E5695C16E")!.uuid
    var defaultsID = UUID(uuidString: "3006EB83-6B99-3DF1-9980-720DF77B84D9")!.uuid
    step[gpuKey] = ["OSBundleUUID": Data(bytes: &banks, count: 16)]
    step[wifiKey] = ["OSBundleUUID": Data(bytes: &defaultsID, count: 16)]
    for name in [gpuKey, wifiKey] {
        var mixed = step
        mixed[name] = proof[name]
        precondition(RadioBuild.profile(build: "24G720", drivers: mixed) == .init(.unknown))
    }
    var bridge = step
    var reviewID = UUID(uuidString: "9AE011E5-2D04-3632-9715-5851DC71BD4A")!.uuid
    var bridgeID = UUID(uuidString: "1A697C56-D357-3B5D-A44C-56D6A5404264")!.uuid
    bridge[gpuKey] = ["OSBundleUUID": Data(bytes: &reviewID, count: 16)]
    bridge[wifiKey] = ["OSBundleUUID": Data(bytes: &bridgeID, count: 16)]
    for name in [gpuKey, wifiKey] {
        var mixed = bridge
        mixed[name] = step[name]
        precondition(RadioBuild.profile(build: "24G720", drivers: mixed) == .init(.unknown))
    }
    var dock = bridge
    let cameraKey = "art.lazying.driver.OrchardFrontVideo"
    for (key, id) in [(gpuKey, "01C594DF-438D-3FD0-9759-78DC979387DD"),
                      (cameraKey, "17FF7587-FECA-3FDB-8079-425DA75D4FB5"),
                      (wifiKey, "A4CA2075-A7C1-3F6E-8911-278FCAA4F81F")] {
        var uuid = UUID(uuidString: id)!.uuid
        dock[key] = ["OSBundleUUID": Data(bytes: &uuid, count: 16)]
    }
    for name in [gpuKey, cameraKey, wifiKey] {
        var mixed = dock
        mixed[name] = bridge[name]
        precondition(RadioBuild.profile(build: "24G720", drivers: mixed) == .init(.unknown))
    }
    var one = dock
    for (key, id) in [(gpuKey, "C1FD74E3-B093-3F68-B647-226A8006B44A"),
                      (wifiKey, "E129C607-3299-3954-BD60-E6752FE76A9D")] {
        var uuid = UUID(uuidString: id)!.uuid
        one[key] = ["OSBundleUUID": Data(bytes: &uuid, count: 16)]
    }
    for name in [gpuKey, wifiKey] {
        var mixed = one
        mixed[name] = dock[name]
        precondition(RadioBuild.profile(build: "24G720", drivers: mixed) == .init(.unknown))
    }
    var revised = one
    var revisedID = UUID(uuidString: "6BD453B5-FFDF-38BE-BC05-3A0B828A97C7")!.uuid
    revised[wifiKey] = ["OSBundleUUID": Data(bytes: &revisedID, count: 16)]
    var otherGPU = revised
    otherGPU[gpuKey] = dock[gpuKey]
    precondition(RadioBuild.profile(build: "24G720", drivers: otherGPU) == .init(.unknown))
    for set in [handoff, pace, owner, mirror, span, proof, step, bridge, dock, one, revised] {
        let manual = RadioBuild.profile(build: "24G720", drivers: set)
        precondition(manual.radio == .fusion && !manual.power && !manual.background)
        for (name, driver) in fusion {
            var mixed = set
            mixed[name] = driver
            precondition(RadioBuild.profile(build: "24G720", drivers: mixed) == .init(.unknown))
        }
    }
    func checkMetadata(_ inputs: [RadioBuild.Profile?], _ delays: [TimeInterval],
                       _ expected: RadioBuild.Profile) {
        var pending = inputs, scheduled = [TimeInterval](), results = [RadioBuild.Profile]()
        RadioBuild.resolveLogin(read: { pending.removeFirst() }, after: { delay, retry in
            scheduled.append(delay)
            retry()
        }, start: { results.append($0) })
        precondition(scheduled == delays && results == [expected])
        precondition(inputs.count - pending.count == delays.count + 1)
    }
    let daily = RadioBuild.Profile(.nativeTrial, power: true)
    var independent = revised
    var automatic = UUID(uuidString: "5C1D314C-276B-3A89-A113-8C0ED5FB4C48")!.uuid
    independent[wifiKey] = ["OSBundleUUID": Data(bytes: &automatic, count: 16)]
    precondition(RadioBuild.profile(build: "24G720", drivers: independent) == daily)
    precondition(RadioBuild.profile(build: "24G999", drivers: independent) == .init(.unknown))
    independent.removeValue(forKey: gpuKey)
    independent.removeValue(forKey: cameraKey)
    precondition(RadioBuild.profile(build: "24G720", drivers: independent) == daily)
    for id in ["405B7F38-073C-362A-ADEC-1C4A0C2BFF0D", "0648BD42-5E21-32AA-9163-AEA7BF60B2A6",
               "42AC5022-7A81-3486-9DA9-3F556B4505A1", "94ACD24E-B1CE-348A-9BF6-EF09F62DE9F8",
               "CA614538-801E-3B7E-87E9-8ED405A14E18", "0E0AAE45-55CE-35F2-BABA-DD1621FDA0B2",
               "E6588B89-B3F8-34D5-855B-F7B4C521D8CC",
               "C6F78CB2-994A-35D0-8FF4-E202510E9CAA", "4593175E-B4B1-352A-AD7B-4B422F1434B3",
               "E6619B61-90E2-39C2-94D1-31B42A53075A",
               "700E9EF6-01B2-3AA3-A767-3E074272B199",
               "FDB2E777-5E82-324C-B676-6380707393E0", "22196E31-DBC7-3180-9713-26D09CC366E6"] {
        var observer = UUID(uuidString: id)!.uuid
        var policyID = Data(bytes: &observer, count: 16)
        independent[wifiKey] = ["OSBundleUUID": policyID]
        precondition(RadioBuild.profile(build: "24G720", drivers: independent) == daily)
        var complete = revised
        complete[wifiKey] = independent[wifiKey]
        precondition(RadioBuild.profile(build: "24G720", drivers: complete) == daily)
        precondition(RadioBuild.profile(build: "24G999", drivers: independent) == .init(.unknown))
        var conflicted = independent
        conflicted["art.lazying.driver.OrchardRadioQualification"] = [:]
        precondition(RadioBuild.profile(build: "24G720", drivers: conflicted) == .init(.unknown))
        policyID[0] ^= 1
        independent[wifiKey] = ["OSBundleUUID": policyID]
        precondition(RadioBuild.profile(build: "24G720", drivers: independent) == .init(.unknown))
    }
    independent[wifiKey] = ["OSBundleUUID": Data(bytes: &automatic, count: 16)]
    independent["art.lazying.driver.OrchardRadioQualification"] = [:]
    precondition(RadioBuild.profile(build: "24G720", drivers: independent) == .init(.unknown))
    precondition(daily.refreshed(with: nil) == daily)
    precondition(daily.refreshed(with: daily) == daily)
    checkMetadata([daily], [], daily)
    checkMetadata([nil, daily], [2], daily)
    checkMetadata([nil, nil, daily], [2, 6], daily)
    checkMetadata([nil, nil, nil, daily], [2, 6], .init(.unknown))
    for radio in [RadioBuild.fusion, .compute, .unknown, .retired, .nativeTrial, .normal, .scanList] {
        let found = RadioBuild.Profile(radio)
        precondition(!found.power && found.background == [.nativeTrial, .normal, .scanList].contains(radio))
        precondition(daily.refreshed(with: found) == .init(.unknown))
        precondition(found.refreshed(with: daily) == .init(.unknown))
        checkMetadata([found, daily], [], found)
        checkMetadata([nil, found, daily], [2], found)
    }
    for name in fusion.keys {
        var missing = fusion
        missing.removeValue(forKey: name)
        precondition(!RadioBuild.combined(build: "24G720", drivers: missing))
    }
    precondition(RadioBuild.fusion.title(Link()) == "Test boot: Wi-Fi starts manually")
    precondition(RadioBuild.fusion.title(Link(boardReadFailed: true)) == "Wi-Fi off: GTX test stopped")
    precondition(RadioBuild.fusion.title(Link(present: true, stationRejected: true)) ==
                 "Wi-Fi off: firmware rejected startup")
    for name in ["awdl0", "awdl1", "awdl2147483647"] { precondition(AppleSharing.peerName(name)) }
    for name in ["awdl", "awdl00", "awdl+1", "awdl2147483648", "en1", "awdl0\n"] {
        precondition(!AppleSharing.peerName(name))
    }
    for build in [RadioBuild.normal, .scanList, .unknown, .retired, .nativeTrial, .compute, .fusion] {
        precondition(native.port(build) == nil)
        precondition(build.onOpen(link: native, saved: false, busy: false) == .none)
    }
    native.active = true
    precondition(RadioBuild.nativeTrial.title(native) == "Apple Wi-Fi: link active")
    precondition(RadioBuild.fusion.title(native) == "Test boot: Apple Wi-Fi active")
    let port = idle.port(.normal)!
    precondition(port == online.port(.normal) && port != idle.port(.scanList))
    precondition(port != Link(present: true, interface: "en5", entry: 19).port(.normal))
    precondition(port != Link(present: true, interface: "en7", entry: 18).port(.normal))
    precondition(Link(present: true, interface: "en5").port(.normal) == nil)
    for build in [RadioBuild.normal, .unknown, .scanList, .retired, .nativeTrial, .compute, .fusion] {
        for name in ["", "en", "en-1", "awdl0", "en0\n", "en999999999999999"] {
            precondition(!build.ready(Link(present: true, interface: name, entry: 18)))
        }
        precondition(build.ready(idle) == (build == .normal || build == .scanList))
        for saved in [true, false] {
            for link in [idle, online, Link(), Link(present: true)] {
                precondition(build.onOpen(link: link, saved: saved, busy: true) == .none)
                let value = build.onOpen(link: link, saved: saved, busy: false)
                if build == .scanList && link.present && !link.interface.isEmpty {
                    precondition(value == (link.active || saved ? .snapshot : .scan))
                } else { precondition(value == .none) }
            }
        }
    }
    print("PASS: no scans on count-only or unknown builds, safe list refresh, saved and active link guards")
    exit(0)
}

if CommandLine.arguments.contains("--test-keychain-queue") {
    // All work is synthetic; never call the supplied Keychain store.
    let worker = MenuKeychain()
    let old = DispatchWorkItem {}, next = DispatchWorkItem {}
    let gate = DispatchSemaphore(value: 0)
    worker.submit(old, { _ in
        dispatchPrecondition(condition: .notOnQueue(.main))
        DispatchQueue.main.async {
            old.cancel()
            worker.submit(next, latestOnly: true, { _ in 0 }) { _ in
                preconditionFailure("stale list delivered")
            }
            worker.submit(next, latestOnly: true, { _ in 1 }) { value in
                dispatchPrecondition(condition: .onQueue(.main))
                precondition(value == 1)
                print("PASS: main queue responsive, sleep and stale saved-network results suppressed")
                exit(0)
            }
            gate.signal()
        }
        precondition(gate.wait(timeout: .now()+4) == .success)
        return 42
    }) { _ in preconditionFailure("previous wake result delivered") }
    worker.submit(old, { _ -> Int in preconditionFailure("queued operation ran after sleep") }) { _ in
        preconditionFailure("queued operation delivered after sleep")
    }
    DispatchQueue.main.asyncAfter(deadline: .now()+6) { exit(1) }
    dispatchMain()
}

if CommandLine.arguments.contains("--test-airpods") {
    let delayed = AirPodsAttempt(manual: false, nativeLogin: true)
    var elapsed: TimeInterval = 12
    for _ in 0..<9 {
        precondition(delayed.check(authorized: true, powered: false) == .wait)
        elapsed += delayed.nextDelay!
    }
    precondition(elapsed > 200 && elapsed < NativePower.loginWindow)
    precondition(delayed.check(authorized: true, powered: true) == .inspect)
    precondition(delayed.takeRequest(samePair: true, connected: false, otherAudio: false))
    precondition(!delayed.takeRequest(samePair: true, connected: false, otherAudio: false))
    precondition(delayed.nextDelay == nil)
    let manualLate = AirPodsAttempt(manual: true, nativeLogin: true)
    precondition(manualLate.check(authorized: true, powered: false) == .stop)
    let blocked = AirPodsAttempt(manual: false)
    precondition(blocked.check(authorized: false, powered: true) == .stop)
    precondition(blocked.check(authorized: true, powered: true) == .stop)
    for connected in [false, true] {
        for paired in [false, true] {
            let status = AirPodsAttempt.linkMessage(paired: paired, connected: connected)
            precondition((status == "Selected AirPods link connected") == (paired && connected))
        }
    }
    for manual in [false, true] {
        for mask in 0..<8 {
            let latePair = AirPodsAttempt(manual: manual)
            let ambiguous = mask & 1 != 0, busy = mask & 2 != 0, cancelled = mask & 4 != 0
            precondition(latePair.check(authorized: true, powered: true) == .inspect)
            if cancelled { latePair.cancel() }
            let retry = !manual && mask == 0
            precondition(latePair.missingPair(otherAudio: busy, ambiguous: ambiguous) == (retry ? .wait : .stop))
            precondition(!latePair.takeRequest(samePair: true, connected: false, otherAudio: false))
            precondition(latePair.check(authorized: true, powered: true) == (retry ? .inspect : .stop))
            precondition(latePair.takeRequest(samePair: true, connected: false, otherAudio: false) == retry)
            precondition(latePair.missingPair(otherAudio: false, ambiguous: false) == .stop)
        }
        let empty = AirPodsAttempt(manual: manual)
        let waits = manual ? [] : AirPodsAttempt.delays
        precondition(empty.nextDelay == nil)
        for i in 0...waits.count {
            precondition(empty.check(authorized: true, powered: true) == .inspect)
            precondition(empty.missingPair(otherAudio: false, ambiguous: false) == (i == waits.count ? .stop : .wait))
            precondition(empty.nextDelay == (i == waits.count ? nil : waits[i]))
        }
        precondition(empty.check(authorized: true, powered: true) == .stop)
        let late = AirPodsAttempt(manual: manual)
        for i in 0...waits.count {
            precondition(late.check(authorized: true, powered: false) == (i == waits.count ? .stop : .wait))
            precondition(late.nextDelay == (i == waits.count ? nil : waits[i]))
        }
        precondition(late.check(authorized: true, powered: true) == .stop)
        for mask in 0..<16 {
            let attempt = AirPodsAttempt(manual: manual)
            if !manual {
                precondition(attempt.check(authorized: true, powered: false) == .wait)
                precondition(attempt.check(authorized: true, powered: true) == .inspect)
                precondition(attempt.missingPair(otherAudio: false, ambiguous: false) == .wait)
            }
            precondition(!attempt.takeRequest(samePair: true, connected: false, otherAudio: false))
            precondition(attempt.check(authorized: true, powered: true) == .inspect)
            precondition(attempt.check(authorized: true, powered: true) == .stop)
            let same = mask & 1 != 0, active = mask & 2 != 0, other = mask & 4 != 0, cancelled = mask & 8 != 0
            if cancelled { attempt.cancel() }
            let allow = attempt.takeRequest(samePair: same, connected: active, otherAudio: other)
            precondition(allow == (!cancelled && same && !active && (!other || manual)))
            precondition(!attempt.takeRequest(samePair: true, connected: false, otherAudio: false))
        }
    }
    print("PASS: shared power/pairing budget, consent, one request, ambiguous peers, competing audio, cancellation and link status without Bluetooth I/O")
    exit(0)
}

if CommandLine.arguments.contains("--test-autojoin") {
    let domain = "art.lazying.surface-orchard.test." + UUID().uuidString
    let prefs = UserDefaults(suiteName: domain)!
    let policy = AutoJoin(prefs)
    let name = "Caf\u{e9}", other = "Cafe\u{301}", pass = Data("demo-passphrase".utf8)
    precondition(!policy.enabled && name == other)
    policy.select(name)
    precondition(AutoJoin(prefs).selected(name) && !policy.selected(other))
    precondition(policy.credentials([other]) { _ in preconditionFailure() } == nil)
    precondition(policy.credentials([name]) { _ in nil } == nil)
    precondition(policy.credentials([name]) { _ in Data() } == nil)
    precondition(policy.credentials([name]) { _ in pass + Data([10]) } == nil)
    let secure = policy.credentials([other, name]) { _ in pass }!
    let request = JoinRequest(secure.0, secure.1)
    precondition(request.arguments[0] == "--connect" && request.arguments[1].utf8.elementsEqual(name.utf8))
    precondition(request.input == pass + Data([10]) && !request.arguments.contains("demo-passphrase"))
    policy.forgot(other)
    precondition(policy.enabled)
    let ready = Link(present: true, interface: "en9", entry: 42)
    var active = ready; active.active = true
    policy.schedule(0) { _, _ in preconditionFailure("cancelled timer fired") }
    policy.cancel()
    var checks = 0
    func attempt(_ ticket: Int, _ left: Int) {
        checks += 1
        precondition(policy.decision(ticket, link: ready, busy: false) == .check)
        precondition(policy.decision(ticket, link: Link(), busy: false) == .wait)
        precondition(policy.decision(ticket, link: Link(present: true), busy: false) == .wait)
        precondition(policy.decision(ticket, link: Link(present: true, interface: "awdl0"), busy: false) == .wait)
        precondition(policy.decision(ticket, link: ready, busy: true) == .stop)
        precondition(policy.decision(ticket, link: active, busy: false) == .stop)
        policy.after(0, ticket, left - 1, attempt)
        if left == 1 {
            precondition(checks == 3)
            policy.forgot(name)
            precondition(!policy.enabled && policy.decision(ticket, link: ready, busy: false) == .stop)
            policy.schedule(0) { _, _ in preconditionFailure("timer enabled after forget") }
            prefs.removePersistentDomain(forName: domain)
            print("PASS: exact WPA2 identity, missing secret, cancellation, busy/active guards, three checks, forget")
            print(RadioBuild.running() == .normal ? "Driver matches normal pins" : "Driver not approved for auto-join")
            exit(0)
        }
    }
    policy.schedule(0, attempt: attempt)
    RunLoop.main.run(until: Date().addingTimeInterval(3))
    exit(1)
}

if CommandLine.arguments.contains("--test-native-power") {
    let domain = "test." + UUID().uuidString
    let prefs = UserDefaults(suiteName: domain)!
    let power = NativePower(prefs, boot: "A")
    precondition(power.enabled && power.consume() && !power.consume())
    precondition(!NativePower(prefs, boot: "A").consume())
    precondition(!NativePower(prefs, boot: nil).consume())
    power.enabled = false
    let off = NativePower(prefs, boot: "B")
    precondition(!off.enabled && !off.consume())
    off.enabled = true
    off.cancel()
    precondition(!off.consume())
    precondition(NativePower(prefs, boot: "B").consume())
    let ready = Link(present: true, interface: "en6", entry: 7, native: true)
    for last: NativePower.Readiness in [.waiting, .changed, .on, .off] {
        let boot = UUID().uuidString
        let probe = NativePower(prefs, boot: boot)
        let ticket = probe.beginCheck(ready)!
        var samples = [NativePower.Readiness.off, last]
        let state = NativePower.settled(read: { samples.removeFirst() }, pause: {})
        precondition(state == last && samples.isEmpty)
        let allow = probe.authorize(ticket, state, until: .infinity)
        precondition(allow == (last == .off))
        precondition(!probe.authorize(ticket, .off, until: .infinity))
        if last == .waiting {
            precondition(probe.waiting)
            let next = probe.beginCheck(ready)!
            precondition(probe.authorize(next, .off, until: .infinity))
        }
        precondition(!probe.waiting)
        precondition(NativePower(prefs, boot: boot).waiting == (last == .changed))
    }
    let expired = NativePower(prefs, boot: "expired")
    let stale = expired.beginCheck(ready)!
    precondition(!expired.authorize(stale, .off, until: 0) && stale.isCancelled)
    precondition(NativePower.settled(read: { .on }, pause: { fatalError("already on") }) == .on)
    precondition(NativePower.matches(ready, ready))
    var idlePort = ready
    idlePort.firstScanPending = true
    precondition(NativePower.needsScan(idlePort, idlePort))
    precondition(!NativePower.needsScan(ready, idlePort) && !NativePower.needsScan(idlePort, ready))
    var joined = idlePort
    joined.active = true
    precondition(!NativePower.needsScan(joined, idlePort))
    var renamed = idlePort
    renamed.entry += 1
    precondition(!NativePower.needsScan(renamed, idlePort))
    var changed = ready
    changed.active = true
    let late = NativePower(prefs, boot: "C")
    precondition(NativePower.offsets.first == 0 && NativePower.offsets.last! < NativePower.loginWindow)
    let slow = NativePower(prefs, boot: "slow")
    for offset in NativePower.offsets where offset <= 200 {
        precondition(slow.beginCheck(Link()) == nil && slow.waiting)
    }
    precondition(NativePower.offsets.contains { $0 > 200 })
    precondition(slow.beginCheck(ready) != nil && slow.consume() && !slow.consume())
    precondition(late.beginCheck(Link()) == nil && late.waiting)
    for _ in NativePower.offsets {
        let ticket = late.beginCheck(ready)!
        precondition(late.beginCheck(ready) == nil)
        late.notReady(ticket)
    }
    precondition(late.beginCheck(ready) == nil && late.beginCheck(changed) == nil)
    precondition(!NativePower(prefs, boot: "C").consume())
    let race = NativePower(prefs, boot: "D")
    let waiting = race.beginCheck(ready)!
    precondition(race.beginCheck(changed) == nil && waiting.isCancelled)
    precondition(!NativePower(prefs, boot: "D").consume())
    for wrong in [changed, Link(), Link(present: true, interface: "en6", entry: 7),
                  Link(present: true, interface: "en6", entry: 8, native: true),
                  Link(present: true, interface: "en7", entry: 7, native: true)] {
        precondition(!NativePower.matches(wrong, ready) && !NativePower.matches(ready, wrong))
        let changedPort = NativePower(prefs, boot: UUID().uuidString)
        let ticket = changedPort.beginCheck(ready)!
        precondition(changedPort.beginCheck(wrong) == nil && ticket.isCancelled && !changedPort.waiting)
        precondition(changedPort.beginCheck(ready) == nil)
    }
    prefs.removePersistentDomain(forName: domain)
    print("PASS: bounded delayed port checks, one Apple power decision, cancellation and port identity")
    exit(0)
}

if CommandLine.arguments.contains("--test-open") {
    for visible in [false,true] {
        for mode in [0,1] {
            for value in ["test","Test","test ","tes"] {
                precondition(Network.stillOpen("test",visible:visible,selectedMode:mode,field:value) ==
                             (visible && mode == 1 && value == "test"))
            }
        }
    }
    let open = Network(name: "sample", protected: false), secure = Network(name: "sample", protected: true)
    precondition(Network.canJoinOpen(open.name, rows: [open], saved: []))
    precondition(!Network.canJoinOpen(open.name, rows: [open,secure], saved: []))
    precondition(!Network.canJoinOpen(open.name, rows: [open], saved: [secure.name]))
    let request = JoinRequest(open.name,nil), secured = JoinRequest(secure.name,Data("test-only".utf8))
    precondition(request.arguments == ["--connect-open","sample"] && request.input == nil)
    precondition(secured.arguments == ["--connect","sample"] && secured.input == Data("test-only\n".utf8))
    print("PASS: explicit open join, no password input, no protected-to-open fallback")
    exit(0)
}

if CommandLine.arguments.count == 3 && CommandLine.arguments[1] == "--remember-stdin" {
    var data = FileHandle.standardInput.readData(ofLength: 65)
    guard data.last == 10 else { exit(2) }
    data.removeLast()
    let store = WiFiKeychain(), name = CommandLine.arguments[2]
    guard store.save(name,data) == errSecSuccess, store.password(name) == data else { exit(1) }
    print("Saved in login Keychain and verified; no join requested.")
    exit(0)
}
if CommandLine.arguments.contains("--test-keychain") {
    let store = WiFiKeychain("art.lazying.surface-orchard.test." + UUID().uuidString)
    let name = "unit-test", a = Data("test-one".utf8), b = Data("test-two".utf8)
    precondition(store.save(name,a) == errSecSuccess && store.password(name) == a)
    precondition(store.save(name,b) == errSecSuccess && store.password(name) == b && store.names() == [name])
    precondition(store.password(name, interactive: false) == b)
    precondition(store.forget(name) == errSecSuccess && store.password(name) == nil && store.names().isEmpty)
    print("PASS: scoped login Keychain add, update, retrieve, forget")
    exit(0)
}
if CommandLine.arguments.contains("--test-decoder") {
    var sample = Data(repeating: 0, count: 3266)
    sample[0] = 1; sample[1] = 2; sample[2] = 3; sample[3] = 1
    sample.replaceSubrange(4..<7, with: "Lab".utf8)
    sample[36] = 1; sample[37] = 0; sample[38] = 10
    let rows = Network.decode(sample)
    precondition(rows?.count == 1 && rows?.first?.name == "Lab" && rows?.first?.protected == true)
    sample[2] = 33; precondition(Network.decode(sample) == nil)
    sample[1] = 97; precondition(Network.decode(sample) == nil)
    precondition(Network.decode(Data()) == nil)
    print("PASS: network list boundaries, decoding and non-displayable SSIDs")
    exit(0)
}
if CommandLine.arguments.contains("--show-join") {
    DistributedNotificationCenter.default().postNotificationName(.init("art.lazying.surface-orchard.show-join"),
        object: nil, userInfo: nil, deliverImmediately: true)
    exit(0)
}
signal(SIGPIPE,SIG_IGN)
let app = NSApplication.shared
app.setActivationPolicy(.accessory)
let delegate = Menu()
app.delegate = delegate
app.run()
