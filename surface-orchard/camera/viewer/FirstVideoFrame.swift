import AVFoundation
import CoreGraphics

// The Surface extension delivers isolated BGRA exposures, not a continuous video clock.
// Keep an owned copy for display so we don't retain a slot in the CMIO buffer pool.
struct SurfaceFrame {
    static let deviceID = "0A359D7E-F6BF-4793-922C-4EC2A896FBE0"
    let image: CGImage
    let minimum, maximum, average: Int

    init?(_ pixel: CVPixelBuffer) {
        let w = CVPixelBufferGetWidth(pixel), h = CVPixelBufferGetHeight(pixel)
        guard (w == 320 && h == 240) || (w == 640 && h == 480),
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

// Other cameras use the preview layer and need only a one-time delivery check.
final class FirstVideoFrame: NSObject, AVCaptureVideoDataOutputSampleBufferDelegate {
    private var received: (() -> Void)?
    var surfaceDisplay: ((SurfaceFrame) -> Void)?
    init(_ received: @escaping () -> Void) { self.received = received }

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
        if let surfaceDisplay {
            guard CMSampleBufferIsValid(sampleBuffer), CMSampleBufferDataIsReady(sampleBuffer),
                  CMSampleBufferGetNumSamples(sampleBuffer) == 1,
                  let pixel = CMSampleBufferGetImageBuffer(sampleBuffer),
                  let frame = SurfaceFrame(pixel) else { return }
            surfaceDisplay(frame)
        } else {
            accept(sampleBuffer) { connection.isEnabled = false }
        }
    }
}
