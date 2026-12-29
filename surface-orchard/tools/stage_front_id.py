"""Build an opt-in private boot profile. Never mounts a disk or changes the default boot."""
import argparse
import copy
import os
import plistlib
import shutil
import subprocess
import tempfile
from pathlib import Path
from dataclasses import dataclass

from stage_test_efi import ROOT, validate_pair
from usb_gpu_visibility import inventory, verify_inputs
from verify_recovery import digest
from prepare_live_check import disk
from front_camera_identity import verify as verify_extension, verify_release
from update_camera_app import exchange
import gp106_aperture as gpu

BASE = ROOT/"private/normal-radio-verified"
PIN = "2f2d331d3d856119400226f7251c9aa1ed85ddafde25baab1920a4e937fddf37"


@dataclass(frozen=True)
class Trial:
    slug: str
    driver: str
    comment: str
    revision: str = ""

    @property
    def profile(self):
        return ROOT / "private" / ("camera-" + self.slug + self.revision)

    @property
    def shortcut(self):
        return f"if chainloader /SB2/{self.slug}/OpenCore.efi; then\n  boot\nfi\n".encode()


class PrimaryTrial(Trial):
    @property
    def shortcut(self):
        titles = {"home": "Home", "wifi": "Wi-Fi", "share": "Share", "ready": "Ready", "peer": "Peer"}
        if self.slug not in titles or self.revision != ("-2" if self.slug == "peer" else "-1"):
            raise ValueError("Unexpected primary channel profile")
        # All readers use only the cached PCI image. Peer also honors a
        # separately provisioned USB data slot. Always allow a missing reader.
        title = titles[self.slug]
        return (f"if chainloader /SB2/{self.slug}/Cache.efi; then\n  boot\nfi\n"
                f"echo 'Optional cache check ended. Continuing to {title}.'\n"
                "sleep --interruptible 5\n").encode("ascii") + super().shortcut


# Only the two historical menus predate the automatic typing guard.
LEGACY_MENUS = {"go": "-2", "next": "-1"}
WORK_MENUS = ("audit", "link", "pace", "owner", "mirror", "span", "proof", "step", "bridge", "dock", "one")
MENU_REVISIONS = LEGACY_MENUS | dict.fromkeys(WORK_MENUS, "-1") | {"one": "-3"}


class Choice(Trial):
    """A nested GRUB menu. No saved selection or automatic experimental fallback."""
    @property
    def shortcut(self):
        if self.slug not in MENU_REVISIONS or self.revision != MENU_REVISIONS[self.slug]:
            raise ValueError("Unexpected combined menu")
        daily=b"native" if self.slug in LEGACY_MENUS else b"work"
        if self.slug=="one":
            return (b"set default=0\nunset fallback\nset timeout_style=menu\nset timeout=5\n"
                    b"menuentry 'Automatic - Wi-Fi, Bluetooth, cameras and touch [A]' --hotkey=a {\n"
                    b"  if chainloader /SB2/work/OpenCore.efi; then\n    boot\n  fi\n}\n"
                    b"menuentry 'Test - GTX first, cameras and Wi-Fi held [T]' --hotkey=t {\n"
                    b"  if chainloader /SB2/one/OpenCore.efi; then\n    boot\n  fi\n}\n")
        label={"go":b"All devices - manual tests", "next":b"All devices - manual tests",
               "audit":b"Wi-Fi or GTX checks - manual startup",
               "link":b"Link - manual GTX and Wi-Fi checks"}.get(
                   self.slug,self.slug.capitalize().encode("ascii")+b" - manual GTX then Wi-Fi checks")
        return (b"set default=0\nunset fallback\nset timeout_style=menu\nset timeout=5\n"
                b"menuentry 'macOS - automatic Wi-Fi and cameras' {\n"
                b"  if chainloader /SB2/"+daily+b"/OpenCore.efi; then\n    boot\n  fi\n}\n"
                b"menuentry '"+label+b" [A]' --hotkey=a {\n"
                b"  if chainloader /SB2/"+self.slug.encode("ascii")+b"/OpenCore.efi; then\n    boot\n  fi\n}\n")


