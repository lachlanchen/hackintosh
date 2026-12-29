"""Build Reply or Burst without replacing the preceding entry or changing daily devices."""
import argparse
import os
from pathlib import Path
from dataclasses import dataclass
import subprocess

from fusion_state import require
from stage_daily import check_daily_devices, direct_profiles, fingerprint
import stage_flow as flow

mesh, review, lease, wake = flow.mesh, flow.review, flow.lease, flow.wake
RADIO = "cbdbca3f173934bf7e40eb774abc07d2d881bb2d75845b1b679d345ffc067a3e"
CLIENTS = {"request-peer": "d58fba32821e549cd7e35adfdb9180642ba74adee4d9e052d3bc6396f24b3173",
           "peer-consent": "37bcfc7a874fa20e2f8c2e3c64d5a5a29d2144920964f6894c4d6c19c8b6bbbe",
           "OrchardWiFi": mesh.defaults.REPLY_MENU}
DESKTOP = mesh.REPLY.profile.parent / "reply-clients-1"

BURST_RADIO = "91c74ae0db37d3454fa39b2ec517a70b4459d9c034d9d131ed5cdbce13b5c65e"
BURST_CLIENTS = {"request-peer": "4683e405942f0f40997c204c49f07ce15c2c3f6ccc192a40852fa3adb8395e8d",
                 "peer-consent": "22f9104bcab7f20f6a2d8bdceaf96b3dfea9629c98e634bb94fa53315159a3c6",
                 "OrchardWiFi": mesh.defaults.BURST_MENU}
BURST_DESKTOP = mesh.BURST.profile.parent / "burst-clients-1"


@dataclass(frozen=True)
class Update:
    prior: str
    name: str
    previous: str
    radio: str
    clients: dict
    desktop: Path

    @property
    def identity(self):
        return mesh.devices.DESKTOP[self.name + ".cfg"]


def selection(burst):
    if burst:
        return Update("reply", "burst", RADIO, BURST_RADIO, BURST_CLIENTS, BURST_DESKTOP)
    return Update("flow", "reply", flow.RADIO, RADIO, CLIENTS, DESKTOP)


def project(original, station, *, burst=False):
    spec = selection(burst)
    profiles = direct_profiles()
    require(len(original) == 392 and fingerprint(original) == profiles[spec.prior][1] and
            original.get(review.WIFI_BIN) == spec.previous and station == spec.radio and
            original.get(review.GPU_BIN) == flow.POWER_LINES[1], "Wrong prior profile or unreviewed radio")
    files = original | {review.WIFI_BIN: station}
    check_daily_devices(spec.name, files)
    require(fingerprint(files) == profiles[spec.name][1], "Unexpected radio projection")
    return files


def helper(name, *, burst=False):
    spec = selection(burst)
    return wake.helper(name, root=spec.desktop, pins=spec.clients)


def verify(folder, files, *, burst=False):
    spec = selection(burst)
    wake.verify(folder, files, check=direct_profiles()[spec.name][2], radio=spec.radio,
                station_uuid=spec.identity, gpu_uuid=mesh.devices.LINES_UUID,
                lines=True, reply=True, burst=burst)


def main(action, radios=None, *, burst=False):
    spec = selection(burst)
    profiles = direct_profiles()
    fallback, _, check = profiles[spec.prior]
    trial, _, _ = profiles[spec.name]
    source, target = fallback.profile, trial.profile
    require(os.getuid() == os.geteuid() != 0 and action in ("prepare", "private", "publish", "check") and
            (len(radios or ()) == 2 if action == "prepare" else radios is None) and
            lease.receipt.cover.checked_workspace() == target.parent and
            subprocess.check_output(["/usr/bin/sw_vers", "-buildVersion"]).strip() == b"24G720",
            "Use the original desktop; supply two builds only for preparation")
    original = mesh.inventory(source)
    check(source, original)
    if action == "prepare":
        station, pin = review.paired(radios, review.RADIO, original)
        files = project(original, pin, burst=burst)
        wake.stage(source, target, files, station, source / review.GPU_BIN,
                   lambda path, data: verify(path, data, burst=burst))
        check(source, original)
        wake.clients(folder=spec.desktop, pins=spec.clients, identity=spec.identity, durable=True)
    else:
        files = project(original, spec.radio, burst=burst)
        verify(target, files, burst=burst)
    wake.desktop_files(profile=spec.name + ".cfg", lines=True)
    if action in ("check", "publish"):
        import flow_startup
        flow.join.publish_pair(original, files, write=action == "publish", startup=flow_startup,
                               fallback=fallback, target=trial,
                               ready=lambda: flow_startup.ready(reply=not burst, burst=burst))
    else:
        print(f"{spec.name.title()}: 391 files unchanged from {spec.prior.title()}. "
              "Radio and desktop clients verified. No USB change.")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__, allow_abbrev=False)
    parser.add_argument("action", choices=("prepare", "private", "publish", "check"))
    parser.add_argument("--radios", nargs=2, type=Path)
    parser.add_argument("--burst", action="store_true", help="select the Reply to Burst pair")
    options = parser.parse_args()
    main(options.action, options.radios, burst=options.burst)
