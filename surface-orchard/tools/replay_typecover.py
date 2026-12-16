"""Compile the pinned, patched Type Cover callbacks against in-memory HID doubles."""
from pathlib import Path
import subprocess
import sys
import tempfile


ROOT = Path(__file__).resolve().parents[1]


def block(path, start, end):
    source = path.read_text(encoding="utf-8")
    if source.count(start) != 1:
        raise ValueError(f"unexpected definition in {path.name}: {start}")
    offset = source.index(start)
    return source[offset:source.index(end, offset)]


def replay(src):
    # Keep the real class declaration, key/volume dispatch, cached-count parent
    # and power callbacks. Only IOKit, the sensor decoder and event sink are fake.
    cover = src / "SurfaceTypeCoverHIDEventDriver.cpp"
    parent = src / "VoodooI2CMultitouchHIDEventDriver.cpp"
    precision = src / "VoodooI2CPrecisionTouchpadHIDEventDriver.cpp"
    if "#define INPUT_MODE_TOUCHPAD 0x03" not in precision.with_suffix(".hpp").read_text().splitlines():
        raise ValueError("Unexpected precision mode")
    fixture = (ROOT / "tests/typecover_callbacks.cpp").read_text()
    marker = "// PINNED CALLBACKS"
    if fixture.count(marker) != 1 or (src / "TypingGate.hpp").read_bytes() != (
            ROOT / "trackpad/TypingGate.hpp").read_bytes():
        raise ValueError("unexpected Type Cover fixture or guard")
    code = "\n".join((
        "#pragma clang diagnostic push",
        '#pragma clang diagnostic ignored "-Wunused-parameter"',
        block(parent, "void VoodooI2CMultitouchHIDEventDriver::handleInterruptReport(",
              "void VoodooI2CMultitouchHIDEventDriver::handleDigitizerReport("),
        "#pragma clang diagnostic pop",
        "#define super VoodooI2CMultitouchHIDEventDriver",
        block(precision, "void VoodooI2CPrecisionTouchpadHIDEventDriver::enterPrecisionTouchpadMode(",
              "bool VoodooI2CPrecisionTouchpadHIDEventDriver::handleStart("),
        block(precision, "IOReturn VoodooI2CPrecisionTouchpadHIDEventDriver::setPowerState(",
              "\n}") + "\n}",
        "#undef super",
        block(cover.with_suffix(".hpp"), "class EXPORT SurfaceTypeCoverHIDEventDriver", "#endif"),
        block(cover, "#define kHIDIncrVolume", "IOReturn SurfaceTypeCoverHIDEventDriver::parseElements("),
        "#undef super",
    ))
    flags = ["/usr/bin/xcrun", "clang++", "-std=c++17", "-O1", "-Wall", "-Wextra", "-Werror",
             "-fno-omit-frame-pointer", "-fsanitize=address,undefined", "-fno-sanitize-recover=all"]
    with tempfile.TemporaryDirectory(prefix="typing.", dir=ROOT / "build") as work:
        exe = Path(work) / "test"
        subprocess.run([*flags, ROOT / "tests/typing_gate.cpp", "-o", exe], check=True)
        subprocess.run([exe], check=True)
        subprocess.run([*flags, "-I", src, "-x", "c++", "-", "-o", exe],
                       input=fixture.replace(marker, code), check=True, text=True)
        subprocess.run([exe], check=True)


if __name__ == "__main__":
    replay(Path(sys.argv[1]).resolve())
