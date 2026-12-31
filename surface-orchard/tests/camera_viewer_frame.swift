import AVFoundation

private final class FakeControl<Choice: CameraChoice>: CameraControl {
    var live: Choice?
    init(_ value: Choice) { live = value }
    var accepts = true, confirms = true, writes = 0
    func read() -> Choice? { live }
    func set(_ mode: Choice) -> Bool {
        writes += 1
        if accepts && confirms { live = mode }
        return accepts
    }
}

@main struct ViewerFrameTest {
    static func switching() {
        let front = SurfaceVideo.front.rawValue.lowercased()
        let rear = SurfaceVideo.rear.rawValue, ir = SurfaceVideo.infrared.rawValue
        let sources = ["external", ir, rear, front]
        precondition(SurfaceVideo.initialIndex(in: sources, keeping: nil) == 3)
        precondition(SurfaceVideo.initialIndex(in: sources, keeping: "gone") == 3)
        for i in sources.indices {
            precondition(SurfaceVideo.initialIndex(in: sources, keeping: sources[i]) == i)
        }
        precondition(SurfaceVideo.initialIndex(in: [ir, rear], keeping: nil) == 1)
        precondition(SurfaceVideo.initialIndex(in: [ir], keeping: nil) == 0)
        precondition(SurfaceVideo.initialIndex(in: [], keeping: nil) == nil)
        let center = NotificationCenter(), session = AVCaptureSession()
        let old = PreviewMailbox(), next = PreviewMailbox()
        let event = AVCaptureSession.runtimeErrorNotification
        var errors = [Int]()
        var observer: PreviewErrors? = PreviewErrors(session: session, mailbox: old, center: center) { errors.append(1) }
        precondition(observer != nil)
        center.post(name: event, object: session)
        old.stop()
        observer = PreviewErrors(session: session, mailbox: next, center: center) { errors.append(2) }
        center.post(name: event, object: AVCaptureSession())
        center.post(name: event, object: session)
        withExtendedLifetime(observer) {}
        observer = nil
        center.post(name: event, object: session)
        var done = false
        DispatchQueue.main.async { done = true }
        let until = Date(timeIntervalSinceNow: 2)
        while !done && Date() < until { RunLoop.main.run(until: Date(timeIntervalSinceNow: 0.01)) }
        precondition(done && errors == [2] && next.accepting && !session.isRunning)
        print("Viewer: retained selection, preferred RGB and isolated delayed errors passed.")
    }

    static func infraredContrast() {
        var pixel: CVPixelBuffer?
        let options = [kCVPixelBufferBytesPerRowAlignmentKey as String: 4096] as CFDictionary
        precondition(CVPixelBufferCreate(nil, 640, 480, kCVPixelFormatType_32BGRA, options, &pixel) == 0)
        let p = pixel!
        func make(_ low: UInt8, _ high: UInt8, colored: Bool = false) -> SurfaceFrame {
            precondition(CVPixelBufferLockBaseAddress(p, []) == 0)
            let bpl = CVPixelBufferGetBytesPerRow(p)
            let base = CVPixelBufferGetBaseAddress(p)!
            memset(base, 238, bpl * 480)
            for y in 0..<480 {
                let row = base.advanced(by: y * bpl)
                memset(row, Int32(low), 4*320)
                memset(row.advanced(by: 4*320), Int32(high), 4*320)
                memset(row, 0, 4)
                memset(row.advanced(by: 4*639), 255, 4)
            }
            if colored { base.storeBytes(of: UInt8(1), as: UInt8.self) }
            precondition(CVPixelBufferUnlockBaseAddress(p, []) == 0)
            return SurfaceFrame(p, from: .infrared)!
        }
        for (a,b) in [(0,0),(100,100),(100,107),(255,255),(0,255),(7,255)] {
            precondition(make(UInt8(a),UInt8(b)).infraredContrast == nil)
        }
        precondition(make(20,80,colored: true).infraredContrast == nil)
        let frame = make(20,40)
        precondition(frame.minimum == 0 && frame.maximum == 255)
        let contrast = frame.infraredContrast!
        precondition(contrast.width == 640 && contrast.height == 480 && contrast.bytesPerRow == 640)
        precondition(SurfaceFrame(p, from: .front)?.infraredContrast == nil)
        _ = make(0,0) // Both displays must be independent of the original CMIO slot.
        let raw = frame.image.dataProvider!.data!
        let adjusted = contrast.dataProvider!.data!
        precondition(frame.image.bytesPerRow == 4*640 && CFDataGetLength(raw) == 4*640*480)
        precondition(CFDataGetBytePtr(raw)[4*640] == 0 && CFDataGetBytePtr(raw)[4*640+4] == 20)
        precondition(CFDataGetBytePtr(raw)[4] == 20 && CFDataGetBytePtr(raw)[320*4] == 40)
        withExtendedLifetime(adjusted) {
            let result = CFDataGetBytePtr(adjusted)!
            for y in 0..<480 {
                precondition(result[640*y] == 0 && result[640*y+639] == 255)
                precondition(result[640*y+1] == 80 && result[640*y+320] == 159)
            }
        }
        print("IR still: original, bounded contrast, outliers, padding and pool reuse passed.")
    }

