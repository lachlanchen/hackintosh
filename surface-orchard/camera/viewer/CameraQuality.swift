import CoreAudio
import CoreMediaIO
import Foundation

protocol CameraChoice: RawRepresentable, Equatable where RawValue == String {
    static var selector: UInt32 { get }
    static var keyPrefix: String { get }
    static func supports(_ sensor: SurfaceVideo) -> Bool
}

enum CameraQuality: String, CaseIterable, CameraChoice {
    case original, enhanced
    static let selector: UInt32 = 0x6f697370 // 'oisp'
    static let keyPrefix = "OrchardQuality."
    static func supports(_ sensor: SurfaceVideo) -> Bool { true }
}

enum RearMirror: String, CameraChoice {
    case normal, mirrored
    static let selector: UInt32 = 0x6f6d6972 // 'omir'
    static let keyPrefix = "OrchardMirror."
    static func supports(_ sensor: SurfaceVideo) -> Bool { sensor == .rear }
}

protocol CameraControl {
    associatedtype Choice: CameraChoice
    func read() -> Choice?
    func set(_ mode: Choice) -> Bool
}

// Remember only acknowledged choices, separately for each Surface sensor.
struct CameraSelection {
    let sensor: SurfaceVideo
    let defaults: UserDefaults
    func apply<C: CameraControl>(_ requested: C.Choice?, to control: C) -> C.Choice? {
        guard C.Choice.supports(sensor), let current = control.read() else { return nil }
        let key = C.Choice.keyPrefix + sensor.rawValue
        let saved = defaults.string(forKey: key).flatMap(C.Choice.init(rawValue:))
        guard let target = requested ?? saved else { return current }
        if target != current && !control.set(target) { return control.read() }
        let actual = target == current ? current : control.read()
        if actual == target, requested != nil { defaults.set(target.rawValue, forKey: key) }
        return actual
    }
}

typealias SurfaceQualityControl = SurfaceControl<CameraQuality>
typealias SurfaceMirrorControl = SurfaceControl<RearMirror>

struct SurfaceControl<Choice: CameraChoice>: CameraControl {
    private let device: CMIODeviceID
#if ORCHARD_CONTROL_TEST
    var controlDevice: CMIODeviceID { device }
#endif
    private let address: CMIOObjectPropertyAddress
    private static var stringSize: UInt32 { UInt32(MemoryLayout<Unmanaged<CFString>?>.size) }

    init?(deviceID: String) {
        guard let sensor = SurfaceVideo(deviceID: deviceID), Choice.supports(sensor) else { return nil }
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
        address.mSelector = Choice.selector
        var writable = DarwinBoolean(false)
        var size: UInt32 = 0
        guard CMIOObjectHasProperty(object, &address),
              CMIOObjectIsPropertySettable(object, &address, &writable) == noErr, writable.boolValue,
              CMIOObjectGetPropertyDataSize(object, &address, 0, nil, &size) == noErr,
              size == Self.stringSize else { return nil }
        device = object
        self.address = address
    }

    func read() -> Choice? {
        var key = address, used: UInt32 = 0
        var result: Unmanaged<CFString>?
        guard CMIOObjectGetPropertyData(device, &key, 0, nil, Self.stringSize, &used, &result) == noErr,
              used == Self.stringSize, let value = result?.takeRetainedValue(),
              CFGetTypeID(value) == CFStringGetTypeID() else { return nil }
        return Choice(rawValue: value as String)
    }

    func set(_ mode: Choice) -> Bool {
        var key = address
        var value = mode.rawValue as CFString
        return withUnsafePointer(to: &value) {
            CMIOObjectSetPropertyData(device, &key, 0, nil, Self.stringSize, $0) == noErr
        }
    }
}