ID = Trial("front-id", "FrontID", "Front sensor ID only; manual trigger, no image DMA")
FRAME = Trial("front-frame", "FrontFrame", "Front test pattern only; manual trigger, private DMA")
BURST = Trial("front-burst", "FrontFrame", "Front test patterns, six private buffers, manual trigger")
BATCH = Trial("batch", "FrontFrame", BURST.comment)
SCENE = Trial("front-scene", "FrontVideo", "Front OV5693 scene only via approved CMIO extension")
CAMERA = Trial("camera", SCENE.driver, SCENE.comment)
DUAL = Trial("video", SCENE.driver, SCENE.comment)
SCENES = (SCENE, CAMERA, DUAL)
CALIBRATION_SHA = "a1ab59c52e89c9e3c2e0625eced79c022179e79c186c2da2b0b57df61f5e5e9c"
DUAL_SHA = "140d27eb34895cc7ce4a17cf1f22c5fc24d514f3e7260ca5e0c3bd81e7b81481"
CIO2 = "PciRoot(0x0)/Pci(0x14,0x3)"
GPU_BUNDLE = ROOT/"private/gp106-aperture/Kexts"/(gpu.NEW+".kext")
GPU_PINS = {"Contents/Info.plist":"321bfbcfc02df605498996bd4303218ec06acbe08c38619729f7a131e0b4d526",
            "Contents/MacOS/"+gpu.NEW:"74ba685cfd1b3a7a85c3f37b5963d9db1c5609bdec2aa12a9a478e5cd067ac35"}


def batch_config(camera, aperture):
    # The configs must already agree on every common kernel entry and its order.
    extras = ["MarvellW8897Kext.kext", "OrchardFrontFrame.kext"]
    camera_entries = camera["Kernel"]["Add"]
    gpu_entries = aperture["Kernel"]["Add"]
    if ([e["BundlePath"] for e in camera_entries[-2:]] != extras or
            gpu_entries[-1]["BundlePath"] != gpu.NEW+".kext" or
            camera_entries[:-2] != gpu_entries[:-1]):
        raise ValueError("Unexpected driver differences between reviewed profiles")
    cfg=copy.deepcopy(aperture)
    cfg["Kernel"]["Add"]=copy.deepcopy(camera_entries+[gpu_entries[-1]])
    return cfg


def enable_scene(cfg):
    props = cfg["DeviceProperties"]["Add"]
    if any(key.casefold() == CIO2.casefold() for key in props):
        raise ValueError("Existing CIO2 device properties; review first")
    if not any(e["Path"] == "SSDT-RMDGPU.aml" and e["Enabled"] for e in cfg["ACPI"]["Add"]):
        raise ValueError("Front scene trial requires the normal display configuration")
    props[CIO2] = {"orchard,front-scene-trial": b"\x01"}


def trial_bundle(trial, scene_bundle):
    if (trial in SCENES) != (scene_bundle is not None):
        raise ValueError("Scene staging requires a matching team-bound kernel build")
    if trial == CAMERA and digest(scene_bundle/"Contents/MacOS/OrchardFrontVideo") != CALIBRATION_SHA:
        raise ValueError("Unrecognized packed front / rear bars build")
    if trial == DUAL and digest(scene_bundle/"Contents/MacOS/OrchardFrontVideo") != DUAL_SHA:
        raise ValueError("Unrecognized dual video build")
    return scene_bundle if scene_bundle else ROOT/"build/camera"/("Orchard"+trial.driver+".kext")