    static func infrared() {
        let id = SurfaceVideo.infrared.rawValue
        let color = [SurfaceVideo.front.rawValue, SurfaceVideo.rear.rawValue, "unrelated"]
        for inputs in [color + [id], [id] + color, [id], [id.lowercased()]] {
            let chosen = SurfaceVideo.infraredInput(in: inputs, id: { $0 })
            precondition(chosen.count == 1 && chosen[0].uppercased() == id)
        }
        for inputs in [[], color, color + [id, id.lowercased()]] {
            precondition(SurfaceVideo.infraredInput(in: inputs, id: { $0 }).isEmpty)
        }
        func check(_ deadline: Any?, _ status: String? = "armed",
                   _ pattern: String? = "OV7251 vertical bars verified") -> InfraredStatus {
            InfraredStatus(status: status, pattern: pattern, deadline: deadline, now: 100)
        }
        precondition(check(101) == .ready(seconds: 1) && check(30_000_100) == .ready(seconds: 30))
        for n in 1...30 {
            let edge = 100 + n * 1_000_000
            let last = check(edge)
            precondition(last.canCapture && last == .ready(seconds: UInt64(n)))
            precondition(last.label.contains("(\(n) s)"))
            precondition(check(edge - 999_999) == last)
            if n < 30 { precondition(check(edge + 1) == .ready(seconds: UInt64(n + 1))) }
        }
        precondition(!check(100).canCapture && !check(0).canCapture && !check(-1).canCapture)
        precondition(!check(101, "consumed").canCapture && !check(101, "locked").canCapture)
        precondition(check(100) == .expired && check(30_000_101) == .locked)
        precondition(check(101.0) == .locked && check("101") == .locked && check(true) == .locked)
        precondition(check(nil) == .locked && check(-1) == .locked && check(101, "armed", nil) == .locked)
        precondition(check(101, "tested") == .locked && check(nil, "expired") == .expired)
        precondition(check(101, "consumed") == .used && check(nil, "passive exposure stopped") == .stopped)
        precondition(check(nil, "tested") == .waiting && check(nil, "tested", nil) == .locked)
        for phase in [InfraredStatus.locked, .waiting] {
            precondition(!phase.canCapture && phase.refreshDelay(after: 119) == 1)
            precondition(phase.refreshDelay(after: 120) == nil)
        }
        precondition(check(101).refreshDelay(after: 120) == 0.5)
        for phase in [InfraredStatus.expired, .used, .stopped] {
            precondition(!phase.canCapture && phase.refreshDelay(after: 0) == nil)
            precondition(!phase.label.contains("complete"))
        }
        func reading(_ service: UInt64 = 42, _ until: UInt64 = 1_000_010, _ now: UInt64 = 100,
                     status: String = "armed", abi: Any = 1) -> InfraredReading {
            InfraredReading(service: service, properties: [
                "InfraredPreviewABI": abi, "InfraredPreviewStatus": status,
                "InfraredPreviewDeadlineUS": until, "InfraredPatternStatus": "OV7251 vertical bars verified"
            ], now: now)
        }
        let shown = reading()
        precondition(shown.approval != nil && reading(42, 1_000_010, 1_000_009).approval == shown.approval)
        for other in [reading(43), reading(42, 1_000_011)] {
            precondition(other.status == shown.status && other.approval != shown.approval)
        }
        for invalid in [InfraredReading.locked, reading(0), reading(42, 100), reading(42, 30_000_101),
                        reading(status: "consumed"), reading(status: "expired"), reading(status: "tested"),
                        reading(abi: true), reading(abi: 1.0), reading(abi: "1"), reading(abi: 2)] {
            precondition(invalid.approval == nil && !invalid.status.canCapture)
        }
    }
    static func quality() {
        let suite = "art.lazying.orchard.test." + UUID().uuidString
        let defaults = UserDefaults(suiteName: suite)!
        defer { defaults.removePersistentDomain(forName: suite) }
        let front = CameraSelection(sensor: .front, defaults: defaults)
        let rear = CameraSelection(sensor: .rear, defaults: defaults)
        let device = FakeControl(CameraQuality.original)
        let mirror = FakeControl(CameraMirror.mirrored)
        let selfie = FakeControl(CameraMirror.normal)
        precondition(SurfaceMirrorControl(deviceID: "unrelated") == nil)
        precondition(front.apply(nil, to: selfie) == .normal && selfie.writes == 0)
        precondition(front.apply(.mirrored, to: selfie) == .mirrored && selfie.writes == 1)
        precondition(rear.apply(nil, to: mirror) == .mirrored && mirror.writes == 0)
        precondition(rear.apply(.normal, to: mirror) == .normal && mirror.writes == 1)
        selfie.live = .normal
        precondition(front.apply(nil, to: selfie) == .mirrored && selfie.writes == 2)
        mirror.live = .mirrored
        precondition(rear.apply(nil, to: mirror) == .normal && mirror.writes == 2)
        precondition(SurfaceQualityControl(deviceID: "USB") == nil)
        precondition(front.apply(nil, to: device) == .original && device.writes == 0)
        device.accepts = false
        precondition(front.apply(.enhanced, to: device) == .original)
        device.accepts = true
        device.confirms = false
        precondition(front.apply(.enhanced, to: device) == .original)
        device.confirms = true
        precondition(front.apply(nil, to: device) == .original && device.writes == 2)
        precondition(front.apply(.enhanced, to: device) == .enhanced)
        device.live = .original
        precondition(rear.apply(nil, to: device) == .original && device.writes == 3)
        precondition(front.apply(nil, to: device) == .enhanced)
        precondition(front.apply(.original, to: device) == .original && device.writes == 5)
        device.live = nil
        precondition(front.apply(.enhanced, to: device) == nil && device.writes == 5)
    }
    static func sample(_ width: Int = 4, _ height: Int = 4, value: Int32 = 0) -> CMSampleBuffer {
        var image: CVPixelBuffer?
        precondition(CVPixelBufferCreate(nil, width, height, kCVPixelFormatType_32BGRA, nil, &image) == 0)
        precondition(CVPixelBufferLockBaseAddress(image!, []) == 0)
        memset(CVPixelBufferGetBaseAddress(image!)!, value, height * CVPixelBufferGetBytesPerRow(image!))
        precondition(CVPixelBufferUnlockBaseAddress(image!, []) == 0)
        var format: CMVideoFormatDescription?
        precondition(CMVideoFormatDescriptionCreateForImageBuffer(allocator: nil, imageBuffer: image!,
                                                                  formatDescriptionOut: &format) == 0)
        var timing = CMSampleTimingInfo(duration: .invalid, presentationTimeStamp: .zero,
                                        decodeTimeStamp: .invalid)
        var result: CMSampleBuffer?
        precondition(CMSampleBufferCreateReadyWithImageBuffer(allocator: nil, imageBuffer: image!,
            formatDescription: format!, sampleTiming: &timing, sampleBufferOut: &result) == 0)
        return result!
    }
    static func delivery() {
        for sensor in [SurfaceVideo.front, .rear, .infrared] {
            let width = sensor == .rear ? 800 : 640, height = sensor == .rear ? 600 : 480
            let once = sensor == .infrared
            let mailbox = PreviewMailbox(firstOnly: once)
            var reports = 0
            let witness = FirstVideoFrame(sensor: sensor, mailbox: mailbox) { reports += 1 }
            func send(_ s: CMSampleBuffer) { witness.accept(s) { preconditionFailure() } }
            let bad = sample(width, height)
            CMSampleBufferInvalidate(bad)
            send(bad)
            send(sample())
            send(sample(sensor == .rear ? 640 : 800, sensor == .rear ? 480 : 600))
            precondition(reports == 0 && mailbox.accepting)
            send(sample(width, height, value: 80))
            send(sample(width, height, value: 90))
            precondition(reports == 1 && mailbox.take()?.average == (once ? 80 : 90))
            send(sample(width, height, value: 100))
            precondition(reports == (once ? 1 : 2))
            mailbox.stop()
            send(sample(width, height, value: 110))
            precondition(mailbox.take() == nil && reports == (once ? 1 : 2))
        }
        print("Sensor delegates: invalid, superseded, single-shot and late samples passed.")
    }
    static func main() {
        switching()
        quality()
        delivery()
#if ORCHARD_FORMAT_TEST
        func valid(_ sensor: SurfaceVideo, _ w: Int, _ h: Int,
                   _ min: Double = 24, _ max: Double = 24, _ codec: FourCharCode = kCVPixelFormatType_32BGRA) -> Bool {
            PublishedVideo.valid(sensor, width: w, height: h, subtype: codec, minimum: min, maximum: max)
        }
        precondition(valid(.front, 640, 480) && valid(.rear, 800, 600))
        precondition(valid(.infrared, 640, 480, 1, 1) && !valid(.infrared, 640, 480))
        precondition(!valid(.infrared, 800, 600, 1, 1) && !valid(.front, 640, 480, 1, 1))
        precondition(!valid(.front, 320, 240) && !valid(.rear, 640, 480))
        precondition(!valid(.front, 800, 600) && !valid(.rear, 800, 600, 1, 24))
        precondition(!valid(.front, 640, 480, 24, 60) && !valid(.rear, 800, 600, 24, 24, 0))
        let frontDevice = PublishedVideo(sensor: .front, connected: true, expectedName: true, format: true)
        let rearDevice = PublishedVideo(sensor: .rear, connected: true, expectedName: true, format: true)
        print("Synthetic format checks, including intentional negative cases:")
        precondition(PublishedVideo.check([frontDevice, rearDevice], .rear, required: true))
        precondition(PublishedVideo.check([frontDevice], .rear, required: false))
        precondition(!PublishedVideo.check([frontDevice], .rear, required: true))
        precondition(!PublishedVideo.check([rearDevice, rearDevice], .rear, required: true))
        precondition(!PublishedVideo.check([rearDevice], .rear, required: false))
        let irDevice = PublishedVideo(sensor: .infrared, connected: true, expectedName: true, format: true)
        precondition(PublishedVideo.check([irDevice], .infrared, required: true, sealed: true))
        precondition(!PublishedVideo.check([irDevice], .infrared, required: false))
        precondition(!PublishedVideo.check([irDevice, irDevice], .infrared, required: true, sealed: true))
        precondition(!PublishedVideo.check([rearDevice], .rear, required: true, sealed: true))
        let disconnected = PublishedVideo(sensor: .front, connected: false, expectedName: true, format: true)
        precondition(!PublishedVideo.check([disconnected], .front, required: true))
#endif
        infrared()
        infraredContrast()
        precondition(SurfaceFrame(CMSampleBufferGetImageBuffer(sample())!, from: .front) == nil)
        precondition(SurfaceVideo(deviceID: "Surface Rear Camera") == nil)
        precondition(SurfaceVideo(deviceID: "0a359d7e-f6bf-4793-922c-4ec2a896fbe0") == .front)
        precondition(SurfaceVideo(deviceID: "2e2dc61f-35a3-42df-ae78-34a0d06559b7") == .rear)
        var image: CVPixelBuffer?
        let options = [kCVPixelBufferBytesPerRowAlignmentKey as String: 512] as CFDictionary
        precondition(CVPixelBufferCreate(nil, 320, 240, kCVPixelFormatType_32BGRA, options, &image) == 0)
        let pixel = image!
        func paint(_ value: UInt8) {
            precondition(CVPixelBufferLockBaseAddress(pixel, []) == 0)
            let stride = CVPixelBufferGetBytesPerRow(pixel)
            let base = CVPixelBufferGetBaseAddress(pixel)!
            memset(base, 255, stride * 240) // Padding is deliberately bright.
            for y in 0..<240 {
                memset(base.advanced(by: y*stride), 0, 640)
                memset(base.advanced(by: y*stride+640), Int32(value), 640)
            }
            precondition(CVPixelBufferUnlockBaseAddress(pixel, []) == 0)
        }
        paint(0)
        let black = SurfaceFrame(pixel, from: .front)!
        precondition(black.maximum == 0 && black.average == 0)
        paint(255)
        let split = SurfaceFrame(pixel, from: .front)!
        precondition(split.minimum == 0 && split.maximum == 255 && split.average == 127)
        precondition(CFDataGetBytePtr(black.image.dataProvider!.data!)[640] == 0)
        precondition(CFDataGetBytePtr(split.image.dataProvider!.data!)[640] == 255)
        var full: CVPixelBuffer?
        precondition(CVPixelBufferCreate(nil, 640, 480, kCVPixelFormatType_32BGRA, nil, &full) == 0)
        precondition(SurfaceFrame(full!, from: .front)?.image.width == 640)
        precondition(SurfaceFrame(full!, from: .infrared)?.image.width == 640)
        precondition(SurfaceFrame(pixel, from: .infrared) == nil)
        precondition(SurfaceFrame(full!, from: .rear) == nil)
        var rear: CVPixelBuffer?
        precondition(CVPixelBufferCreate(nil, 800, 600, kCVPixelFormatType_32BGRA, options, &rear) == 0)
        precondition(SurfaceFrame(rear!, from: .front) == nil)
        let frame = SurfaceFrame(rear!, from: .rear)!
        precondition(frame.image.width == 800 && frame.image.height == 600)
        precondition(frame.image.bytesPerRow == 3200)
        let single = PreviewMailbox(firstOnly: true)
        precondition(single.accepting && single.offer(black) && !single.accepting)
        precondition(!single.offer(split) && single.take()?.maximum == 0)
        precondition(!single.offer(black) && single.take() == nil)
        let canceled = PreviewMailbox(firstOnly: true)
        precondition(canceled.offer(black))
        canceled.stop()
        precondition(!canceled.accepting && canceled.take() == nil)
        let box = PreviewMailbox()
        precondition(box.offer(black))
        for _ in 0..<240 { precondition(!box.offer(black)) }
        precondition(!box.offer(split) && box.take()?.average == 127 && box.take() == nil)
        precondition(box.offer(black))
        box.stop()
        precondition(!box.accepting && box.take() == nil && !box.offer(split))
        let next = PreviewMailbox()
        precondition(next.offer(frame) && next.take()?.image.height == 600)
        var reported = 0, disabled = 0
        let witness = FirstVideoFrame(sensor: nil, mailbox: PreviewMailbox()) { reported += 1 }
        let bad = sample()
        CMSampleBufferInvalidate(bad)
        witness.accept(bad) { disabled += 1 }
        precondition(reported == 0 && disabled == 0)
        for _ in 0..<2 { witness.accept(sample()) { disabled += 1 } }
        precondition(reported == 1 && disabled == 1)
        print("Preview format, newest-frame delivery and stop isolation passed (fixtures only).")
    }
}
