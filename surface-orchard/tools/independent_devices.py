"""Observe independent devices. No requests, power changes or manual trial authorization."""
import re

from fusion_state import (CAMERA, CAMERA_KEYS, GPU, LINES_PROFILES, ONE_GPU_UUID, RADIO_KEYS, ROLE_KEYS, ROLE_RESULT,
                          WIFI, device, roles_match)

CAMERA_UUID = "9912CF41-9952-3E56-B63D-DF6343D80F50"
PASSIVE_UUID = "CCF81528-14DC-3657-B1F9-1347E265E1AF"
WIFI_UUID = "5C1D314C-276B-3A89-A113-8C0ED5FB4C48"
POLICY_UUID = "405B7F38-073C-362A-ADEC-1C4A0C2BFF0D"
MAP_UUID = "0648BD42-5E21-32AA-9163-AEA7BF60B2A6"
HOME_UUID = "42AC5022-7A81-3486-9DA9-3F556B4505A1"
WIRELESS_UUID = "94ACD24E-B1CE-348A-9BF6-EF09F62DE9F8"
SHARE_UUID = "CA614538-801E-3B7E-87E9-8ED405A14E18"
READY_UUID = "0E0AAE45-55CE-35F2-BABA-DD1621FDA0B2"
PEER_UUID = "E6588B89-B3F8-34D5-855B-F7B4C521D8CC"
RUN_UUID = "C6F78CB2-994A-35D0-8FF4-E202510E9CAA"
VISIT_UUID = "4593175E-B4B1-352A-AD7B-4B422F1434B3"
STEADY_UUID = "E6619B61-90E2-39C2-94D1-31B42A53075A"
RELAY_UUID = "700E9EF6-01B2-3AA3-A767-3E074272B199"
MESH_UUID = "FDB2E777-5E82-324C-B676-6380707393E0"
START_UUID = "22196E31-DBC7-3180-9713-26D09CC366E6"
WAKE_UUID = "37BE3E25-816B-3808-AF92-A9EA56BD05A1"
JOIN_UUID = "F2FEAD52-0CF1-3EE3-ACCC-C95F1FD9E47F"
FLOW_UUID = "A1F1E188-2934-3288-B62E-89CEB6D3889A"
REPLY_UUID = "D4BFC7D2-63C7-3139-8C51-09FAD4492688"
BURST_UUID = "BA3098A8-8319-3874-BC23-B4809BE2923B"
SEND_UUID = "E10E9A77-F223-307B-A83D-823ED3735CB3"
NEAR_UUID = "098FF677-E607-3406-8904-F86BB70E5446"
WAVE_UUID = "5FFDA38E-1B01-303A-A91D-4A6E9227AEB7"
CARRY_UUID = "F420FFE4-B82C-343D-9007-0AAC004AFFEA"
SIGNAL_UUID = "E346F913-8EE7-32D7-A6AB-DFD1F44B761D"
RETRY_UUID = "19E16EF0-6FDA-36F6-9945-897F61DE573D"
PULSE_UUID = "321C953B-719A-34B7-A306-CB932673B4A1"
RECEIPT_UUID = "892C8E59-6D50-3EF8-9BF4-06202D64B815"
DESKTOP = {"run.cfg": RUN_UUID, "visit.cfg": VISIT_UUID, "steady.cfg": STEADY_UUID, "relay.cfg": RELAY_UUID,
           "mesh.cfg": MESH_UUID, "start.cfg": START_UUID, "wake.cfg": WAKE_UUID, "join.cfg": JOIN_UUID,
           "flow.cfg": FLOW_UUID, "reply.cfg": REPLY_UUID, "burst.cfg": BURST_UUID, "send.cfg": SEND_UUID,
           "near.cfg": NEAR_UUID, "wave.cfg": WAVE_UUID, "carry.cfg": CARRY_UUID, "signal.cfg": SIGNAL_UUID, "retry.cfg": RETRY_UUID,
           "pulse.cfg": PULSE_UUID, "receipt.cfg": RECEIPT_UUID}
