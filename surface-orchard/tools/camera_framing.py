"""Compare known local Windows pipeline dimensions, or switch an idle test sensor field."""
from collections import Counter
from hashlib import sha256
import struct
import subprocess

from orchard_postboot import DUAL_VIDEO, SCENE_ATTACHED, registry, report

WINDOWS = {"standard": (640, 480), "wide": (1280, 960), "full": (2560, 1920)}
FRONT_ACTIVE = (2592, 1944)  # OV5693 on this Surface; verified against the pinned Windows profile.
NATIVE = ("unbinned video trial", "packed video and rear bars trial", DUAL_VIDEO)
PROFILES = (
    ("Front", "OV5693", "MSHW0150", "e280940358a128d79a79f6fb8fc844565a198e888a95b6322924cb95db0b3aaf"),
    ("Rear", "OV8865", "MSHW0151", "4e7cc963d40e3f996df474cd4b7217d948cca885a98d81663197b02622203464"),
    ("IR", "OV7251", "MSHW0152", "f70c8d3d4a85fd76b7a90b6ec9e9faa36dd56a068ccdf71b11d2daffa8d04a28"),
)


def size(pair):
    return f"{pair[0]} x {pair[1]}"


def describe_window(mode):
    window = WINDOWS[mode]
    return f"{size(window)} ({window[0]/FRONT_ACTIVE[0]:.1%} of active sensor width)"


def dimensions(blob, pin):
    """Only the three observed SKY files. Field roles are inferred, not a vendor ABI."""
    if sha256(blob).hexdigest() != pin:
        raise ValueError("Unrecognized camera pipeline; refusing to assume this layout")
    row = struct.Struct("<82I")
    if len(blob) < 48 or blob[-4:] != b"NANA" or blob[:16] != struct.pack("<4I", 5, 0, 1, 0):
        raise ValueError("Invalid SKY header or footer")
    count, = struct.unpack_from("<I", blob, 40)
    if not 0 < count <= 2048 or len(blob) != 48 + row.size * count:
        raise ValueError("Invalid SKY record count")
    active = set()
    vga = Counter()
    for record in row.iter_unpack(blob[44:-4]):
        active.add(record[14:16])
        outputs = [record[2*i:2*i+2] for i in range(4)]
        # Exclude concurrent outputs and the separate fourth (padded) path.
        if outputs.count((0, 0)) != 3 or (640, 480) not in outputs[:3]:
            continue
        start = 18 + 16*outputs.index((640, 480))
        source = record[start:start+2]
        if (record[start+10:start+12] != (640, 480) or
                not (640 <= source[0] <= record[14] and 480 <= source[1] <= record[15])):
            raise ValueError("Inconsistent VGA record")
        vga[source] += 1
    if len(active) != 1 or not vga:
        raise ValueError("No consistent standalone VGA configuration")
    return active.pop(), vga


def compare(root):
    store = root / "Windows/System32/DriverStore/FileRepository"
    print("Windows profile dimensions (inferred, not a live capture or a lens angle):")
    for name, sensor, subsystem, pin in PROFILES:
        matches = list(store.glob(f"{sensor.lower()}.inf_amd64_*/{sensor}_{subsystem}_SKY_pipeCfg.bin"))
        if len(matches) != 1 or matches[0].is_symlink() or not matches[0].is_file():
            raise ValueError(f"{sensor}: missing or ambiguous Windows profile")
        with matches[0].open("rb") as stream:
            active, counts = dimensions(stream.read(1024*1024), pin)
        sources = ", ".join(f"{size(pair)} ({n} entries)" for pair, n in sorted(counts.items()))
        print(f"  {name} {sensor}: {size(active)}; standalone 640 x 480 source pairs: {sources}")
        if name == "Front":
            if active != FRONT_ACTIVE:
                raise ValueError("Front sensor geometry differs from the expected OV5693")
            for mode in WINDOWS:
                print(f"    {mode}: {describe_window(mode)}")
    print("All front modes target 640 x 480 output. Wider fields require the unbinned trial.")
    return 0


def allowed(data, target):
    camera = data.get("front_camera_trial") or {}
    build = camera.get("scene_build")
    current = camera.get("front_field")
    status = camera.get("driver_status")
    if (data.get("macos_build") != "24G720" or data.get("legacy_camera_kext_loaded") is not False
            or not data.get("boot_session") or camera.get("front_scene") != SCENE_ATTACHED
            or build not in (*NATIVE, "continuous video trial") or current not in WINDOWS
            or target not in WINDOWS
            or (build == DUAL_VIDEO and camera.get("rear_capture") not in ("idle","stream stopped"))
            or (build != DUAL_VIDEO and camera.get("rear_id") != "idle")
            or (build == NATIVE[1] and camera.get("rear_pattern") not in ("idle", "OV8865 bars verified"))):
        raise ValueError("Unconfirmed camera build or rear status; no field change")
    if target != "standard" and build not in NATIVE:
        raise ValueError("This driver only supports the tested standard crop. Use the unbinned USB trial.")
    if target != "standard" and data.get("ac_power") is not True:
        raise ValueError("Use AC power for a wider camera trial")
    if status not in ("stream stopped", "idle"):
        raise ValueError("A clean, idle camera is required. Do not retry a shutdown fault.")
    if target == "full" and current != target and (current != "wide" or status != "stream stopped"):
        raise ValueError("First preview wide and confirm a clean Stop")
    return current


def select(data, target):
    from normal_camera_warmup import FIELD_DIR, verify_field_setup
    current = allowed(data, target)
    verify_field_setup()
    if registry("-c", "OrchardFrontVideoClient", 1):
        raise ValueError("Stop all camera clients before changing field")
    if current == target:
        print("Already selected:", target)
        return 0
    # Only the pinned, root-owned property selector runs with elevated privileges.
    result = subprocess.run(["/usr/bin/sudo", "-n", "--", str(FIELD_DIR/"front-field"), target],
                            capture_output=True, text=True, timeout=10)
    if result.returncode or result.stdout.strip() != target:
        raise ValueError("Field change not confirmed. Check administrator credentials and idle camera status.")
    after = report()
    if (after.get("boot_session") != data["boot_session"] or
            after["front_camera_trial"].get("scene_build") != data["front_camera_trial"]["scene_build"] or
            allowed(after, target) != target):
        raise ValueError("Unexpected camera readback; do not open preview")
    print(f"Selected {target} ({size(WINDOWS[target])}) for this boot. Camera not opened.")
    return 0
