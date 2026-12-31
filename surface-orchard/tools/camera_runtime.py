"""Camera-only readiness checks shared by the installer and boot diagnostics."""
from pathlib import Path
import plistlib
import re
import subprocess

from front_camera_identity import IDENTIFIER, verify, verify_release

VIEWER = Path("/Applications/Orchard Camera.app")
SCENE_ATTACHED = "attached; capture not tested"
DUAL_VIDEO = "front and rear video trial"
DUAL_UUID = "7D4645E7-A8F8-3ED7-A649-345469FB6241"
DEVICES_CAMERA_UUID = "E28089BE-288E-3DF9-99D1-8B9575D7BDBF"
GUARD_CAMERA_UUID = "B8BAEDED-EE3D-338F-A4DC-7C427FB6D382"
PATTERN_CAMERA_UUID = "A71AFDC5-667E-3E38-B87D-48FA88123404"
PREVIEW_CAMERA_UUID = "7D4EDBDD-3434-3886-9313-F5796E8C1FEC"
PREVIEW_MARKER = "orchard,passive-preview"
EXT = VIEWER/"Contents/Library/SystemExtensions"/(IDENTIFIER+".systemextension")
PACKED = "packed video and rear bars trial"
PASSIVE_RELEASES = ("11", "12", "13", "14", "15")
DUAL_RELEASES = ("5", "6", "7", "8", "9", "10", *PASSIVE_RELEASES)
STREAM_RELEASES = ("4", *DUAL_RELEASES)


def release_build(extension):
    builds = [plistlib.loads((p/"Contents/Info.plist").read_bytes()).get("CFBundleVersion")
              for p in (extension, extension.parents[3])]
    if builds[0] != builds[1] or builds[0] not in STREAM_RELEASES:
        raise ValueError(f"Require a matched viewer and extension release (4 through {STREAM_RELEASES[-1]})")
    return builds[0]


def verify_stream_release(allowed=("4",)):
    team=verify(EXT)
    verify_release(EXT,team)
    build=release_build(EXT)
    if build not in allowed:
        raise ValueError("Camera release not qualified for this operation")
    require_active_release(team, build)
    return team


def require_active_release(team, build):
    lines = subprocess.check_output(["/usr/bin/systemextensionsctl","list"],text=True,timeout=15).splitlines()
    active=[l.split()[:5] for l in lines if l.split()[3:4]==[IDENTIFIER] and l.endswith("[activated enabled]")]
    if active!=[["*","*",team,IDENTIFIER,f"(0.1/{build})"]]:
        raise ValueError("Require the matching active camera extension")


def run(*args):
    return subprocess.run(args, capture_output=True, timeout=18, check=True).stdout


def registry(kind, name, depth=None):
    args = ["/usr/sbin/ioreg", "-a", "-l", "-r", "-p", "IOService", kind, name]
    if depth:
        args.extend(["-d", str(depth)])
    data = run(*args)
    return plistlib.loads(data) if data.strip() else []


def front_scene(nodes, loaded):
    if not nodes and not loaded:
        return None
    if len(nodes) != 1 or not loaded:
        return "driver or trial marker missing or ambiguous"
    pci, = nodes
    if (pci.get("IOObjectClass") != "IOPCIDevice" or pci.get("pcidebug") != "0:20:3" or
            pci.get("orchard,front-scene-trial") != b"\1" or
            any(pci.get(k) != v.to_bytes(4,"little") for k,v in (("vendor-id",0x8086),("device-id",0x9d32)))):
        return "unconfirmed CIO2 identity"
    children = [c for c in pci.get("IORegistryEntryChildren",[]) if c.get("IOObjectClass") == "OrchardFrontVideo"]
    if (len(children) != 1 or children[0].get("CFBundleIdentifier") != "art.lazying.driver.OrchardFrontVideo"
            or type(children[0].get("FrontSceneABI")) is not int or children[0]["FrontSceneABI"] != 1):
        return "scene service not confirmed"
    return SCENE_ATTACHED