def stage(trial=ID, *, scene_bundle=None):
    name = "Orchard" + trial.driver
    original, bounded = BASE/"EFI/OC", BASE/"normal-radio-bounded.plist"
    if digest(bounded) != PIN:
        raise ValueError("Normal boot baseline changed")
    bundle = trial_bundle(trial,scene_bundle)
    if (bundle/"Contents/Info.plist").read_bytes() != (ROOT/"camera/kext"/(trial.driver+".plist")).read_bytes():
        raise ValueError("Camera probe Info.plist mismatch")
    subprocess.run(["codesign","--verify","--strict",bundle],check=True)
    cfg = plistlib.loads(bounded.read_bytes())
    if trial in SCENES: enable_scene(cfg)
    entries = cfg["Kernel"]["Add"]
    entry = dict(next(e for e in entries if e["BundlePath"]=="MarvellW8897Kext.kext"))
    entry.update(BundlePath=name+".kext",ExecutablePath="Contents/MacOS/"+name,Enabled=True,
                 Comment=trial.comment,Arch="x86_64",
                 MinKernel="24.6.0",MaxKernel="24.6.0")
    entries.append(entry)
    cfg["Misc"]["Boot"]["Timeout"] = 5
    if trial in (BURST,BATCH,*SCENES):
        cfg["Misc"]["Boot"]["LauncherOption"]="Disabled"
        cfg["Misc"]["Security"]["AllowSetDefault"]=False
    if trial==BATCH:
        ref=ROOT/"private/efi-2026-11-26/EFI/OC/config.plist"
        aperture=gpu.configuration(plistlib.loads(ref.read_bytes()))
        if (inventory(GPU_BUNDLE)!=GPU_PINS or
                aperture!=plistlib.loads((GPU_BUNDLE.parents[1]/"config.plist").read_bytes())):
            raise ValueError("Aperture profile or pinned driver changed")
        cfg=batch_config(cfg,aperture)
    with tempfile.TemporaryDirectory(dir=trial.profile.parent) as tmp:
        dest = Path(tmp)/"profile"
        dest.mkdir()
        for n in ("OpenCore.efi","Drivers","Kexts","Tools","ACPI","Resources"):
            p = original/n
            if p.is_dir(): shutil.copytree(p,dest/n)
            else: shutil.copyfile(p,dest/n)
        shutil.copytree(bundle,dest/"Kexts"/bundle.name)
        if trial==BATCH: shutil.copytree(GPU_BUNDLE,dest/"Kexts"/GPU_BUNDLE.name)
        config = dest/"config.plist"
        config.write_bytes(plistlib.dumps(cfg,sort_keys=False))
        if not validate_pair(ROOT/"build/opencore-1.0.6/Utilities/ocvalidate/ocvalidate",bounded,config)["no_additional_validation_errors"]:
            raise ValueError("Trial introduces OpenCore validation errors")
        expected = inventory(dest)
        if trial.profile.exists():
            if inventory(trial.profile)!=expected: raise FileExistsError("Private trial differs; refusing overwrite")
        else: dest.rename(trial.profile)
    return expected


def publish(usb, installed, expected, trial=ID, *, scene_bundle=None):
    name = "Orchard" + trial.driver
    part, protected, _, baseline = verify_inputs(usb,installed)
    radio = "Kexts/MarvellW8897Kext.kext/"
    reference = dict(baseline)
    reference["config.plist"] = expected["config.plist"]
    reference.update({radio+k:v for k,v in inventory(usb/"EFI/OC"/radio).items()})
    bundle = trial_bundle(trial,scene_bundle)
    reference.update({"Kexts/"+name+".kext/"+k:v for k,v in inventory(bundle).items()})
    if trial==BATCH:
        ap=usb/"SB2/gp106-aperture"
        review=gpu.configuration(plistlib.loads((usb/"SB2/radio-before.plist").read_bytes()))
        if (inventory(ap/"Kexts"/GPU_BUNDLE.name)!=GPU_PINS or
                plistlib.loads((ap/"config.plist").read_bytes())!=review or
                (usb/"aperture.cfg").read_bytes()!=gpu.ENTRY):
            raise ValueError("GPU recovery-media reference changed")
        reference.update({"Kexts/"+GPU_BUNDLE.name+"/"+k:v for k,v in GPU_PINS.items()})
    if reference != expected or reference.get(radio+"Contents/MacOS/MarvellW8897Kext") != "6b05550ea5250fec86ffb91be5968fb297426c3dcf2c7077b4628dc2d18db6d3":
        raise ValueError("Trial is not the verified loader plus normal radio and selected camera driver")
    publish_verified(usb,part,protected,trial,expected)


