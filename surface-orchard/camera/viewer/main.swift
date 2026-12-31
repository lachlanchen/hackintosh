import AppKit
import AVFoundation
import IOKit
import SystemExtensions

func devices() -> [AVCaptureDevice] {
    AVCaptureDevice.DiscoverySession(deviceTypes: [.builtInWideAngleCamera, .external,
        .continuityCamera, .deskViewCamera], mediaType: .video, position: .unspecified).devices
}

struct SurfaceSensor {
    let id, name, label: String
    let video: SurfaceVideo?
    static let all = [
        SurfaceSensor(id: "INT33BE", name: "Surface Front Camera", label: "Front RGB · OV5693", video: .front),
        SurfaceSensor(id: "INT347A", name: "Surface Rear Camera", label: "Rear RGB · OV8865", video: .rear),
        SurfaceSensor(id: "INT347E", name: "Surface Infrared Camera", label: "Infrared · OV7251", video: .infrared)
    ]
}

func detectedSensors() -> [SurfaceSensor] {
    var it: io_iterator_t = 0
    guard IOServiceGetMatchingServices(kIOMainPortDefault, IOServiceMatching("VoodooI2CDeviceNub"), &it) == 0 else { return [] }
    defer { IOObjectRelease(it) }
    var found = Set<String>()
    while case let entry = IOIteratorNext(it), entry != 0 {
        defer { IOObjectRelease(entry) }
        guard let data = IORegistryEntryCreateCFProperty(entry, "compatible" as CFString, kCFAllocatorDefault, 0)?
            .takeRetainedValue() as? Data else { continue }
        for id in data.split(separator: 0) { found.insert(String(decoding: id, as: UTF8.self)) }
    }
    return SurfaceSensor.all.filter { found.contains($0.id) }
}

func sensors() -> [String] { detectedSensors().map { $0.label } }
func infraredReading() -> InfraredReading {
    var it: io_iterator_t = 0
    guard IOServiceGetMatchingServices(kIOMainPortDefault, IOServiceMatching("OrchardFrontVideo"), &it) == 0
        else { return .locked }
    defer { IOObjectRelease(it) }
    let service = IOIteratorNext(it)
    guard service != 0 else { return .locked }
    defer { IOObjectRelease(service) }
    let extra = IOIteratorNext(it)
    if extra != 0 { IOObjectRelease(extra); return .locked }
    var entry: UInt64 = 0
    var values: Unmanaged<CFMutableDictionary>?
    guard IORegistryEntryGetRegistryEntryID(service, &entry) == 0,
          IORegistryEntryCreateCFProperties(service, &values, kCFAllocatorDefault, 0) == 0,
          let properties = values?.takeRetainedValue() as? [String: Any],
          IOIteratorIsValid(it) != 0 else { return .locked }
    return InfraredReading(service: entry, properties: properties,
                           now: clock_gettime_nsec_np(CLOCK_UPTIME_RAW) / 1000)
}

func testBarStrip() -> Data? {
    let s = IOServiceGetMatchingService(kIOMainPortDefault, IOServiceMatching("OrchardFrontFrame"))
    guard s != 0 else { return nil }
    defer { IOObjectRelease(s) }
    guard let bytes = IORegistryEntryCreateCFProperty(s, "TestBarStripRGB" as CFString, kCFAllocatorDefault, 0)?
        .takeRetainedValue() as? Data, bytes.count == 48 * 3 else { return nil }
    return bytes
}

