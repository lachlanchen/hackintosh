import AVFoundation

@main struct ViewerFrameTest {
    static func sample() -> CMSampleBuffer {
        var image: CVPixelBuffer?
        precondition(CVPixelBufferCreate(nil, 4, 4, kCVPixelFormatType_32BGRA, nil, &image) == 0)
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
    static func main() {
        precondition(SurfaceFrame(CMSampleBufferGetImageBuffer(sample())!) == nil)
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
        let black = SurfaceFrame(pixel)!
        precondition(black.maximum == 0 && black.average == 0)
        paint(255)
        let split = SurfaceFrame(pixel)!
        precondition(split.minimum == 0 && split.maximum == 255 && split.average == 127)
        precondition(CFDataGetBytePtr(black.image.dataProvider!.data!)[640] == 0)
        precondition(CFDataGetBytePtr(split.image.dataProvider!.data!)[640] == 255)
        var full: CVPixelBuffer?
        precondition(CVPixelBufferCreate(nil, 640, 480, kCVPixelFormatType_32BGRA, nil, &full) == 0)
        precondition(SurfaceFrame(full!)?.image.width == 640)
        var reported = 0, disabled = 0
        let witness = FirstVideoFrame { reported += 1 }
        let bad = sample()
        CMSampleBufferInvalidate(bad)
        witness.accept(bad) { disabled += 1 }
        precondition(reported == 0 && disabled == 0)
        for _ in 0..<2 { witness.accept(sample()) { disabled += 1 } }
        precondition(reported == 1 && disabled == 1)
        print("Preview waits for one valid image sample (fixture only).")
    }
}
