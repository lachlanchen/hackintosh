import AVFoundation
import CoreGraphics

enum InfraredStatus: Equatable {
    case locked, waiting, ready(seconds: UInt64), expired, used, stopped

    init(status: String?, pattern: String?, deadline: Any?, now: UInt64) {
        switch status {
        case "armed":
            guard pattern == "OV7251 vertical bars verified",
                  let until = deadline as? NSNumber, CFGetTypeID(until) == CFNumberGetTypeID(),
                  !CFNumberIsFloatType(until), until.int64Value > 0 else { self = .locked; return }
            let limit = until.uint64Value
            guard limit > now else { self = .expired; return }
            let remaining = limit - now
            guard remaining <= 30_000_000 else { self = .locked; return }
            self = .ready(seconds: (remaining + 999_999) / 1_000_000)
        case "tested" where pattern == "OV7251 vertical bars verified" && deadline == nil:
            self = .waiting
        case "expired": self = .expired
        case "consumed": self = .used
        case "passive exposure stopped": self = .stopped
        default: self = .locked
        }
    }

    var canCapture: Bool {
        if case .ready = self { return true }
        return false
    }

    // UI polling has its own limit, unrelated to the driver's one-use ticket.
    func refreshDelay(after checks: Int) -> TimeInterval? {
        switch self {
        case .locked, .waiting: return checks < 120 ? 1 : nil
        case .ready: return 0.5
        case .expired, .used, .stopped: return nil
        }
    }

    var label: String {
        switch self {
        case .locked: return "Infrared preview locked"
        case .waiting: return "Awaiting approval for one infrared still"
        case .ready(let seconds): return "One infrared still available (\(seconds) s)"
        case .expired: return "Infrared preview expired"
        case .used: return "Infrared request used"
        case .stopped: return "Infrared exposure stopped"
        }
    }
}

// A permission prompt or a busy session queue can outlive the approval the
// user clicked. A later approval (even in the same second) is a new action.
struct InfraredReading {
    struct Approval: Equatable {
        fileprivate let service, deadline: UInt64
    }
    let status: InfraredStatus
    let approval: Approval?
    static let locked = InfraredReading(service: 0, properties: [:], now: 0)

    init(service: UInt64, properties: [String: Any], now: UInt64) {
        guard service != 0, let abi = properties["InfraredPreviewABI"] as? NSNumber,
              CFGetTypeID(abi) == CFNumberGetTypeID(), !CFNumberIsFloatType(abi), abi == 1 else {
            status = .locked; approval = nil; return
        }
        let deadline = properties["InfraredPreviewDeadlineUS"]
        status = InfraredStatus(status: properties["InfraredPreviewStatus"] as? String,
                                pattern: properties["InfraredPatternStatus"] as? String,
                                deadline: deadline, now: now)
        if status.canCapture, let until = deadline as? NSNumber {
            approval = Approval(service: service, deadline: until.uint64Value)
        } else {
            approval = nil
        }
    }
}

enum SurfaceVideo: String {
    case front = "0A359D7E-F6BF-4793-922C-4EC2A896FBE0"
    case rear = "2E2DC61F-35A3-42DF-AE78-34A0D06559B7"
    case infrared = "89DB8D0C-2637-484F-B21D-75434D4F1E01"

    init?(deviceID: String) { self.init(rawValue: deviceID.uppercased()) }

    static func initialIndex(in ids: [String], keeping selected: String?) -> Int? {
        if let selected, let index = ids.firstIndex(of: selected) { return index }
        for preferred in [SurfaceVideo.front, .rear] {
            if let index = ids.firstIndex(where: { SurfaceVideo(deviceID: $0) == preferred }) { return index }
        }
        return ids.indices.first
    }

    // A color stream consumes a pending one-shot IR ticket. Never fall
    // back to the first enumerated camera if the IR endpoint disappears.
    static func infraredInput<T>(in inputs: [T], id: (T) -> String) -> [T] {
        let matches = inputs.filter { SurfaceVideo(deviceID: id($0)) == .infrared }
        return matches.count == 1 ? matches : []
    }

