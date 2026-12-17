"""Extract this project's pinned sm_61 step, not a loader for arbitrary CUDA binaries."""
from dataclasses import dataclass
import hashlib
import struct
from typing import Optional

CUBIN_HASH = "74d28ea9eb0ed125f4d51ded2ada7b880df199a4394f72564a06dcb95494d2d5"
ARCHIVE_HASH = "5c9d417de6fe8a0ea9c67e2872bea3d51e1f7d888d5aa20c76e53a53c63ba9d9"
TARGETS = tuple((i-15)/8 for i in range(32))
ACTION_HASH = "f2ddd5db887b37b008c87a626c13ae9d5079cfa8feafd192603f0eab2c4def89"


def step_results():
    """Exact little-endian binary32 results for the fixed sub.rn / fma.rn sequence."""
    def rounded(x):
        return struct.unpack("<f", struct.pack("<f", x))[0]

    weights = [0.0] * len(TARGETS)
    for _ in range(24):
        # With these bounded dyadic inputs scaling by 1/4 and the sum are exact
        # in binary64. Only the explicit binary32 rounding points affect the result.
        weights = [rounded(w + 0.25 * rounded(y - w)) for w, y in zip(weights, TARGETS)]
        yield struct.pack("<32f", *weights)


@dataclass(frozen=True)
class DriverNotes:
    api: Optional[int]
    exit_offset: int
    workarounds: tuple
    relocation_actions: bytes


def driver_notes(global_attrs, attrs, symbol, text, actions, *, archived=False):
    """Inspect our two ptxas outputs only. These checks are not a linker."""
    # Do not hide repeated or conflicting stack records in a dict.
    expected = ([(0x2f, 7), (0x23, 0), (0x12, 0), (0x11, 0)] if archived else
                [(0x2f, 7), (0x12, 0), (0x11, 0), (0x12, 0)])
    if global_attrs != [(key, struct.pack("<II", symbol, value)) for key, value in expected]:
        raise ValueError("Unexpected register count, stack or frame size")
    keys = [0x30, 0x2a, 0x0a, 0x19, 0x17, 0x17, 0x1b, 0x1c, 0x10]
    if [key for key, _ in attrs] != (keys if archived else [0x37] + keys):
        raise ValueError("Unreviewed entry metadata")
    meta = dict(attrs)
    if ((not archived and meta[0x37] != struct.pack("<I", 124)) or meta[0x1b] != struct.pack("<H", 255) or
            meta[0x30] != bytes(2) or meta[0x2a] != bytes(2)):
        raise ValueError("Unexpected compiler attributes")
    if (meta[0x1c] != struct.pack("<I", 144) or
            text[144:152] != struct.pack("<Q", 0xe30000000007000f)):
        raise ValueError("Exit offset disagrees with the reviewed instruction")
    if archived:
        if actions is not None:
            raise ValueError("Unexpected actions in 10.2 step")
        return DriverNotes(None, 144, ("SW2393858", "SW1850030"), b"")
    if len(actions) != 16 or hashlib.sha256(actions).hexdigest() != ACTION_HASH:
        raise ValueError("Unreviewed NVIDIA driver actions")
    return DriverNotes(124, 144, ("SW2393858", "SW1850030"), actions)


@dataclass(frozen=True)
class Step:
    text: bytes
    constants: bytes
    registers: int
    threads: tuple
    parameters: tuple
    driver: DriverNotes

    def header(self):
        def array(name, data):
            rows = [", ".join(f"0x{b:02x}" for b in data[i:i+16]) for i in range(0,len(data),16)]
            return f"constexpr unsigned char {name}[] = {{\n    " + ",\n    ".join(rows) + "\n};\n"
        targets = struct.pack("<32f", *TARGETS)
        return ("#pragma once\nnamespace orchard { namespace step {\n" +
                array("code",self.text) + array("targets",targets) +
                f"constexpr unsigned constants = {len(self.constants)}, registers = {self.registers};\n" +
                f"constexpr unsigned threads = {self.threads[0]}, weightsArg = {self.parameters[0]}, " +
                f"labelsArg = {self.parameters[1]};\n}} }}\n")


def section_table(data):
    """Inspect small local ptxas outputs. Does not produce a launchable Step."""
    return _sections(data, 124)