def publish_verified(usb,part,protected,trial,expected):
    """Only after checking the complete profile against its allowed file set."""
    if inventory(trial.profile)!=expected:
        raise ValueError("Private trial changed before publication")
    def identity(*, final_read=False):
        try:
            current=disk(usb)
        except subprocess.TimeoutExpired:
            # FAT writeback can delay diskutil after the shortcut is durable.
            # Retry only the query, never a copy, rename, sync or boot action.
            if not final_read:
                raise
            current=disk(usb)
        if (any(current.get(k)!=part.get(k) for k in ("DeviceIdentifier","MountPoint","VolumeUUID")) or
                os.stat(current["DeviceNode"]).st_rdev != usb.stat().st_dev or
                any(digest(p)!=h for p,h in protected.items())):
            raise ValueError("Recovery medium changed")
    final, shortcut=usb/"SB2"/trial.slug,usb/(trial.slug+".cfg")
    identity()
    if final.exists() or shortcut.exists():
        if not final.is_dir() or inventory(final)!=expected or shortcut.read_bytes()!=trial.shortcut:
            raise FileExistsError("USB trial differs; no overwrite")
        return
    # Keep the FAT32 parent cluster invariant. Moving a nested staging
    # directory out of a disposable parent can leave '..' pointing at it.
    dest = Path(tempfile.mkdtemp(dir=final.parent))
    created = dest.lstat()
    published = False
    try:
        shutil.copytree(trial.profile,dest,copy_function=shutil.copyfile,dirs_exist_ok=True)
        subprocess.run(["/bin/sync"],check=True)
        if inventory(dest)!=expected: raise ValueError("USB readback failed")
        identity()
        if not os.path.samestat(created, dest.lstat()) or shortcut.exists() or shortcut.is_symlink():
            raise FileExistsError("Staging directory changed or shortcut appeared")
        exchange(dest, final, exclusive=True)
        published = True
    finally:
        if not published and dest.exists() and os.path.samestat(created, dest.lstat()):
            shutil.rmtree(dest)
    identity()
    if inventory(final)!=expected: raise ValueError("Published directory changed")
    with shortcut.open("xb") as f:
        f.write(trial.shortcut); f.flush(); os.fsync(f.fileno())
    subprocess.run(["/bin/sync"],check=True)
    identity(final_read=True)
    if inventory(final)!=expected or shortcut.read_bytes()!=trial.shortcut: raise ValueError("Final readback failed")


def stage_scene(extension, mounts):
    extension=extension.resolve(strict=True)
    # Verify before building, touching the medium, or creating a private profile.
    team=verify_extension(extension)
    if mounts: verify_release(extension,team)
    with tempfile.TemporaryDirectory(prefix="camera-scene-",dir=ROOT/"build") as tmp:
        env=dict(os.environ, ORCHARD_CAMERA_OUT=tmp, ORCHARD_CAMERA_SIGNED_EXTENSION=str(extension),
                 ORCHARD_SCENE_WARMUP="0")
        subprocess.run(["bash",ROOT/"scripts/build_camera.sh","front-video"],cwd=ROOT,env=env,check=True)
        bundle=Path(tmp)/"OrchardFrontVideo.kext"
        if verify_extension(extension)!=team:
            raise ValueError("Signing identity changed; no deployment")
        expected=stage(SCENE,scene_bundle=bundle)
        if mounts:
            verify_release(extension,team)
            publish(*(x.resolve(strict=True) for x in mounts),expected,SCENE,scene_bundle=bundle)
        return expected


if __name__=="__main__":
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--usb",nargs=2,type=Path,metavar=("KINGSTON","INSTALLED_UBUNTU"))
    modes=parser.add_mutually_exclusive_group()
    modes.add_argument("--frame",action="store_true",help="stage the current camera-only burst trial")
    modes.add_argument("--batch",action="store_true",help="stage camera burst and the limited GP106 identity check")
    modes.add_argument("--scene",type=Path,metavar="SIGNED.systemextension",
                       help="build and stage the front scene driver for this signed camera extension")
    args=parser.parse_args()
    trial=SCENE if args.scene else BATCH if args.batch else BURST if args.frame else ID
    result=stage_scene(args.scene,args.usb) if args.scene else stage(trial)
    print(f"Private {trial.slug} profile: {len(result)} files; normal boot unchanged.")
    if args.usb:
        if not args.scene:
            publish(*(x.resolve(strict=True) for x in args.usb),result,trial)
        print(f"Kingston readback passed: /{trial.slug}.cfg")
