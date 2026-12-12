"""Extract this project's pinned sm_61 step, not a loader for arbitrary CUDA binaries."""
from dataclasses import dataclass
import hashlib
import struct

CUBIN_HASH = "74d28ea9eb0ed125f4d51ded2ada7b880df199a4394f72564a06dcb95494d2d5"
TARGETS = tuple((i-15)/8 for i in range(32))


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
class Step:
    text: bytes
    constants: bytes
    registers: int
    threads: tuple
    parameters: tuple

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


def extract(data):
    if len(data) != 2120 or hashlib.sha256(data).hexdigest() != CUBIN_HASH:
        raise ValueError("Only the reviewed sm_61 step cubin is accepted")
    elf = struct.unpack_from("<16sHHIQQQIHHHHHH",data)
    if elf[0][:6] != b"\x7fELF\x02\x01" or elf[1:3] != (2,190) or elf[7]&255 != 61 or elf[11] != 64:
        raise ValueError("Not the expected little-endian CUDA executable")
    headers = list(struct.iter_unpack("<IIQQQQIIQQ",data[elf[6]:elf[6]+64*elf[12]]))
    def payload(h):
        return data[h[4]:h[4]+h[5]]
    names = payload(headers[elf[13]])
    sections = {names[h[0]:names.index(b"\0",h[0])].decode():h for h in headers}
    text, cb = sections[".text.step"], sections[".nv.constant0.step"]
    syms = list(struct.iter_unpack("<IBBHQQ",payload(sections[".symtab"])))
    name, kind, visibility, section, start, size = syms[text[7]&0xffffff]
    strings = payload(sections[".strtab"])
    if (strings[name:strings.index(b"\0",name)] != b"step" or (kind,visibility,start) != (0x12,0x10,0)
            or headers[section] != text or size != text[5] or text[1:3] != (1,6) or text[8] != 32):
        raise ValueError("Expected one complete executable step symbol")
    # The fixed .nv.info stream uses 4-byte items with optional inline payloads.
    def attributes(h):
        stream = payload(h)
        at = 0
        while at < len(stream):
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
    attrs = list(attributes(sections[".nv.info.step"]))
    one = dict(attrs)
    cb_sym, base, count = struct.unpack("<IHH",one[0x0a])
    params = [struct.unpack("<IHHI",value) for key,value in attrs if key == 0x17]
    slots = tuple(base + off for _,_,off,_ in sorted(params,key=lambda p:p[1]))
    registers = text[7] >> 24
    threads = struct.unpack("<III",one[0x10])
    if (headers[syms[cb_sym][3]] != cb or cb[7] != section or cb[5] != base+count or
            (base,count,slots) != (0x140,16,(0x140,0x148)) or
            sorted(p[1] for p in params) != [0,1] or threads != (32,1,1) or registers != 7 or
            one[0x19] != struct.pack("<H",count) or any(payload(cb))):
        raise ValueError("Unsupported step launch ABI")
    return Step(payload(text),payload(cb),registers,threads,slots)
