import AVFoundation

// This output confirms delivery alongside the preview layer; it never copies pixels.
final class FirstVideoFrame: NSObject, AVCaptureVideoDataOutputSampleBufferDelegate {
    private var received: (() -> Void)?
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
        accept(sampleBuffer) { connection.isEnabled = false }
    }
}