final class Viewer: NSObject, NSApplicationDelegate, NSWindowDelegate, OSSystemExtensionRequestDelegate {
    let window = NSWindow(contentRect: NSRect(x: 0,y: 0,width: 780,height: 510),
                          styleMask: [.titled,.closable,.miniaturizable,.resizable],
                          backing: .buffered, defer: false)
    let picker = NSPopUpButton(), start = NSButton(), canvas = NSView()
    private let quality = NSSegmentedControl(labels: ["Original", "Enhanced"], trackingMode: .selectOne,
                                              target: nil, action: nil)
    private var qualityRequest = 0
    private var infraredStill: SurfaceFrame?
    private let mirror = NSButton(checkboxWithTitle: "Mirror", target: nil, action: nil)
    let message = NSTextField(labelWithString: ""), footer = NSTextField(wrappingLabelWithString: "")
    let stripView = NSImageView()
    let surfaceView = NSImageView()
    private var mailbox: PreviewMailbox?
    private var frameTimeout: DispatchSourceTimer?
    private var infraredTimer: Timer?
    private var displayedApproval: InfraredReading.Approval?
    private var frameCount = 0
    private var rateStart: TimeInterval = 0
    private var rateFrame = 0
    let session = AVCaptureSession(), queue = DispatchQueue(label: "art.lazying.camera.preview")
    lazy var preview = AVCaptureVideoPreviewLayer(session: session)
    var inputs: [AVCaptureDevice] = []
    var generation = 0, selected: String?, requested = false
    private var waitingForFrame = false
    private var witness: FirstVideoFrame? // Access only on the session queue.
    private var errors: PreviewErrors?
    let extensionID = "art.lazying.orchard-camera-viewer.front"
    var activation: OSSystemExtensionRequest?
    let activationOnly = CommandLine.arguments.dropFirst().elementsEqual(["--activate-extension"])
    let infraredOnly = CommandLine.arguments.dropFirst().contains("--infrared-standby")

    @objc func enableSurfaceCameras() {
        guard activation == nil else { return }
        let req = OSSystemExtensionRequest.activationRequest(forExtensionWithIdentifier: extensionID, queue: .main)
        activation = req; req.delegate = self
        OSSystemExtensionManager.shared.submitRequest(req)
    }
    func requestNeedsUserApproval(_ request: OSSystemExtensionRequest) {
        if activationOnly { print("Camera extension requires approval in System Settings."); exit(77) }
        message.stringValue = "Camera extension awaiting approval in System Settings"
    }
    func request(_ request: OSSystemExtensionRequest, actionForReplacingExtension old: OSSystemExtensionProperties,
                 withExtension new: OSSystemExtensionProperties) -> OSSystemExtensionRequest.ReplacementAction {
        new.bundleVersion.compare(old.bundleVersion, options: .numeric) == .orderedDescending ? .replace : .cancel
    }
    func request(_ request: OSSystemExtensionRequest, didFinishWithResult result: OSSystemExtensionRequest.Result) {
        if activationOnly {
            if result == .completed { print("Camera extension request completed."); exit(0) }
            print("Camera extension request pending restart."); exit(77)
        }
        activation = nil; refreshDevices()
        if result == .willCompleteAfterReboot { message.stringValue = "Camera extension pending restart" }
    }
    func request(_ request: OSSystemExtensionRequest, didFailWithError error: Error) {
        if activationOnly { print("Camera extension activation failed: \((error as NSError).code)"); exit(1) }
        activation = nil
        let alert = NSAlert(error: error); alert.beginSheetModal(for: window)
    }

