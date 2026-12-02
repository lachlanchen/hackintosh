"""Request one WPA2 association. Credentials stay on this Mac, not in a log."""
import argparse
import subprocess
from pathlib import Path


def dialog(label, hidden=False):
    script = ('set r to display dialog "' + label + '" default answer "" '
              + ('with hidden answer ' if hidden else '')
              + 'with title "Surface Orchard: built-in Wi-Fi" giving up after 120\n'
              + 'if gave up of r then error number -128\nreturn text returned of r')
    result = subprocess.run(["/usr/bin/osascript", "-e", script],
                            stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, timeout=135)
    if result.returncode:
        raise SystemExit("Local join cancelled; no association requested")
    return result.stdout.removesuffix(b"\n")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("client", type=Path)
    client = parser.parse_args().client.resolve(strict=True)
    ssid = dialog("Network name (SSID) for your WPA2-Personal network:")
    if not 1 <= len(ssid) <= 32 or any(c in ssid for c in (b"\0", b"\r", b"\n")):
        raise SystemExit("Invalid network name; nothing sent")
    password = dialog("Wi-Fi password (not saved):", hidden=True)
    if not 8 <= len(password) <= 63 or any(c in password for c in (b"\0", b"\r", b"\n")):
        raise SystemExit("Expected an 8-63 byte WPA2 passphrase; nothing sent")
    result = subprocess.run(["/usr/bin/sudo", "-n", str(client), "--connect", ssid],
                            input=password + b"\n", capture_output=True, timeout=45)
    if result.returncode:
        raise SystemExit("The driver rejected the join request")
    print("Association requested; credentials were not saved.")