def scene_build(nodes, loaded):
    """After front_scene verifies the binding, distinguish approved USB builds."""
    driver = next(c for c in nodes[0]["IORegistryEntryChildren"]
                  if c.get("IOObjectClass") == "OrchardFrontVideo")
    ids = re.findall(r"\bart\.lazying\.driver\.OrchardFrontVideo\s+\([^)]*\)\s+([\da-fA-F-]{36})\b", loaded)
    if len(ids) == 1:
        uuid = ids[0].upper()
        preview = uuid == PREVIEW_CAMERA_UUID
        bars = uuid == PATTERN_CAMERA_UUID or preview
        still = driver.get("InfraredPreviewStatus")
        if preview:
            if (nodes[0].get(PREVIEW_MARKER) != b"\1" or type(driver.get("InfraredPreviewABI")) is not int
                    or driver["InfraredPreviewABI"] != 1 or not isinstance(still, str) or not 0 < len(still) <= 96
                    or ("InfraredPreviewDeadlineUS" in driver) != (still == "armed")
                    or (still == "armed" and (type(driver["InfraredPreviewDeadlineUS"]) is not int
                                               or driver["InfraredPreviewDeadlineUS"] <= 0))):
                return {"scene_build":"unknown or inconsistent"}
        elif PREVIEW_MARKER in nodes[0] or any(k.startswith("InfraredPreview") for k in driver):
            return {"scene_build":"unknown or inconsistent"}
        # Do not classify a partial scene interface as a known calibration build.
        if bars or uuid in (DUAL_UUID, DEVICES_CAMERA_UUID, GUARD_CAMERA_UUID) or any(k in driver for k in
                ("RearSceneABI", "RearContinuousRate", "RearCaptureStatus", "InfraredIDStatus",
                 "InfraredLightStatus", "InfraredPatternStatus")):
            numbers = {"RearSceneABI":1, "RearContinuousRate":24, "FrontContinuousRate":24,
                       "FrontSceneWarmup":3, "FrontBurstCount":4}
            ir = driver.get("InfraredIDStatus")
            light = driver.get("InfraredLightStatus")
            pattern = driver.get("InfraredPatternStatus")
            if (bars != ("InfraredPatternStatus" in driver) or
                    (bars and not (isinstance(pattern,str) and 0 < len(pattern) <= 96))):
                return {"scene_build":"unknown or inconsistent"}
            has_ir = isinstance(ir, str) and 0 < len(ir) <= 96
            verified = ((uuid == DUAL_UUID and "InfraredIDStatus" not in driver and "InfraredLightStatus" not in driver) or
                        (uuid == DEVICES_CAMERA_UUID and has_ir and "InfraredLightStatus" not in driver) or
                        ((bars or uuid == GUARD_CAMERA_UUID) and has_ir and
                         isinstance(light,str) and 0 < len(light) <= 96))
            if (verified and all(type(driver.get(k)) is int and driver[k] == n for k,n in numbers.items())
                    and driver.get("FrontPackedField") is True and driver.get("FrontNativeField") is True
                    and "RearPatternStatus" not in driver and "RearIDStatus" not in driver
                    and driver.get("FrontField") in ("full", "wide", "standard")
                    and all(isinstance(driver.get(k),str) and 0 < len(driver[k]) <= 96
                            for k in ("FrontCaptureStatus", "RearCaptureStatus"))):
                return {"scene_build":DUAL_VIDEO, "driver_status":driver["FrontCaptureStatus"],
                        "rear_capture":driver["RearCaptureStatus"], "front_field":driver["FrontField"],
                        **({"infrared_id":ir} if ir else {}), **({"infrared_light":light} if light else {}),
                        **({"infrared_preview":still} if preview else {}),
                        **({"infrared_pattern":pattern} if pattern else {})}
            return {"scene_build":"unknown or inconsistent"}
        if uuid == "73AB5213-A3DB-3931-8F28-66DDE59188FB" and "FrontSceneWarmup" not in driver:
            return {"scene_build":"original, first complete frame"}
        def status(key):
            value = driver.get(key)
            return value if isinstance(value,str) and 0 < len(value) <= 96 else "unavailable"
        if driver.get("FrontSceneWarmup") == 3:
            info = {"scene_build":"warmup, fourth complete frame", "driver_status":status("FrontCaptureStatus")}
            if ("FrontPackedField" in driver or "RearPatternStatus" in driver or
                    uuid=="2A54B276-7D3B-3659-9E05-35F0C3D373B1"):
                if (uuid=="2A54B276-7D3B-3659-9E05-35F0C3D373B1" and
                        driver.get("FrontPackedField") is True and driver.get("FrontNativeField") is True and
                        "RearIDStatus" in driver and "RearPatternStatus" in driver and
                        driver.get("FrontContinuousRate")==24 and driver.get("FrontBurstCount")==4 and
                        driver.get("FrontField") in ("full","wide","standard")):
                    return info | {"scene_build":"packed video and rear bars trial",
                                   "rear_id":status("RearIDStatus"), "rear_pattern":status("RearPatternStatus"),
                                   "front_field":status("FrontField")}
                return {"scene_build":"unknown or inconsistent"}
            native = uuid=="C14EA850-1C34-3AC5-942A-0D1E05895ACD" and driver.get("FrontNativeField") is True
            initial = uuid=="4989D642-1E83-37B3-AF6D-7C3FF1922B4C" and "FrontNativeField" not in driver
            if ((native or initial) and "RearIDStatus" in driver and
                    driver.get("FrontContinuousRate")==24 and driver.get("FrontBurstCount")==4 and
                    driver.get("FrontField") in ("full","wide","standard")):
                return info | {"scene_build":"unbinned video trial" if native else "continuous video trial",
                               "rear_id":status("RearIDStatus"),
                               "front_field":status("FrontField")}
            if uuid == "3B31F4E4-9879-3DA1-B5D3-3ADE2E6E1D24" and "RearIDStatus" not in driver:
                return info
            if (uuid == "EF9F4FB6-88D6-3B60-B832-8ECC5CA1B730" and "RearIDStatus" in driver and
                    driver.get("FrontBurstCount")==4 and driver.get("FrontField") in ("wide","standard")):
                return info | {"scene_build":"four-frame video trial", "rear_id":status("RearIDStatus"),
                               "front_field":status("FrontField")}
            if uuid == "0EFA643C-8C92-3226-891F-C54C6B94619C" and "RearIDStatus" in driver:
                return info | {"rear_id":status("RearIDStatus")}
    return {"scene_build":"unknown or inconsistent"}