CAPTURE_UUID = "2F1E7271-A769-3787-B9EF-FF7F937159C1"
POWER_UUID = "3438D7C8-D864-345B-90B9-34C06A7028E3"
FENCED_UUID = "6EB87D12-2A5B-36AA-9D8D-DC8A95248BDA"
SETTLE_UUID = "60C30E00-2415-32EF-8D51-F6BCF345BAD5"
LIMITS_UUID = "89D3C5F9-CC3D-3332-97AE-1475D4237F0B"
LINES_UUID = "EEEDB8FC-3D25-3246-9CF0-00392C42E142"
POWER_PROFILES = {"relay.cfg": POWER_UUID, "mesh.cfg": FENCED_UUID, "start.cfg": FENCED_UUID,
                  "wake.cfg": SETTLE_UUID, "join.cfg": LIMITS_UUID, **dict.fromkeys(LINES_PROFILES, LINES_UUID)}
STATIONS = (WIFI_UUID, POLICY_UUID, MAP_UUID, HOME_UUID, WIRELESS_UUID, SHARE_UUID, READY_UUID, PEER_UUID,
            *DESKTOP.values())


def loaded_once(loaded, name, version, uuid):
    rows = [line for line in loaded.splitlines() if name in line]
    return len(rows) == 1 and re.search(r"\b" + re.escape(name) + r"\s+\(" + re.escape(version) +
                                        r"\)\s+" + uuid + r"\b", rows[0], re.I) is not None


def color(nodes, *, passive=False):
    parent, = nodes
    tags = CAMERA_KEYS + ("cio2-expired-seal", "independent-video")
    if passive:
        tags += ("independent-passive",)
    cam = device(parent, "0:20:3", (0x8086, 0x9d32, 0x8086, 0x7270, 1, 0x048000),
                 tags, "OrchardFrontVideo", CAMERA)
    value = cam.get("OrchardCameraMapState")
    if (len(parent["IORegistryEntryChildren"]) == 1 and cam.get("IOPCIUseDeviceMapper") is True and
            cam.get("OrchardBootPolicy") == "independent-video-v1" and
            (cam.get("OrchardInfraredPolicy") == "passive-once-v1" if passive else "OrchardInfraredPolicy" not in cam) and
            value in ("rgb-on-demand", "rgb-ready", "blocked", "expired")):
        return value, cam.get("IORegistryEntryID")
    return "unconfirmed", None


def station(radios, controllers):
    parent, = radios
    attached = "orchard,native-wifi-ready" in parent
    keys = RADIO_KEYS + ROLE_KEYS + ("peer-home", "independent-station")
    if attached:
        keys += ("native-wifi-ready",)
    gate = device(parent, "1:0:0", (0x11ab, 0x2b38, 7, 0x045e, 0, 0x020000), keys, "OrchardNativeGate", WIFI)
    if (gate.get("OrchardBootPolicy") != "independent-ac-v1" or
            gate.get("OrchardNativeRevision") != "binding-18" or "OrchardClassMismatch" in gate or
            gate.get("OrchardStationRoles") != "peer-home-v1" or gate.get("IOPCIUseDeviceMapper") is not True):
        return {}
    status = gate.get("OrchardNativeState")
    if not attached or status != "matching":
        if status not in ("waiting", "startup-blocked"):
            return {}
        data = {"auto_radio": status}
        step = gate.get("OrchardStartupCheck")
        if step in ("waiting-ac", "ac-timeout", "provider-lost", "preflight", "pci-identity",
                    "mapper-present", "map", "post-map", "mapped-claim", "publish"):
            data["auto_start_check"] = step
        elif status == "startup-blocked" and gate.get("OrchardRadioMapState") == "automatic-pending":
            data["auto_start_check"] = "before mapping; cause unknown"
        return data
    children = parent["IORegistryEntryChildren"]
    card, = controllers
    ident = card.get("IORegistryEntryID")
    if (len(children) != 2 or not any(child.get("IORegistryEntryID") == ident and
            child.get("IOObjectClass") == "MarvellW8897Controller" for child in children) or
            type(ident) is not int or not 0 < ident < 1 << 64 or
            card.get("OrchardBootPolicy") != "independent-ac-v1" or
            card.get("CFBundleIdentifier") != WIFI or "OrchardNoticeError" in card or
            "OrchardStationStopped" in card):
        return {}
    phase = card.get("OrchardBootStage")
    if phase not in ("waiting", "firmware", "register", "initializing", "blocked"):
        return {}
    data = {"auto_radio": phase}
    if phase == "initializing" and roles_match(True, card.get(ROLE_RESULT), card, dock=True,
                                               initial=card.get("OrchardInitialRoles")):
        data.update(fusion_station=ident, fusion_roles=True, fusion_role_result=1, fusion_dock=True,
                    fusion_peer=True,
                    fusion_initial_roles=card["OrchardInitialRoles"])
    return data