    func supports(width: Int, height: Int) -> Bool {
        switch self {
        case .front: return (width == 320 && height == 240) || (width == 640 && height == 480)
        case .rear: return width == 800 && height == 600
        case .infrared: return width == 640 && height == 480
        }
    }
}

// Keep an owned copy for display so we don't retain a slot in the CMIO buffer pool.
struct SurfaceFrame {
    let image: CGImage
    let infraredContrast: CGImage?
    let minimum, maximum, average: Int

    init?(_ pixel: CVPixelBuffer, from sensor: SurfaceVideo) {
        let w = CVPixelBufferGetWidth(pixel), h = CVPixelBufferGetHeight(pixel)
        guard sensor.supports(width: w, height: h),
              CVPixelBufferGetPixelFormatType(pixel) == kCVPixelFormatType_32BGRA,
              CVPixelBufferLockBaseAddress(pixel, .readOnly) == kCVReturnSuccess else { return nil }
        defer { CVPixelBufferUnlockBaseAddress(pixel, .readOnly) }
        let stride = CVPixelBufferGetBytesPerRow(pixel)
        guard let base = CVPixelBufferGetBaseAddress(pixel), stride >= 4*w,
              stride <= CVPixelBufferGetDataSize(pixel)/h else { return nil }
        var low = 255, high = 0, sum = 0
        for y in 0..<h {
            let row = base.advanced(by: y*stride).assumingMemoryBound(to: UInt8.self)
            for x in 0..<w {
                let i = 4*x
                let luma = (Int(row[i])*29 + Int(row[i+1])*150 + Int(row[i+2])*77) >> 8
                low = min(low, luma); high = max(high, luma); sum += luma
            }
        }
        minimum = low; maximum = high; average = sum/(w*h)
        // Pixel buffers can carry unrelated bytes between rows. Keep only
        // visible pixels in the independently owned display copy.
        let rowBytes = w * 4
        let bytes: Data
        if stride == rowBytes {
            bytes = Data(bytes: base, count: rowBytes*h)
        } else {
            var packed = Data(count: rowBytes*h)
            packed.withUnsafeMutableBytes { (out: UnsafeMutableRawBufferPointer) in
                for y in 0..<h {
                    out.baseAddress!.advanced(by: y*rowBytes)
                        .copyMemory(from: base.advanced(by: y*stride), byteCount: rowBytes)
                }
            }
            bytes = packed
        }
        let layout = CGBitmapInfo.byteOrder32Little.union(CGBitmapInfo(rawValue: CGImageAlphaInfo.noneSkipFirst.rawValue))
        guard let provider = CGDataProvider(data: bytes as CFData),
              let image = CGImage(width: w, height: h, bitsPerComponent: 8, bitsPerPixel: 32,
                  bytesPerRow: rowBytes, space: CGColorSpaceCreateDeviceRGB(), bitmapInfo: layout,
                  provider: provider, decode: nil, shouldInterpolate: true, intent: .defaultIntent) else { return nil }
        self.image = image
        infraredContrast = sensor == .infrared
            ? Self.contrast(base, width: w, height: h, stride: stride) : nil
    }