def _sections(data, version):
    if not 64 <= len(data) <= 1 << 20:
        raise ValueError("Unexpected compiler output size")
    elf = struct.unpack_from("<16sHHIQQQIHHHHHH",data)
    if (elf[0][:6] != b"\x7fELF\x02\x01" or elf[1:4] != (2,190,version)
            or elf[7] != 0x3d053d or elf[11] != 64 or not 0 < elf[13] < elf[12] <= 64
            or elf[6] < 64 or elf[6]+64*elf[12] > len(data)):
        raise ValueError("Not the expected little-endian CUDA executable")
    headers = list(struct.iter_unpack("<IIQQQQIIQQ",data[elf[6]:elf[6]+64*elf[12]]))

    def payload(h):
        if h[1] == 8 or h[4]+h[5] > len(data):
            raise ValueError("Missing section data")
        return data[h[4]:h[4]+h[5]]

    names = payload(headers[elf[13]])
    sections = {names[h[0]:names.index(b"\0",h[0])].decode():h for h in headers}
    if len(sections) != len(headers):
        raise ValueError("Duplicate section name")
    return headers,sections,payload


def attributes(stream):
    """The reviewed .nv.info streams have four-byte records and optional payloads."""
    at = 0
    while at < len(stream):
        if len(stream)-at < 4:
            raise ValueError("Truncated CUDA attribute")
        fmt, key, val = struct.unpack_from("<BBH",stream,at)
        at += 4
        if fmt == 4:
            if val > len(stream)-at or val % 4:
                raise ValueError("Invalid CUDA attribute size")
            yield key,stream[at:at+val]
            at += val
        elif fmt in (1,3):
            yield key,struct.pack("<H",val)
        else:
            raise ValueError("Unexpected CUDA attribute")


def block_dimensions(attrs):
    values = [v for key, v in attrs if key == 0x10]
    if len(values) != 1 or len(values[0]) != 12:
        raise ValueError("Expected one REQNTID record")
    return struct.unpack("<III", values[0])


def extract(data):
    return _extract(data, archived=False)


def compare_archive(data, reference):
    """Require the 10.2.89 and 12.4.131 images to describe the same launch."""
    current = extract(reference)
    older = _extract(data, archived=True)
    if (older.text != current.text or older.constants != current.constants or
            older.registers != current.registers or older.threads != current.threads or
            older.parameters != current.parameters or older.driver.exit_offset != current.driver.exit_offset or
            older.driver.workarounds != current.driver.workarounds):
        raise ValueError("Different sm_61 instruction stream or launch contract")
    return older


def _extract(data, *, archived):
    if type(data) is not bytes:
        raise ValueError("Only an immutable reviewed step image is accepted")
    if archived:
        if len(data) != 1736 or hashlib.sha256(data).hexdigest() != ARCHIVE_HASH:
            raise ValueError("Expected the exact 10.2.89 step cubin")
    elif len(data) != 2120 or hashlib.sha256(data).hexdigest() != CUBIN_HASH:
        raise ValueError("Only the reviewed sm_61 step cubin is accepted")
    headers,sections,payload = _sections(data, 102 if archived else 124)
    text, cb = sections[".text.step"], sections[".nv.constant0.step"]
    syms = list(struct.iter_unpack("<IBBHQQ",payload(sections[".symtab"])))
    name, kind, visibility, section, start, size = syms[text[7]&0xffffff]
    strings = payload(sections[".strtab"])
    if (strings[name:strings.index(b"\0",name)] != b"step" or (kind,visibility,start) != (0x12,0x10,0)
            or headers[section] != text or size != text[5] or text[1:3] != (1,6) or text[8] != 32):
        raise ValueError("Expected one complete executable step symbol")
    attrs = list(attributes(payload(sections[".nv.info.step"])))
    actions = sections.get(".nv.rel.action")
    if (any(h[1] in (4, 9) for h in headers) or sections[".nv.info.step"][7] != section or
            (archived and (actions or any(h[1] == 0x7000000b for h in headers))) or
            (not archived and (not actions or actions[1] != 0x7000000b or actions[8:] != (8, 8)))):
        raise ValueError("Unreviewed CUDA relocation or code-section link")
    notes = driver_notes(list(attributes(payload(sections[".nv.info"]))), attrs, text[7] & 0xffffff,
                         payload(text), payload(actions) if actions else None, archived=archived)
    one = dict(attrs)
    cb_sym, base, count = struct.unpack("<IHH",one[0x0a])
    params = [struct.unpack("<IHHI",value) for key,value in attrs if key == 0x17]
    slots = tuple(base + off for _,_,off,_ in sorted(params,key=lambda p:p[1]))
    registers = text[7] >> 24
    threads = block_dimensions(attrs)
    if (headers[syms[cb_sym][3]] != cb or cb[7] != section or cb[5] != base+count or
            (base,count,slots) != (0x140,16,(0x140,0x148)) or
            sorted(params) != [(0, 0, 0, 0x21f000), (0, 1, 8, 0x21f000)] or
            threads != (32,1,1) or registers != 7 or
            one[0x19] != struct.pack("<H",count) or any(payload(cb))):
        raise ValueError("Unsupported step launch ABI")
    return Step(payload(text),payload(cb),registers,threads,slots,notes)
