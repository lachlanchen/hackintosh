import AVFoundation

// Only read the public device inventory. Never create a capture session, open
// a camera, request permission or print names/IDs for other people's devices.
struct PublishedVideo {
    let sensor: SurfaceVideo
    let connected, expectedName, format: Bool
}

extension PublishedVideo {
    init?(device: AVCaptureDevice) {
        guard let kind = SurfaceVideo(deviceID: device.uniqueID) else { return nil }
        sensor = kind
        connected = device.isConnected
        let target = kind == .infrared ? "Surface Infrared Camera" :
            (kind == .rear ? "Surface Rear Camera" : "Surface Front Camera")
        expectedName = device.localizedName == target
        guard device.formats.count == 1, let f = device.formats.first,
              f.videoSupportedFrameRateRanges.count == 1,
              let range = f.videoSupportedFrameRateRanges.first else {
            format = false
            return
        }
        let size = CMVideoFormatDescriptionGetDimensions(f.formatDescription)
        format = Self.valid(kind, width: Int(size.width), height: Int(size.height),
                            subtype: CMFormatDescriptionGetMediaSubType(f.formatDescription),
                            minimum: range.minFrameRate, maximum: range.maxFrameRate)
    }

    static func valid(_ kind: SurfaceVideo, width: Int, height: Int, subtype: FourCharCode,
                      minimum: Double, maximum: Double) -> Bool {
        let rate = kind == .infrared ? 1.0 : 24.0
        return kind.supports(width: width, height: height) && width >= 640 &&
            subtype == kCVPixelFormatType_32BGRA && minimum == rate && maximum == rate
    }

    static func check(_ devices: [PublishedVideo], _ kind: SurfaceVideo, required: Bool,
                      sealed: Bool = false) -> Bool {
        guard !sealed || (required && kind == .infrared) else { return false }
        let matches = devices.filter { $0.sensor == kind }
        let title = kind == .infrared ? "Infrared" : (kind == .rear ? "Rear" : "Front")
        guard required else {
            print(title, matches.isEmpty ? "not published (expected on this boot)" : "unexpectedly published")
            return matches.isEmpty
        }
        guard matches.count == 1, let device = matches.first else {
            print(title, matches.isEmpty ? "missing" : "ambiguous")
            return false
        }
        guard device.connected, device.expectedName, device.format else {
            print(title, "device disconnected or format/name mismatch")
            return false
        }
        let infrared = sealed ? "BGRA, advertised only; capture locked" : "BGRA, single preview format"
        print(title, kind == .rear ? "800 x 600" : "640 x 480",
              kind == .infrared ? infrared : "BGRA, 24 fps advertised")
        return true
    }
}

#if !ORCHARD_FORMAT_TEST
@main
struct CameraDiscovery {
#if ORCHARD_CONTROL_TEST
    static func controls(_ devices: [AVCaptureDevice]) -> Bool {
        var mapped = Set<UInt32>()
        for d in devices {
            guard let sensor = SurfaceVideo(deviceID: d.uniqueID), sensor != .infrared else { continue }
            guard let control = SurfaceQualityControl(deviceID: d.uniqueID),
                  mapped.insert(control.controlDevice).inserted, let mode = control.read() else {
                print("Missing, duplicate or unreadable Surface processing control.")
                return false
            }
            print(sensor == .rear ? "Rear" : "Front", "processing:", mode.rawValue)
#if ORCHARD_MIRROR_TEST
#if ORCHARD_FRONT_MIRROR
            let checkMirror = true
#else
            let checkMirror = sensor == .rear
#endif
            if checkMirror {
                guard let mirror = SurfaceMirrorControl(deviceID: d.uniqueID),
                      mirror.controlDevice == control.controlDevice, let state = mirror.read() else {
                    print(sensor == .rear ? "Rear" : "Front", "mirror control unavailable.")
                    return false
                }
                print(sensor == .rear ? "Rear" : "Front", "orientation:", state.rawValue)
            }
#endif
        }
        return !mapped.isEmpty
    }
#endif

    static func main() {
        let args = CommandLine.arguments.dropFirst()
        guard args.count == 1, let mode = args.first, ["front", "dual", "infrared", "sealed"].contains(mode) else { exit(2) }
        let inventory = AVCaptureDevice.DiscoverySession(deviceTypes: [.external],
                                                         mediaType: .video, position: .unspecified)
        let devices = inventory.devices.compactMap(PublishedVideo.init)
        let front = PublishedVideo.check(devices, .front, required: true)
        let rear = PublishedVideo.check(devices, .rear, required: mode != "front")
        let ir = PublishedVideo.check(devices, .infrared, required: mode == "infrared" || mode == "sealed",
                                      sealed: mode == "sealed")
        print("No preview, frame, light or actual frame rate tested.")
#if ORCHARD_CONTROL_TEST
        guard front && rear && controls(inventory.devices) else { exit(77) }
#endif
        exit(front && rear && ir ? 0 : 77)
    }
}
#endif