    // Adjust only the displayed monochrome still. Exclude the outer
    // 0.5% at each end so a few stuck pixels cannot set the contrast.
    // Reject flat/noisy or already full-range images and cap gain at 4x.
    private static func contrast(_ base: UnsafeRawPointer, width: Int, height: Int,
                                 stride: Int) -> CGImage? {
        var counts = [Int](repeating: 0, count: 256)
        let pixels = base.assumingMemoryBound(to: UInt8.self)
        for y in 0..<height {
            let row = pixels.advanced(by: y * stride)
            for x in 0..<width {
                let i = 4 * x
                guard row[i] == row[i+1], row[i] == row[i+2] else { return nil }
                counts[Int(row[i])] += 1
            }
        }
        let tail = width * height / 200
        func edge(_ first: Int, _ step: Int) -> Int {
            var left = tail, i = first
            while left >= counts[i] { left -= counts[i]; i += step }
            return i
        }
        let low = edge(0, 1), high = edge(255, -1)
        guard (8..<248).contains(high - low) else { return nil }
        let span = max(64, high - low)
        let black = max(0, min(255 - span, (low + high - span) / 2))
        let lut = (0..<256).map { UInt8(clamping: (($0 - black) * 255 + span / 2) / span) }
        var gray = Data(count: width * height)
        gray.withUnsafeMutableBytes { (buffer: UnsafeMutableRawBufferPointer) in
            for y in 0..<height {
                let row = pixels.advanced(by: y * stride)
                for x in 0..<width { buffer[y * width + x] = lut[Int(row[4*x])] }
            }
        }
        guard let provider = CGDataProvider(data: gray as CFData) else { return nil }
        return CGImage(width: width, height: height, bitsPerComponent: 8, bitsPerPixel: 8,
                       bytesPerRow: width, space: CGColorSpaceCreateDeviceGray(),
                       bitmapInfo: CGBitmapInfo(rawValue: CGImageAlphaInfo.none.rawValue),
                       provider: provider, decode: nil, shouldInterpolate: true, intent: .defaultIntent)
    }
}

// AVFoundation's late-frame discard does not bound work already queued on the UI.
// Each preview gets its own mailbox, including when switching sensors.
final class PreviewMailbox {
    private let lock = NSLock()
    private let firstOnly: Bool
    private var latest: SurfaceFrame?
    private var stopped = false

    init(firstOnly: Bool = false) { self.firstOnly = firstOnly }

    var accepting: Bool {
        lock.lock(); defer { lock.unlock() }
        return !stopped
    }

    // Only the transition from empty to full needs a main-queue callback.
    func offer(_ frame: SurfaceFrame) -> Bool {
        lock.lock(); defer { lock.unlock() }
        guard !stopped else { return false }
        let schedule = latest == nil
        latest = frame
        if firstOnly { stopped = true }
        return schedule
    }

    func take() -> SurfaceFrame? {
        lock.lock(); defer { lock.unlock() }
        defer { latest = nil }
        return latest
    }

    func stop() {
        lock.lock(); defer { lock.unlock() }
        stopped = true
        latest = nil
    }
}

// The same AVCaptureSession is reused. Ignore notifications already queued
// for an input that was stopped or replaced before the UI could handle them.
final class PreviewErrors {
    private var token: NSObjectProtocol?
    private let center: NotificationCenter

    init(session: AVCaptureSession, mailbox: PreviewMailbox, center: NotificationCenter = .default,
         onError: @escaping () -> Void) {
        self.center = center
        token = center.addObserver(forName: AVCaptureSession.runtimeErrorNotification,
                                   object: session, queue: nil) { [weak mailbox] _ in
            DispatchQueue.main.async {
                guard mailbox?.accepting == true else { return }
                onError()
            }
        }
    }

    deinit { if let token { center.removeObserver(token) } }
}

// Other cameras use the preview layer and need only a one-time delivery check.
final class FirstVideoFrame: NSObject, AVCaptureVideoDataOutputSampleBufferDelegate {
    private var received: (() -> Void)?
    private let sensor: SurfaceVideo?
    private let mailbox: PreviewMailbox
    init(sensor: SurfaceVideo?, mailbox: PreviewMailbox, _ received: @escaping () -> Void) {
        self.sensor = sensor
        self.mailbox = mailbox
        self.received = received
    }

    func accept(_ sample: CMSampleBuffer, disableOutput: () -> Void) {
        guard let received, mailbox.accepting, CMSampleBufferIsValid(sample), CMSampleBufferDataIsReady(sample),
              CMSampleBufferGetNumSamples(sample) == 1,
              let pixel = CMSampleBufferGetImageBuffer(sample) else { return }
        if let sensor {
            guard let frame = SurfaceFrame(pixel, from: sensor), mailbox.offer(frame) else { return }
        } else {
            self.received = nil
            disableOutput()
        }
        received()
    }

    func captureOutput(_ output: AVCaptureOutput, didOutput sampleBuffer: CMSampleBuffer,
                       from connection: AVCaptureConnection) {
        accept(sampleBuffer) { connection.isEnabled = false }
    }
}
