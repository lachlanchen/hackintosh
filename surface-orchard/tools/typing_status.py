"""Read the Type Cover driver's static layout and Boolean marker. No HID sessions."""
import plistlib
import subprocess


CLASS = "SurfaceTypeCoverHIDEventDriver"


def compatible(row):
    if (row.get("IOClass") != CLASS or row.get("CFBundleIdentifier") != "com.xavier.BigSurfaceHIDDriver"
            or row.get("Transport") != "USB" or row.get("VendorID") != 0x045E
            or row.get("ProductID") != 0x0922):
        return False
    pad, keys = row.get("Digitizer"), row.get("Keyboard")
    if not isinstance(pad, dict) or pad.get("Transducer Count") != 5 or not isinstance(keys, dict):
        return False
    for field, report in (("Contact Count", 4), ("Primary Button", 4), ("Input Mode", 7)):
        item = pad.get(field + " Element")
        if not isinstance(item, dict) or item.get("ReportID") != report:
            return False
    elements = keys.get("Elements")
    if not isinstance(elements, list):
        return False
    ids, ordinary = set(), False
    for item in elements:
        if not isinstance(item, dict):
            return False
        report, page, usage = (item.get(k) for k in ("ReportID", "UsagePage", "Usage"))
        if type(report) is not int or report not in (1, 2, 3) or page not in (7, 12):
            return False
        if page == 7:
            if report != 1 or type(usage) is not int:
                return False
            ordinary |= 4 <= usage < 224
        ids.add(report)
    ms = row.get("QuietTimeAfterTyping")
    return ordinary and ids == {1, 2, 3} and type(ms) is int and 0 < ms <= 1000


def status(rows):
    if not isinstance(rows, list) or len(rows) != 1 or not isinstance(rows[0], dict):
        return 77, "Type Cover: no unique driver; typing guard unverified."
    row = rows[0]
    if not compatible(row):
        return 77, "Type Cover: layout or timing not qualified; typing guard unverified."
    detail = f"Type Cover: SB2 USB layout, {row['QuietTimeAfterTyping']} ms."
    if row.get("OrchardTypingGuard") is True:
        return 0, detail + " Driver reports typing guard enabled."
    if row.get("OrchardTypingGuard") is False:
        return 77, detail + " Driver reports typing guard disabled."
    return 77, detail + " No typing guard marker; the timing setting alone is not proof."


def check():
    raw = subprocess.check_output(["/usr/sbin/ioreg", "-a", "-r", "-d", "1", "-c", CLASS], timeout=10)
    code, message = status(plistlib.loads(raw) if raw.strip() else [])
    print(message)
    return code
