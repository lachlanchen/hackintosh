"""Build Reply through Receipt without replacing the preceding entry or changing daily devices."""
import argparse
import os
from pathlib import Path
from dataclasses import dataclass
import subprocess

from fusion_state import require
import build_receipt_clients as receipt_build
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

SEND_RADIO = "72252dec44e93e6ad008af68f522b606980305cecaa19b6fed7dd79b0e009525"
SEND_CLIENTS = {"request-peer": "4eda599d5e105b6dd6661232f5aaddc540f7e765c3302e9ed3fb8deac9183323",
                "peer-consent": "0d2885fb96432e49cbd2c5222b913e9510e3ecfd95dccc7058ab3853d8fdef57",
                "OrchardWiFi": mesh.defaults.SEND_MENU}
SEND_DESKTOP = mesh.SEND.profile.parent / "send-clients-1"

NEAR_RADIO = "2a39eebff557f1ef50d3605ef2caea8496e7374d5671b82a9f2ade0a681a21f8"
NEAR_CLIENTS = {"request-peer": "8584def28080798fc1ca67e2153808a8500062944d3c6ab487f40d0fd0f26614",
                "peer-consent": "4e6789c255ff7cf6dda05702a02ebf9120e214e0a228b94e8642553f73c3f0e3",
                "OrchardWiFi": mesh.defaults.NEAR_MENU}
NEAR_DESKTOP = mesh.NEAR.profile.parent / "near-clients-1"

WAVE_RADIO = "f931e63fb2ceb9b5e1c4ad8901f9eb810a00f017f6d7c15c5b778c2e17541e79"
WAVE_CLIENTS = {"request-peer": "b7d28cc3726119097b48fd385619f739fc0b93fbf8da3bc535a1895585cec7b5",
                "peer-consent": "6af0ca4dce6dc878d9380321be27d69fa56a3c3f99c28f170e1e811d0ffd7bdc",
                "OrchardWiFi": mesh.defaults.WAVE_MENU}
WAVE_DESKTOP = mesh.WAVE.profile.parent / "wave-clients-1"

CARRY_RADIO = "fe9cd0bbf9c57d1f3af1f67857fd4db917a889c1cc275d7473977eec7619189c"
CARRY_CLIENTS = {"request-peer": "dcb9ef26c50d87a8ad20aa3203adbdc89f781b769dccd6d8ec1ba68f1c7b33c5",
                 "peer-consent": "da5ccb4a4a61c52f35c7a7e8f04e499b9eab254e5779b9a38511dda079033348",
                 "OrchardWiFi": mesh.defaults.CARRY_MENU}
CARRY_DESKTOP = mesh.CARRY.profile.parent / "carry-clients-1"

SIGNAL_RADIO = "d38f87754a17e5f936e4575c00cc3b41bff7922a259ea99a889c5f6dfef5a39a"
SIGNAL_CLIENTS = {"request-peer": "f4af40ba141ba45c331a2e956740a4e9d447c24cdd0c022841f313e30fb5c400",
                  "peer-consent": "b40d4c39548f96a39e950c8848bb26184565de1f0059df145f5848c27b6da9e2",
                  "OrchardWiFi": mesh.defaults.SIGNAL_MENU}
SIGNAL_DESKTOP = mesh.SIGNAL.profile.parent / "signal-clients-1"

RETRY_RADIO = "5cdda48a8700e361e6e37c6a56a377f26342e3f44c270b6ce8b261da633a75ad"
RETRY_CLIENTS = {"request-peer": "0cadaa7e56687da713706dd0e3495f72b142359c23971048a06b7230ba1b4229",
                 "peer-consent": "59d88f9ef659aa7806d79e6daf6ed78b9a0a8d1e403717616fe563a44d6d85ea",
                 "OrchardWiFi": mesh.defaults.RETRY_MENU}
RETRY_DESKTOP = mesh.RETRY.profile.parent / "retry-clients-1"

RECEIPT_CLIENTS = receipt_build.CLIENTS | {"OrchardWiFi": mesh.defaults.RECEIPT_MENU}
RECEIPT_DESKTOP = mesh.RECEIPT.profile.parent / "receipt-clients-1"
RECEIPT_RADIO = receipt_build.RADIO
PULSE_RADIO = "b65dea4f7bc5482edd73d919995ae24d2f5ebeb48b64b6f58968a2cc1c0fbbac"
PULSE_CLIENTS = {"request-peer": "109793ca32539b8f41d09dd0e6ac81bde8c828a25a31ba1487172d0d1d59c828",
                 "peer-consent": "8d264c4da7816ee598cdd066d577b75fba9c9e219c93746e2b723b502dc44ee0",
                 "OrchardWiFi": mesh.defaults.PULSE_MENU}
PULSE_DESKTOP = mesh.PULSE.profile.parent / "pulse-clients-1"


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


def selection(burst=False, send=False, near=False, wave=False, carry=False, signal=False, retry=False, pulse=False, receipt=False):
    require(sum((burst, send, near, wave, carry, signal, retry, pulse, receipt)) <= 1, "Select one station pair")
    if receipt:
        return Update("pulse", "receipt", PULSE_RADIO, RECEIPT_RADIO, RECEIPT_CLIENTS, RECEIPT_DESKTOP)
    if pulse:
        return Update("retry", "pulse", RETRY_RADIO, PULSE_RADIO, PULSE_CLIENTS, PULSE_DESKTOP)
    if retry:
        return Update("signal", "retry", SIGNAL_RADIO, RETRY_RADIO, RETRY_CLIENTS, RETRY_DESKTOP)
    if signal:
        return Update("carry", "signal", CARRY_RADIO, SIGNAL_RADIO, SIGNAL_CLIENTS, SIGNAL_DESKTOP)
    if carry:
        return Update("wave", "carry", WAVE_RADIO, CARRY_RADIO, CARRY_CLIENTS, CARRY_DESKTOP)
    if wave:
        return Update("near", "wave", NEAR_RADIO, WAVE_RADIO, WAVE_CLIENTS, WAVE_DESKTOP)
    if near:
        return Update("send", "near", SEND_RADIO, NEAR_RADIO, NEAR_CLIENTS, NEAR_DESKTOP)
    if send:
        return Update("burst", "send", BURST_RADIO, SEND_RADIO, SEND_CLIENTS, SEND_DESKTOP)
    if burst:
        return Update("reply", "burst", RADIO, BURST_RADIO, BURST_CLIENTS, BURST_DESKTOP)
    return Update("flow", "reply", flow.RADIO, RADIO, CLIENTS, DESKTOP)


