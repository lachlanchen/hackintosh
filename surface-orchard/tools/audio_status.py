"""Observe the AirPods link and Core Audio separately without printing peer identifiers."""
import json
import subprocess


def report(data):
    bt = next(iter(data.get("SPBluetoothDataType", [])), {})
    def airpods(group):
        return sum(any("airpods" in name.casefold() for name in entry)
                   for entry in bt.get(group, []))
    audio = [d for root in data.get("SPAudioDataType", []) for d in root.get("_items", [])
             if "bluetooth" in str(d.get("coreaudio_device_transport", "")).casefold()
             and "coreaudio_device_output" in d]
    return {"controller_on": bt.get("controller_properties", {}).get("controller_state") == "attrib_on",
            "airpods_named_connected": airpods("device_connected"),
            "airpods_named_disconnected": airpods("device_not_connected"),
            "bluetooth_audio_outputs": len(audio),
            "bluetooth_default_output": any(d.get("coreaudio_default_audio_output_device") == "spaudio_yes"
                                            for d in audio)}


def observe():
    data = subprocess.check_output(["/usr/sbin/system_profiler", "-json", "SPBluetoothDataType",
                                    "SPAudioDataType"], timeout=25)
    print(json.dumps(report(json.loads(data)), indent=2))


if __name__ == "__main__":
    observe()