def scene_status(nodes, loaded):
    camera = {}
    scene = front_scene(nodes, bool(re.search(r"\bart\.lazying\.driver\.OrchardFrontVideo\s+\(",loaded)))
    if scene is not None: camera["front_scene"] = scene
    if scene == SCENE_ATTACHED: camera.update(scene_build(nodes, loaded))
    return camera


def camera_report():
    loaded = run("/usr/bin/kmutil", "showloaded", "--list-only").decode()
    nodes = registry("-k", "orchard,front-scene-trial", 2)
    return {
        "macos_build": run("/usr/bin/sw_vers", "-buildVersion").decode().strip(),
        "legacy_camera_kext_loaded": legacy_loaded(loaded),
        "front_camera_trial": scene_status(nodes, loaded),
    }


def legacy_loaded(loaded):
    return bool(re.search(r"\bart\.lazying\.driver\.OrchardCamera\s+\(", loaded))


def camera_state(data, viewer, extension):
    camera = data.get("front_camera_trial") or {}
    build = camera.get("scene_build")
    if (data.get("legacy_camera_kext_loaded") is not False or viewer != extension or viewer not in STREAM_RELEASES
            or camera.get("front_scene") != SCENE_ATTACHED or "infrared_preview" in camera
            or build not in (DUAL_VIDEO, PACKED, "continuous video trial", "unbinned video trial")
            or camera.get("front_field") not in ("wide", "full", "standard")
            or (build != DUAL_VIDEO and camera.get("rear_id") != "idle")
            or (build == DUAL_VIDEO and (viewer not in DUAL_RELEASES or
                                         camera.get("rear_capture") not in ("idle","stream stopped")))
            or camera.get("driver_status") not in ("idle", "stream stopped")
            or (build == PACKED and camera.get("rear_pattern") not in ("idle", "OV8865 bars verified"))):
        raise ValueError("Camera is busy, faulted or unverified. Check status before any restart.")
    return build