def observe(loaded, cameras, radios, controllers):
    # Never issue manual map / start tokens. A missing sibling is diagnostic only.
    desktop = next((name for name, uuid in DESKTOP.items() if loaded_once(loaded, WIFI, "1.0.0", uuid)), None)
    late = desktop is not None
    peer = late or loaded_once(loaded, WIFI, "1.0.0", PEER_UUID)
    gpu = POWER_PROFILES.get(desktop, CAPTURE_UUID if peer else ONE_GPU_UUID)
    data = {"fusion_trial": "auto", "auto_video": "unconfirmed", "auto_radio": "unconfirmed",
            "auto_gtx_loaded": loaded_once(loaded, GPU, "0.1.0", gpu)}
    passive = loaded_once(loaded, CAMERA, "0.1.0", PASSIVE_UUID)
    if passive or loaded_once(loaded, CAMERA, "0.1.0", CAMERA_UUID):
        try:
            data["auto_video"], identity = color(cameras, passive=passive)
            if type(identity) is int and 0 < identity < 1 << 64:
                data["auto_camera"] = identity
                if passive:
                    data["auto_passive"] = True
        except (TypeError, ValueError, KeyError, AttributeError):
            pass
    ready = peer or loaded_once(loaded, WIFI, "1.0.0", READY_UUID)
    share = ready or loaded_once(loaded, WIFI, "1.0.0", SHARE_UUID)
    wireless = share or loaded_once(loaded, WIFI, "1.0.0", WIRELESS_UUID)
    home = wireless or loaded_once(loaded, WIFI, "1.0.0", HOME_UUID)
    mapped = home or loaded_once(loaded, WIFI, "1.0.0", MAP_UUID)
    policy = mapped or loaded_once(loaded, WIFI, "1.0.0", POLICY_UUID)
    if policy or loaded_once(loaded, WIFI, "1.0.0", WIFI_UUID):
        try:
            data.update(station(radios, controllers))
            if late and "auto_radio" in data and not data.get("fusion_peer"):
                # Diagnostic only. Do not set any of the role or permission flags.
                data["auto_station_family"] = desktop
            if policy and data.get("fusion_peer") is True:
                data["auto_policy"] = True
                if mapped:
                    data["auto_map"] = True
                if home:
                    data["auto_home36"] = True
                if wireless:
                    data["auto_wireless"] = True
                if share:
                    data["auto_share"] = True
                if ready:
                    data["auto_ready"] = True
                if peer:
                    data["auto_peer"] = True
                if late:
                    data["auto_late"] = True
                if late and desktop != "run.cfg":
                    data["auto_" + desktop.removesuffix(".cfg")] = True
        except (TypeError, ValueError, KeyError, AttributeError):
            pass
    return data
