"""Read the three qualified SB2 SKY profiles in place. No driver or image I/O."""
from dataclasses import dataclass, field
from hashlib import sha256
from math import atan, degrees, hypot
import struct

from camera_framing import PROFILES, WINDOWS, dimensions

PINS = {
    "OV5693": "8f539a5ed7a9615b4cb772674a0192700e2ab9215fe82eb0f7b3523f201d22ed",
    "OV8865": "a15c28ed6329a7c3f024acfa2c4b1f45f2561fcbbcaccc091be19862f540478c",
    "OV7251": "b140212b04ff4c774e2ba7e41c0d0866d46220e1d092cfe81dc4c9d25647c752",
}
MATRIX = struct.Struct("<I4H18i")


@dataclass(frozen=True)
class Optics:
    size: tuple
    focal_mm: float
    pitch_um: float
    shading: tuple
    lights: tuple
    grids: bytes = field(repr=False)

    def fov(self, span):
        if len(span) != 2 or any(not 0 < v <= maximum for v, maximum in zip(span, self.size)):
            raise ValueError("Window exceeds sensor profile")
        scale = self.pitch_um / (2000 * self.focal_mm)
        return tuple(2 * degrees(atan(v * scale)) for v in (*span, hypot(*span)))


def records(blob, pin):
    # These files have CPFF and an outer section header before AIQB. Do
    # not scan for magic strings or interpret the following HALB as CMC.
    if not 64 <= len(blob) <= 1024*1024 or sha256(blob).hexdigest() != pin:
        raise ValueError("Unrecognized camera calibration")
    total = struct.unpack_from("<4sI", blob)
    section, kind, version, tag, length = struct.unpack_from("<IHH4sI", blob, 24)
    end = 32 + length
    if (total != (b"CPFF", len(blob)) or section != length + 8 or
            (kind, version, tag) != (2, 1, b"AIQB") or length < 24 or
            end + 16 > len(blob) or blob[end+8:end+12] != b"HALB"):
        raise ValueError("Invalid SKY section boundaries")
    found = {}
    offset = 56
    while offset < end:
        if end - offset < 8:
            raise ValueError("Truncated calibration header")
        size, fmt, key, ident = struct.unpack_from("<IBBH", blob, offset)
        if size < 8 or size % 8 or size > end - offset:
            raise ValueError("Invalid calibration record length")
        if ident in (2, 5, 10, 13, 18):
            if ident in found or key:
                raise ValueError("Ambiguous calibration record")
            found[ident] = (fmt, blob[offset+8:offset+size])
        offset += size
    return found


def parse(blob, pin, geometry, infrared):
    rows = records(blob, pin)
    if set(rows) != ({2, 5, 10, 13} if infrared else {2, 5, 10, 13, 18}):
        raise ValueError("Missing or unexpected module records")
    fmt, gen = rows[2]
    if ((fmt, len(gen)) not in ((100, 8), (102, 32)) or
            struct.unpack_from("<4H", gen) != (*geometry, 10, 0 if infrared else 2) or
            rows[5] != (100, struct.pack("<4H", *([1023]*4)))):
        raise ValueError("Mismatched RAW10 sensor or saturation level")
    fmt, lens = rows[13]
    if fmt != 101 or len(lens) not in (72, 80):
        raise ValueError("Unsupported optics record")
    focal, vertical, horizontal, w, h = struct.unpack_from("<5H", lens, 6)
    if (not 100 <= focal <= 500 or not 100 <= horizontal <= 400 or
            vertical != horizontal or (w, h) != geometry):
        raise ValueError("Inconsistent camera geometry")
    fmt, lsc = rows[10]
    if fmt != 100 or len(lsc) < 8:
        raise ValueError("Unsupported shading record")
    _, count, cols, lines = struct.unpack_from("<4H", lsc)
    if (count != (1 if infrared else 5) or min(cols, lines) < 2 or
            len(lsc) != 8 + count * (8 + cols*lines*8)):
        raise ValueError("Inconsistent shading grids")
    lights = []
    if not infrared:
        fmt, color = rows[18]
        if (fmt != 100 or len(color) != 512 or color[:2] != b"\x06\x00" or any(color[506:])):
            raise ValueError("Unsupported lighting record")
        for _, rg, bg, _, _, *coeff in MATRIX.iter_unpack(color[2:506]):
            if (not 64 <= min(rg, bg) <= max(rg, bg) <= 320 or
                    any(abs(sum(coeff[i:i+3])-65536) > 1 for i in range(0, 18, 3))):
                raise ValueError("Inconsistent chromaticity or matrix scale")
            # Q8 sensor ratios and Q16 row sums are inferred for these profiles only.
            lights.append((rg/256, bg/256))
    return Optics(geometry, focal/100, horizontal/100, (count, cols, lines), tuple(lights), lsc[8:])


def profiles(root):
    store = root.resolve(strict=True) / "Windows/System32/DriverStore/FileRepository"

    def read(sensor, model, suffix):
        paths = list(store.glob(f"{sensor.lower()}.inf_amd64_*/{sensor}_{model}_SKY{suffix}"))
        if (len(paths) != 1 or paths[0].resolve(strict=True) != paths[0] or
                not paths[0].is_file() or not 0 < paths[0].stat().st_size <= 1024*1024):
            raise ValueError(f"{sensor}: missing, ambiguous or invalid Windows camera profile")
        with paths[0].open("rb") as stream:
            return stream.read(1024*1024 + 1)

    result = {}
    for name, sensor, model, pin in PROFILES:
        geometry, _ = dimensions(read(sensor, model, "_pipeCfg.bin"), pin)
        result[name] = parse(read(sensor, model, ".cpf"), PINS[sensor], geometry, name == "IR")
    return result


def compare(root):
    modules = profiles(root)
    print("Nominal rectilinear angles (degrees): horizontal x vertical, diagonal.")
    print("Windows geometry estimates, not measured coverage or active camera state.")
    for name, sensor, _, _ in PROFILES:
        lens = modules[name]
        n, w, h = lens.shading
        print(f"{name} {sensor}: {lens.focal_mm:.2f} mm, {lens.pitch_um:.2f} um pixels; "
              f"{n} shading grids ({w} x {h}), {len(lens.lights)} color references")
        spans = {"profile": lens.size}
        if name == "Front":
            spans.update(WINDOWS)
        elif name == "Rear":
            spans["active"] = (3264, 2448)
            spans["nominal span"] = (3200, 2400)
        for label, span in spans.items():
            x, y, d = lens.fov(span)
            print(f"  {label} {span[0]} x {span[1]}: {x:.1f} x {y:.1f}, {d:.1f}")
    print("Profiles read in memory only. IR standby ID does not imply a streaming camera.")
    return 0
