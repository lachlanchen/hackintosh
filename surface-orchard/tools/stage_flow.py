"""Stage the optional Flow desktop from reviewed Join inputs. No hardware requests."""
import os
import subprocess

from fusion_state import require
from gp106_imports import POWER_LINES
from stage_daily import check_daily_devices, fingerprint
import stage_join as join

mesh, review, lease, wake = join.mesh, join.review, join.lease, join.wake
RADIO = "ef75f3d87d39d4d889f615810e0541683aaa8ff6330925d296f568442c3b80b7"
CLIENTS = {"request-peer": "e196f81f3dce59fa4ee12ce5f67a074ae251cd9d0edb77e2e87f20cd90b77d62",
           "peer-consent": "cf4deb7df7e80c4578867baa6088c82c3ed8c635d40f1b166d7fcf6b56585c1e",
           "OrchardWiFi": mesh.defaults.FLOW_MENU}
DESKTOP = mesh.FLOW.profile.parent / "flow-clients-1"


def project(original, station, gpu):
    require(len(original) == 392 and fingerprint(original) == mesh.JOIN_TREE and
            original.get(review.WIFI_BIN) == join.RADIO and original.get(review.GPU_BIN) == join.POWER_LIMITS[1]
            and station == RADIO and gpu == POWER_LINES[1], "Need Join and both reviewed Flow builds")
    files = original | {review.WIFI_BIN: station, review.GPU_BIN: gpu}
    check_daily_devices("flow", files)
    require(fingerprint(files) == mesh.FLOW_TREE, "Unexpected Flow projection")
    return files


def helper(name):
    return wake.helper(name, root=DESKTOP, pins=CLIENTS)


def verify(folder, files):
    wake.verify(folder, files, check=mesh.check_flow, radio=RADIO, station_uuid=mesh.devices.FLOW_UUID,
                gpu_uuid=mesh.devices.LINES_UUID, lines=True)


def main(action, radios=None, boards=None):
    require(os.getuid() == os.geteuid() != 0 and action in ("prepare", "private", "publish", "check") and
            bool(radios) == bool(boards) == (action == "prepare") and
            lease.receipt.cover.checked_workspace() == mesh.FLOW.profile.parent and
            subprocess.check_output(["/usr/bin/sw_vers", "-buildVersion"]).strip() == b"24G720",
            "Use the original desktop and two build pairs for preparation only")
    original = mesh.inventory(mesh.JOIN.profile)
    mesh.check_join(mesh.JOIN.profile, original)
    if action == "prepare":
        station, pin = review.paired(radios, review.RADIO, original)
        gpu, board = review.paired(boards, review.GPU, original)
        files = project(original, pin, board)
        wake.stage(mesh.JOIN.profile, mesh.FLOW.profile, files, station, gpu, verify)
        mesh.check_join(mesh.JOIN.profile, original)
        wake.clients(folder=DESKTOP, pins=CLIENTS, identity=mesh.devices.FLOW_UUID, durable=True)
        print("Flow: matched two independent builds of each driver.")
    else:
        files = project(original, RADIO, POWER_LINES[1])
        verify(mesh.FLOW.profile, files)
    wake.desktop_files(profile="flow.cfg", lines=True)
    if action in ("check", "publish"):
        import flow_startup as startup
        join.publish_pair(original, files, write=action == "publish", startup=startup,
                          fallback=mesh.JOIN, target=mesh.FLOW)
    else:
        print("Flow: 392 files and desktop clients verified. No USB or system changes.")


if __name__ == "__main__":
    join.cli(__doc__, main)
