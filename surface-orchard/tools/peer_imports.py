"""Ask kmutil about the peer imports without packaging the controller or any code."""
from hashlib import sha256
import plistlib

from boot_imports import reference_report
from native_layout import require
from verify_native_imports import check_symbols


def compare(required, station, revision):
    from stage_station import STATION_FILES, WIFI_INFO
    from stage_fusion import EXTRA
    info_file = station.parent.parent/"Info.plist"
    raw = info_file.read_bytes()
    require(info_file.resolve(strict=True) == info_file and sha256(raw).hexdigest() ==
            {12: STATION_FILES, 18: EXTRA}[revision][WIFI_INFO], "Different station declaration")
    libraries = plistlib.loads(raw)["OSBundleLibraries"]
    return check_symbols(required, reference_report(required, libraries), libraries)