def project(original, station, *, burst=False, send=False, near=False, wave=False, carry=False, signal=False, retry=False, pulse=False, receipt=False):
    spec = selection(burst, send, near, wave, carry, signal, retry, pulse, receipt)
    profiles = direct_profiles()
    require(len(original) == 392 and fingerprint(original) == profiles[spec.prior][1] and
            original.get(review.WIFI_BIN) == spec.previous and station == spec.radio and
            original.get(review.GPU_BIN) == flow.POWER_LINES[1], "Wrong prior profile or unreviewed radio")
    files = original | {review.WIFI_BIN: station}
    check_daily_devices(spec.name, files)
    require(fingerprint(files) == profiles[spec.name][1], "Unexpected radio projection")
    return files


def helper(name, *, burst=False, send=False, near=False, wave=False, carry=False, signal=False, retry=False, pulse=False, receipt=False):
    spec = selection(burst, send, near, wave, carry, signal, retry, pulse, receipt)
    return wake.helper(name, root=spec.desktop, pins=spec.clients)


def verify(folder, files, *, burst=False, send=False, near=False, wave=False, carry=False, signal=False, retry=False, pulse=False, receipt=False):
    spec = selection(burst, send, near, wave, carry, signal, retry, pulse, receipt)
    # A later radio must still prove every earlier handoff, not just its new one.
    overlap = carry or signal or retry or pulse or receipt
    drain = wave or overlap
    try_entry = near or drain
    has_receipt = send or try_entry
    wake.verify(folder, files, check=direct_profiles()[spec.name][2], radio=spec.radio,
                station_uuid=spec.identity, gpu_uuid=mesh.devices.LINES_UUID,
                lines=True, reply=True, burst=burst or has_receipt, tx_receipt=has_receipt,
                try_entry=try_entry, wave=drain, overlap=overlap, follow=signal or retry or pulse or receipt,
                repeat=retry or pulse or receipt, embedded=pulse or receipt, receipt_turns=receipt)


def main(action, radios=None, *, burst=False, send=False, near=False, wave=False, carry=False, signal=False, retry=False, pulse=False, receipt=False):
    spec = selection(burst, send, near, wave, carry, signal, retry, pulse, receipt)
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
        files = project(original, pin, burst=burst, send=send, near=near, wave=wave, carry=carry, signal=signal, retry=retry, pulse=pulse, receipt=receipt)
        wake.stage(source, target, files, station, source / review.GPU_BIN,
                   lambda path, data: verify(path, data, burst=burst, send=send, near=near, wave=wave, carry=carry, signal=signal, retry=retry, pulse=pulse, receipt=receipt))
        check(source, original)
        wake.clients(folder=spec.desktop, pins=spec.clients, identity=spec.identity, durable=True)
    else:
        files = project(original, spec.radio, burst=burst, send=send, near=near, wave=wave, carry=carry, signal=signal, retry=retry, pulse=pulse, receipt=receipt)
        verify(target, files, burst=burst, send=send, near=near, wave=wave, carry=carry, signal=signal, retry=retry, pulse=pulse, receipt=receipt)
    wake.desktop_files(profile=spec.name + ".cfg", lines=True)
    if action in ("check", "publish"):
        import flow_startup
        flow.join.publish_pair(original, files, write=action == "publish", startup=flow_startup,
                               fallback=fallback, target=trial,
                               ready=lambda: flow_startup.ready(reply=not (burst or send or near or wave or carry or signal or retry or pulse or receipt), burst=burst, send=send, near=near, wave=wave, carry=carry, signal=signal, retry=retry, pulse=pulse, receipt=receipt))
    else:
        print(f"{spec.name.title()}: 391 files unchanged from {spec.prior.title()}. "
              "Radio and desktop clients verified. No USB change.")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__, allow_abbrev=False)
    parser.add_argument("action", choices=("prepare", "private", "publish", "check"))
    parser.add_argument("--radios", nargs=2, type=Path)
    group = parser.add_mutually_exclusive_group()
    group.add_argument("--wave", action="store_true", help="select the Near to Wave pair")
    group.add_argument("--carry", action="store_true", help="select the Wave to Carry pair")
    group.add_argument("--receipt", action="store_true", help="select the Pulse to Receipt pair")
    group.add_argument("--pulse", action="store_true", help="select the Retry to Pulse pair")
    group.add_argument("--retry", action="store_true", help="select the Signal to Retry pair")
    group.add_argument("--signal", action="store_true", help="select the Carry to Signal pair")
    group.add_argument("--near", action="store_true", help="select the Send to Near pair")
    group.add_argument("--send", action="store_true", help="select the Burst to Send pair")
    group.add_argument("--burst", action="store_true", help="select the Reply to Burst pair")
    options = parser.parse_args()
    main(options.action, options.radios, burst=options.burst, send=options.send, near=options.near, wave=options.wave, carry=options.carry, signal=options.signal, retry=options.retry, pulse=options.pulse, receipt=options.receipt)
