import AVFoundation
import CoreGraphics

enum InfraredStatus: Equatable {
    case locked, ready, expired, used

    init(status: String?, pattern: String?, deadline: Any?, now: UInt64) {
        switch status {
        case "armed":
            guard pattern == "OV7251 vertical bars verified",
                  let until = deadline as? NSNumber, CFGetTypeID(until) == CFNumberGetTypeID(),
                  !CFNumberIsFloatType(until) else { self = .locked; return }
            let limit = until.uint64Value
            guard limit > now else { self = .expired; return }
            self = limit - now <= 30_000_000 ? .ready : .locked
        case "expired": self = .expired
        case "consumed", "passive exposure stopped": self = .used
        default: self = .locked
        }
    }

    var label: String {
        switch self {
        case .locked: return "Infrared preview locked"
        case .ready: return "One infrared still available"
        case .expired: return "Infrared preview expired"
        case .used: return "Infrared preview complete"
        }
    }
}

enum SurfaceVideo: String {
    case front = "0A359D7E-F6BF-4793-922C-4EC2A896FBE0"
    case rear = "2E2DC61F-35A3-42DF-AE78-34A0D06559B7"
    case infrared = "89DB8D0C-2637-484F-B21D-75434D4F1E01"

    init?(deviceID: String) { self.init(rawValue: deviceID.uppercased()) }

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
        let bytes = Data(bytes: base, count: stride*h)
        let layout = CGBitmapInfo.byteOrder32Little.union(CGBitmapInfo(rawValue: CGImageAlphaInfo.noneSkipFirst.rawValue))
        guard let provider = CGDataProvider(data: bytes as CFData),
              let image = CGImage(width: w, height: h, bitsPerComponent: 8, bitsPerPixel: 32,
                  bytesPerRow: stride, space: CGColorSpaceCreateDeviceRGB(), bitmapInfo: layout,
                  provider: provider, decode: nil, shouldInterpolate: true, intent: .defaultIntent) else { return nil }
        self.image = image
    }
}

// AVFoundation's late-frame discard does not bound work already queued on the UI.
// Each preview gets its own mailbox, including when switching sensors.
final class PreviewMailbox {
    private let lock = NSLock()
    private var latest: SurfaceFrame?
    private var stopped = false

    // Only the transition from empty to full needs a main-queue callback.
    func offer(_ frame: SurfaceFrame) -> Bool {
        lock.lock(); defer { lock.unlock() }
        guard !stopped else { return false }
        let schedule = latest == nil
        latest = frame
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

// Other cameras use the preview layer and need only a one-time delivery check.
final class FirstVideoFrame: NSObject, AVCaptureVideoDataOutputSampleBufferDelegate {
    private var received: (() -> Void)?
    private let sensor: SurfaceVideo?
    var surfaceDisplay: ((SurfaceFrame) -> Void)?
    init(sensor: SurfaceVideo? = nil, _ received: @escaping () -> Void) {
        self.sensor = sensor
        self.received = received
    }

    func accept(_ sample: CMSampleBuffer, disableOutput: () -> Void) {
        guard let received, CMSampleBufferIsValid(sample), CMSampleBufferDataIsReady(sample),
              CMSampleBufferGetNumSamples(sample) == 1,
              CMSampleBufferGetImageBuffer(sample) != nil else { return }
        self.received = nil
        disableOutput()
        received()
    }

    func captureOutput(_ output: AVCaptureOutput, didOutput sampleBuffer: CMSampleBuffer,
                       from connection: AVCaptureConnection) {
        if let sensor {
            guard let surfaceDisplay, CMSampleBufferIsValid(sampleBuffer), CMSampleBufferDataIsReady(sampleBuffer),
                  CMSampleBufferGetNumSamples(sampleBuffer) == 1,
                  let pixel = CMSampleBufferGetImageBuffer(sampleBuffer),
                  let frame = SurfaceFrame(pixel, from: sensor) else { return }
            surfaceDisplay(frame)
        } else {
            accept(sampleBuffer) { connection.isEnabled = false }
        }
    }
}
