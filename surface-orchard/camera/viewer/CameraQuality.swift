import CoreAudio
import CoreMediaIO
import Foundation

enum CameraQuality: String, CaseIterable {
    case original, enhanced
}

protocol QualityControl {
    func read() -> CameraQuality?
    func set(_ mode: CameraQuality) -> Bool
}

// Remember only acknowledged choices, separately for each Surface sensor.
struct QualitySelection {
    let sensor: SurfaceVideo
    let defaults: UserDefaults
    private var key: String { "OrchardQuality." + sensor.rawValue }

    func apply(_ requested: CameraQuality?, to control: QualityControl) -> CameraQuality? {
        guard let current = control.read() else { return nil }
        let saved = defaults.string(forKey: key).flatMap(CameraQuality.init(rawValue:))
        guard let target = requested ?? saved else { return current }
        if target != current && !control.set(target) { return control.read() }
        let actual = target == current ? current : control.read()
        if actual == target, requested != nil { defaults.set(target.rawValue, forKey: key) }
        return actual
    }
}

struct SurfaceQualityControl: QualityControl {
    private let device: CMIODeviceID
#if ORCHARD_CONTROL_TEST
    var controlDevice: CMIODeviceID { device }
#endif
    private let address: CMIOObjectPropertyAddress
    private static let stringSize = UInt32(MemoryLayout<Unmanaged<CFString>?>.size)

    init?(deviceID: String) {
        guard SurfaceVideo(deviceID: deviceID) != nil else { return nil }
        var address = CMIOObjectPropertyAddress(mSelector: UInt32(kCMIOHardwarePropertyDeviceForUID),
                                                mScope: UInt32(kCMIOObjectPropertyScopeGlobal),
                                                mElement: UInt32(kCMIOObjectPropertyElementMain))
        var uid = deviceID as CFString
        var object = CMIODeviceID(kCMIODeviceUnknown)
        let ok = withUnsafeMutablePointer(to: &uid) { input in
            withUnsafeMutablePointer(to: &object) { output in
                var id = AudioValueTranslation(mInputData: input, mInputDataSize: Self.stringSize,
                                               mOutputData: output, mOutputDataSize: UInt32(MemoryLayout<CMIODeviceID>.size))
                var used: UInt32 = 0
                let size = UInt32(MemoryLayout<AudioValueTranslation>.size)
                return CMIOObjectGetPropertyData(CMIOObjectID(kCMIOObjectSystemObject), &address,
                                                 0, nil, size, &used, &id) == noErr && used == size
            }
        }
        guard ok, object != kCMIODeviceUnknown else { return nil }
        address.mSelector = 0x6f697370 // 'oisp' in FrontProvider.m
        var writable = DarwinBoolean(false)
        var size: UInt32 = 0
        guard CMIOObjectHasProperty(object, &address),
              CMIOObjectIsPropertySettable(object, &address, &writable) == noErr, writable.boolValue,
              CMIOObjectGetPropertyDataSize(object, &address, 0, nil, &size) == noErr,
              size == Self.stringSize else { return nil }
        device = object
        self.address = address
    }

    func read() -> CameraQuality? {
        var key = address, used: UInt32 = 0
        var result: Unmanaged<CFString>?
        guard CMIOObjectGetPropertyData(device, &key, 0, nil, Self.stringSize, &used, &result) == noErr,
              used == Self.stringSize, let value = result?.takeRetainedValue(),
              CFGetTypeID(value) == CFStringGetTypeID() else { return nil }
        return CameraQuality(rawValue: value as String)
    }

    func set(_ mode: CameraQuality) -> Bool {
        var key = address
        var value = mode.rawValue as CFString
        return withUnsafePointer(to: &value) {
            CMIOObjectSetPropertyData(device, &key, 0, nil, Self.stringSize, $0) == noErr
        }
    }
}
