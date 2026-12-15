"""Private-copy-only exercise. No installation, disk selection, boot job or mounting."""
from hashlib import sha256
import os
import plistlib
import shutil

from review_normal_video import (FINDINGS, FRONT, LOADERS, VALIDATOR, checked_source, checked_workspace,
                                  compare_policy, normalized_validation, validate_pair)
from stage_daily import fingerprint
from stage_devices import DUAL, WLAN
from stage_native import NATIVE, NORMAL_START, START, TREE
from update_front_scene import signature
from usb_gpu_visibility import inventory
from verify_recovery import digest

NAMES = {"MarvellW8897Kext.kext": "OrchardStation12.kext",
         "OrchardFrontVideo.kext": "OrchardDualVideo.kext"}


def projected(original, video, native):
    normal = plistlib.loads(original)
    compare_policy(normal, video)
    props = normal["DeviceProperties"]["Add"]
    target = native["DeviceProperties"]["Add"].get(WLAN)
    if WLAN in props or target != {"orchard,native-wifi-trial": b"\1", START: b"\x0c"}:
        raise ValueError("Missing, prearmed or duplicate station")
    props[WLAN] = target
    add = normal["Kernel"]["Add"]
    entries = native["Kernel"]["Add"][-2:]
    if (any(e["BundlePath"].casefold() in {p.casefold() for p in NAMES.values()} for e in add) or
            [e["BundlePath"] for e in entries] != list(NAMES) or
            [e["BundlePath"] for e in add[-2:]] != list(NAMES)):
        raise ValueError("Unexpected driver entries")
    add[-2]["Comment"] = entries[0]["Comment"]
    compare_policy(normal, native)
    # Select the normal startup helper, not the USB-only dispatch. Keep
    # the identical driver bytes beside the untouched fallback bundles.
    props[WLAN] = target.copy()
    props[WLAN][NORMAL_START] = props[WLAN].pop(START)
    for row in add[-2:]:
        row["BundlePath"] = NAMES[row["BundlePath"]]
    return plistlib.dumps(normal, sort_keys=False)


def exercise(root, front, original, unchanged):
    private = checked_workspace()
    profile = root/"EFI/OC"
    config = profile/"config.plist"
    if (root.parent != private or not root.name.startswith("review-video-") or
            profile.resolve(strict=True) != profile or profile.stat().st_dev != private.stat().st_dev or
            fingerprint(front) != FRONT or inventory(profile) != front or config.read_bytes() != original or
            NATIVE.profile.resolve(strict=True) != NATIVE.profile):
        raise ValueError("Expected a freshly reconstructed private normal copy")
    files = inventory(NATIVE.profile)
    if fingerprint(files) != TREE:
        raise ValueError("Unrecognized native USB profile")
    candidate = projected(original, plistlib.loads((DUAL.profile/"config.plist").read_bytes()),
                          plistlib.loads((NATIVE.profile/"config.plist").read_bytes()))
    extra = {}
    for old, new in NAMES.items():
        source = "Kexts/"+old+"/"
        for name, pin in files.items():
            if name.startswith(source):
                key = "Kexts/"+new+"/"+name[len(source):]
                dest = profile/key
                dest.parent.mkdir(parents=True, exist_ok=True)
                if dest.exists() or dest.is_symlink():
                    raise ValueError("Alias already in use")
                shutil.copyfile(checked_source(NATIVE.profile/name, pin), dest)
                extra[key] = pin
                unchanged()
                if digest(dest) != pin or config.read_bytes() != original:
                    raise ValueError("Changed fallback during staging")
    if len(extra) != 5 or inventory(profile) != front | extra:
        raise ValueError("Unverified parallel bundles")
    signature(profile/"Kexts"/NAMES["OrchardFrontVideo.kext"])
    proposal = root/"proposal.plist"
    proposal.write_bytes(candidate)
    result = validate_pair(VALIDATOR, config, proposal)
    normalized = normalized_validation(result["baseline"]["output"], config)
    if not result["no_additional_validation_errors"] or sha256(normalized.encode()).hexdigest() != FINDINGS:
        raise ValueError("Unrecognized validation difference")
    rollback = root/"previous.plist"
    rollback.write_bytes(original)
    os.replace(proposal, config)
    if (inventory(profile) != front | extra | {"config.plist": sha256(candidate).hexdigest()} or
            any(digest(root/name) != sha for name, sha in LOADERS.items())):
        raise ValueError("Unexpected activation delta")
    os.replace(rollback, config)
    unchanged()
    if inventory(profile) != front | extra:
        raise ValueError("Configuration-only rollback failed")
    for alias in NAMES.values():
        (profile/"Kexts"/alias).rename(root/alias)
    print("Native rehearsal: both alternate bundles and a single config switch verified on copies.")
    print("Restored the exact prior configuration before removing inactive aliases. No EFI write.")