    func applicationDidFinishLaunching(_ notification: Notification) {
        if activationOnly {
            guard Bundle.main.bundlePath == "/Applications/Orchard Camera.app", getuid() != 0 else {
                print("Run the installed camera viewer as the signed-in user."); exit(77)
            }
            enableSurfaceCameras()
            return
        }
        let menu = NSMenu(), item = NSMenuItem(), appMenu = NSMenu()
        let embedded = Bundle.main.bundleURL.appendingPathComponent("Contents/Library/SystemExtensions")
            .appendingPathComponent(extensionID + ".systemextension")
        if !infraredOnly && FileManager.default.fileExists(atPath: embedded.path) {
            let enable = appMenu.addItem(withTitle: "Enable Surface Cameras", action: #selector(enableSurfaceCameras),
                                         keyEquivalent: "")
            enable.target = self; appMenu.addItem(.separator())
        }
        appMenu.addItem(withTitle: "Quit Orchard Camera", action: #selector(NSApplication.terminate(_:)), keyEquivalent: "q")
        item.submenu = appMenu; menu.addItem(item); NSApp.mainMenu = menu
        window.title = "Orchard Camera"; window.minSize = NSSize(width: 630,height: 360); window.delegate = self
        picker.target = self; picker.action = #selector(selectCamera)
        picker.menu?.autoenablesItems = false
        start.target = self; start.action = #selector(toggle); start.bezelStyle = .rounded
        let refresh = NSButton(image: NSImage(systemSymbolName: "arrow.clockwise",accessibilityDescription: "Refresh cameras")!,
                               target: self, action: #selector(refreshDevices))
        refresh.toolTip = "Refresh cameras"
        quality.isHidden = true; quality.target = self; quality.action = #selector(changeQuality)
        quality.setAccessibilityLabel("Camera processing")
        quality.toolTip = "Camera processing for all video apps"
        mirror.isHidden = true; mirror.target = self; mirror.action = #selector(changeMirror)
        mirror.toolTip = "Flip this camera horizontally for all video apps"
        picker.setContentCompressionResistancePriority(.defaultLow, for: .horizontal)
        picker.cell?.lineBreakMode = .byTruncatingTail
        let top = NSStackView(views: [picker,start,refresh,quality,mirror]); top.spacing = 8
        let root = window.contentView!
        let details = NSStackView(views: [stripView, footer])
        details.orientation = .vertical; details.alignment = .leading
        stripView.imageScaling = .scaleAxesIndependently
        stripView.toolTip = "Column averages from the front sensor's colour-bar test"
        stripView.heightAnchor.constraint(equalToConstant: 20).isActive = true
        stripView.widthAnchor.constraint(equalTo: details.widthAnchor).isActive = true
        for v in [top, canvas, details] as [NSView] { v.translatesAutoresizingMaskIntoConstraints = false; root.addSubview(v) }
        canvas.wantsLayer = true; canvas.layer?.backgroundColor = NSColor.black.cgColor
        preview.videoGravity = .resizeAspect; canvas.layer?.addSublayer(preview)
        surfaceView.imageScaling = .scaleProportionallyUpOrDown
        surfaceView.frame = canvas.bounds
        surfaceView.autoresizingMask = [.width, .height]
        surfaceView.isHidden = true
        canvas.addSubview(surfaceView)
        message.alignment = .center; message.textColor = .white; message.translatesAutoresizingMaskIntoConstraints = false
        canvas.addSubview(message); footer.font = .systemFont(ofSize: 12); footer.textColor = .secondaryLabelColor
        NSLayoutConstraint.activate([
            top.leadingAnchor.constraint(equalTo: root.leadingAnchor,constant: 14),top.topAnchor.constraint(equalTo: root.topAnchor,constant: 10),
            top.trailingAnchor.constraint(lessThanOrEqualTo: root.trailingAnchor,constant: -14),
            canvas.topAnchor.constraint(equalTo: top.bottomAnchor,constant: 10),canvas.leadingAnchor.constraint(equalTo: root.leadingAnchor),
            canvas.trailingAnchor.constraint(equalTo: root.trailingAnchor),canvas.bottomAnchor.constraint(equalTo: details.topAnchor,constant: -10),
            message.centerXAnchor.constraint(equalTo: canvas.centerXAnchor),message.centerYAnchor.constraint(equalTo: canvas.centerYAnchor),
            details.leadingAnchor.constraint(equalTo: root.leadingAnchor,constant: 14),details.trailingAnchor.constraint(equalTo: root.trailingAnchor,constant: -14),
            details.bottomAnchor.constraint(equalTo: root.bottomAnchor,constant: -10)])
        for n in [AVCaptureDevice.wasConnectedNotification, AVCaptureDevice.wasDisconnectedNotification] {
            NotificationCenter.default.addObserver(self,selector: #selector(deviceChange),name: n,object: nil)
        }
        refreshDevices(); root.layoutSubtreeIfNeeded(); windowDidResize(notification)
        window.center(); window.makeKeyAndOrderFront(nil); NSApp.activate(ignoringOtherApps: true)
    }
    @objc func deviceChange() { DispatchQueue.main.async { self.refreshDevices() } }
    func windowDidResize(_ notification: Notification) { preview.frame = canvas.bounds }
    func windowDidBecomeKey(_ notification: Notification) { refreshInfraredStatus() }
    func windowDidResignKey(_ notification: Notification) {
        cancelInfraredTimer()
        if !requested && selected.flatMap(SurfaceVideo.init(deviceID:)) == .infrared {
            start.isEnabled = false
        }
    }
    func windowWillMiniaturize(_ notification: Notification) { stop() }
    func windowWillClose(_ notification: Notification) { stop() }
    func applicationWillHide(_ notification: Notification) { stop() }
    func applicationShouldTerminateAfterLastWindowClosed(_ sender: NSApplication) -> Bool { true }
    @objc func refreshDevices() {
        let old = selected
        let available = devices()
        inputs = infraredOnly ? SurfaceVideo.infraredInput(in: available, id: { $0.uniqueID }) : available
        picker.removeAllItems()
        for d in inputs {
            let item = NSMenuItem(title: d.localizedName,action: nil,keyEquivalent: "")
            item.representedObject = d.uniqueID; picker.menu?.addItem(item)
        }
        if let i = SurfaceVideo.initialIndex(in: inputs.map(\.uniqueID), keeping: old) { picker.selectItem(at: i) }
        if inputs.isEmpty {
            picker.addItem(withTitle: infraredOnly ? "Infrared camera unavailable" : "No macOS camera")
        }
        picker.isEnabled = !inputs.isEmpty && !infraredOnly
        selected = picker.selectedItem?.representedObject as? String
        if selected != old || !requested { stop() }
        updateQuality()
        if infraredOnly {
            stripView.isHidden = true
            footer.stringValue = inputs.isEmpty ? "No unique infrared input" : "Surface Infrared Camera (OV7251)"
            return
        }
        let detected = detectedSensors()
        let active = Set(inputs.compactMap { SurfaceVideo(deviceID: $0.uniqueID) })
        let unavailable = detected.filter { sensor in
            guard let video = sensor.video else { return true }
            return !active.contains(video)
        }
        if !unavailable.isEmpty {
            picker.menu?.addItem(.separator())
            for sensor in unavailable {
                let item = NSMenuItem(title: sensor.name + " (no video)", action: nil, keyEquivalent: "")
                item.isEnabled = false
                picker.menu?.addItem(item)
            }
        }
        let hardware = detected.map { $0.label }
        footer.stringValue = hardware.isEmpty ? "No Surface sensor detected" : "Surface hardware: " + hardware.joined(separator: "   |   ")
        stripView.image = testBarStrip().map { rgb in
            NSImage(size: NSSize(width: 48,height: 1), flipped: false) { _ in
                for x in 0..<48 {
                    NSColor(srgbRed: CGFloat(rgb[3*x])/255, green: CGFloat(rgb[3*x+1])/255,
                            blue: CGFloat(rgb[3*x+2])/255, alpha: 1).setFill()
                    NSBezierPath(rect: NSRect(x: x,y: 0,width: 1,height: 1)).fill()
                }
                return true
            }
        }
        stripView.isHidden = stripView.image == nil
        if !stripView.isHidden { footer.stringValue += "\nFront camera: measured test-pattern colours" }
    }
    @objc func selectCamera() {
        selected = picker.selectedItem?.representedObject as? String
        stop()
        updateQuality()
    }
    @objc private func changeQuality() {
        guard CameraQuality.allCases.indices.contains(quality.selectedSegment) else { return }
        if let still = infraredStill, let contrast = still.infraredContrast {
            let display = quality.selectedSegment == 1 ? contrast : still.image
            surfaceView.image = NSImage(cgImage: display, size: .zero)
            return
        }
        updateQuality(CameraQuality.allCases[quality.selectedSegment])
    }
    @objc private func changeMirror() {
        updateQuality(orientation: mirror.state == .on ? .mirrored : .normal)
    }
    private func updateQuality(_ choice: CameraQuality? = nil, orientation: CameraMirror? = nil) {
        qualityRequest += 1
        // Refreshing unrelated devices must not reset a displayed IR still.
        guard infraredStill == nil else { return }
        let ticket = qualityRequest
        quality.isEnabled = false; mirror.isEnabled = false
        if choice == nil && orientation == nil { quality.isHidden = true; mirror.isHidden = true }
        guard let id = selected, let sensor = SurfaceVideo(deviceID: id), sensor != .infrared else { return }
        queue.async {
            let selection = CameraSelection(sensor: sensor, defaults: .standard)
            let actual = SurfaceQualityControl(deviceID: id).flatMap { control in
                orientation == nil ? selection.apply(choice, to: control) : control.read()
            }
            let direction = SurfaceMirrorControl(deviceID: id).flatMap { control in
                choice == nil ? selection.apply(orientation, to: control) : control.read()
            }
            DispatchQueue.main.async {
                guard ticket == self.qualityRequest, id == self.selected else { return }
                self.quality.isHidden = actual == nil
                self.quality.isEnabled = actual != nil
                self.quality.selectedSegment = actual.flatMap { CameraQuality.allCases.firstIndex(of: $0) } ?? -1
                self.mirror.isHidden = direction == nil
                self.mirror.isEnabled = direction != nil
                self.mirror.state = direction == .mirrored ? .on : .off
                if (choice != nil && choice != actual) || (orientation != nil && orientation != direction) {
                    let alert = NSAlert()
                    alert.messageText = "Camera processing change not confirmed"
                    alert.informativeText = "The saved setting has not changed."
                    alert.beginSheetModal(for: self.window)
                }
            }
        }
    }
    func appearance(_ active: Bool) {
        let infrared = selected.flatMap(SurfaceVideo.init(deviceID:)) == .infrared
        start.title = active ? "Stop" : (infrared ? "Still" : "Preview")
        let symbol = active ? "stop.fill" : (infrared ? "camera.fill" : "play.fill")
        start.image = NSImage(systemSymbolName: symbol, accessibilityDescription: nil)
        start.imagePosition = .imageLeading; start.isEnabled = active || (!infrared && !inputs.isEmpty)
    }
    private func cancelInfraredTimer() {
        infraredTimer?.invalidate()
        infraredTimer = nil
        displayedApproval = nil
    }

    // A local consent dialog may leave this window key throughout approval.
    // Only refresh status here. Opening the input still requires a click.
    private func refreshInfraredStatus(checks: Int = 0) {
        cancelInfraredTimer()
        guard !requested, activation == nil,
              selected.flatMap(SurfaceVideo.init(deviceID:)) == .infrared else { return }
        let reading = infraredReading()
        message.stringValue = reading.status.label
        if window.isKeyWindow { displayedApproval = reading.approval }
        start.isEnabled = displayedApproval != nil
        guard window.isKeyWindow, let delay = reading.status.refreshDelay(after: checks) else { return }
        infraredTimer = Timer.scheduledTimer(withTimeInterval: delay, repeats: false) { [weak self] _ in
            self?.refreshInfraredStatus(checks: checks + 1)
        }
    }

    func stop() {
        generation += 1; requested = false; waitingForFrame = false; appearance(false)
        if infraredStill != nil {
            infraredStill = nil
            quality.isEnabled = false; quality.isHidden = true
            quality.toolTip = "Camera processing for all video apps"
        }
        frameTimeout?.cancel(); frameTimeout = nil
        mailbox?.stop(); mailbox = nil
        preview.isHidden = true
        surfaceView.image = nil; surfaceView.isHidden = true; frameCount = 0
        surfaceView.toolTip = nil
        window.title = "Orchard Camera"
        message.stringValue = inputs.isEmpty ? "No video stream available" : "Preview stopped"
        refreshInfraredStatus()
        queue.async { self.endSession() }
    }
    // Session queue only. Do not leave an idle input or delegate attached
    // after the user stops, switches cameras, or receives an infrared still.
    private func endSession() {
        errors = nil
        if session.isRunning { session.stopRunning() }
        witness = nil
        guard !session.outputs.isEmpty || !session.inputs.isEmpty else { return }
        session.beginConfiguration()
        for output in session.outputs {
            (output as? AVCaptureVideoDataOutput)?.setSampleBufferDelegate(nil, queue: nil)
            session.removeOutput(output)
        }
        for input in session.inputs { session.removeInput(input) }
        session.commitConfiguration()
    }
    @objc func toggle() {
        if requested { stop(); return }
        guard let d = inputs.first(where: { $0.uniqueID == selected }) else { return }
        let sensor = SurfaceVideo(deviceID: d.uniqueID)
        guard !infraredOnly || sensor == .infrared else { return }
        let approval = sensor == .infrared ? displayedApproval : nil
        if sensor == .infrared {
            guard window.isKeyWindow, approval != nil, infraredReading().approval == approval else {
                refreshInfraredStatus(); return
            }
            cancelInfraredTimer()
        }
        preview.session = sensor == nil ? session : nil
        preview.isHidden = sensor != nil
        surfaceView.isHidden = sensor == nil
        requested = true; generation += 1; let ticket = generation
        appearance(true); message.stringValue = "Opening camera…"
        AVCaptureDevice.requestAccess(for: .video) { allowed in DispatchQueue.main.async {
            guard ticket == self.generation else { return }
            guard allowed else { self.stop(); self.message.stringValue = "Camera access denied in Privacy & Security"; return }
            if let approval, infraredReading().approval != approval { self.stop(); return }
            self.waitingForFrame = true
            self.message.stringValue = "Waiting for the first video frame"
            let box = PreviewMailbox(firstOnly: sensor == .infrared)
            self.mailbox = box
            let timer = DispatchSource.makeTimerSource(queue: .main)
            self.frameTimeout = timer
            timer.setEventHandler { [weak self] in
                guard let self, self.generation == ticket, self.frameTimeout != nil else { return }
                let first = self.waitingForFrame
                self.stop()
                self.message.stringValue = first ? "No video frame arrived. Preview stopped." : "Camera stopped sending frames"
            }
            timer.schedule(deadline: .now() + 15)
            timer.activate()
            self.queue.async {
                guard box.accepting else { return }
                do {
                    if let approval, infraredReading().approval != approval {
                        DispatchQueue.main.async { if self.generation == ticket { self.stop() } }
                        return
                    }
                    guard box.accepting else { return }
                    let input = try AVCaptureDeviceInput(device: d)
                    let output = AVCaptureVideoDataOutput()
                    output.alwaysDiscardsLateVideoFrames = true
                    if sensor != nil {
                        output.videoSettings = [kCVPixelBufferPixelFormatTypeKey as String: kCVPixelFormatType_32BGRA]
                    }
                    let witness = FirstVideoFrame(sensor: sensor, mailbox: box) { [weak self] in
                        DispatchQueue.main.async {
                            guard let self, self.generation == ticket else { return }
                            guard let sensor else {
                                self.frameTimeout?.cancel(); self.frameTimeout = nil
                                self.waitingForFrame = false; self.message.stringValue = ""
                                return
                            }
                            if let frame = box.take() {
                                if sensor == .infrared {
                                    if frame.infraredContrast != nil {
                                        self.infraredStill = frame
                                        self.quality.toolTip = "Contrast for this still only"
                                        self.quality.selectedSegment = 0
                                        self.quality.isHidden = false; self.quality.isEnabled = true
                                    }
                                    self.start.title = "Clear"
                                    self.start.image = NSImage(systemSymbolName: "xmark", accessibilityDescription: nil)
                                    self.frameTimeout?.cancel()
                                    self.frameTimeout = nil
                                    box.stop()
                                    self.queue.async { self.endSession() }
                                } else {
                                    self.frameTimeout?.schedule(deadline: .now() + 10)
                                }
                                self.waitingForFrame = false
                                self.frameCount += 1
                                let count = self.frameCount
                                self.surfaceView.image = NSImage(cgImage: frame.image, size: .zero)
                                self.message.stringValue = frame.maximum == 0 ? "Black frame received" : ""
                                let now = ProcessInfo.processInfo.systemUptime
                                let size = "\(frame.image.width) x \(frame.image.height)"
                                if count == 1 {
                                    self.rateStart = now; self.rateFrame = count
                                    self.window.title = sensor == .infrared ?
                                        "Orchard Camera (infrared still, \(size))" : "Orchard Camera (\(size))"
                                } else if now - self.rateStart >= 1.5 {
                                    let fps = Double(count - self.rateFrame) / (now - self.rateStart)
                                    self.window.title = "Orchard Camera (\(size), " + String(format: "%.1f fps)", fps)
                                    self.rateStart = now; self.rateFrame = count
                                }
                                self.surfaceView.toolTip = "Frame \(count): brightness \(frame.average), range \(frame.minimum)...\(frame.maximum)"
                            }
                        }
                    }
                    guard box.accepting else { return }
                    self.session.beginConfiguration()
                    for o in self.session.outputs { self.session.removeOutput(o) }
                    for i in self.session.inputs { self.session.removeInput(i) }
                    if self.session.canAddInput(input) { self.session.addInput(input) }
                    let ok = !self.session.inputs.isEmpty && self.session.canAddOutput(output)
                    if ok {
                        self.witness = witness
                        output.setSampleBufferDelegate(witness, queue: self.queue)
                        self.session.addOutput(output)
                    }
                    self.session.commitConfiguration()
                    guard box.accepting else { return }
                    if let approval, infraredReading().approval != approval {
                        DispatchQueue.main.async { if self.generation == ticket { self.stop() } }
                        return
                    }
                    guard box.accepting else { return }
                    if ok {
                        self.errors = PreviewErrors(session: self.session, mailbox: box) { [weak self] in
                            guard let self, self.generation == ticket else { return }
                            self.stop()
                            self.message.stringValue = "Camera interrupted"
                        }
                        self.session.startRunning()
                    }
                    let running = ok && self.session.isRunning
                    DispatchQueue.main.async { guard ticket == self.generation else { return }
                        if !running { self.stop(); self.message.stringValue = "Camera unavailable" } }
                } catch { DispatchQueue.main.async { guard ticket == self.generation else { return }
                    self.stop(); self.message.stringValue = "Cannot open this camera" } }
            }
        } }
    }
}

if CommandLine.arguments.contains("--quality-status") {
    for d in devices() where SurfaceVideo(deviceID: d.uniqueID).map({ $0 != .infrared }) == true {
        print(d.localizedName + ": " + (SurfaceQualityControl(deviceID: d.uniqueID)?.read()?.rawValue ?? "unavailable"))
        if let direction = SurfaceMirrorControl(deviceID: d.uniqueID)?.read() {
            print(d.localizedName + " orientation: " + direction.rawValue)
        }
    }
} else if CommandLine.arguments.contains("--inventory") {
    print("macOS video sources: \(devices().count)")
    for name in sensors() { print("Detected sensor: \(name)") }
    print(infraredReading().status.label)
    if testBarStrip() != nil { print("Front camera: measured test-pattern colours available") }
} else {
    let app = NSApplication.shared, viewer = Viewer()
    app.setActivationPolicy(viewer.activationOnly ? .accessory : .regular); app.delegate = viewer; app.run()
}
