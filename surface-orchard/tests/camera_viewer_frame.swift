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
