"""Decode the independent GP106 sizing report. It never authorizes firmware."""

FIELDS = ("OrchardBoardFootprint", "OrchardBankProduct", "OrchardPmuGeometry", "OrchardInfoDevice")
FINGERPRINT = "OrchardBoardFingerprint"
PRE = 1 << 25
TAILS = ("tables", "scripts", "init data", "PRE_OS data", "init code", "PRE_OS code")
FAULTS = ("init base", "PRE_OS base", "init split", "PRE_OS split", "init entry", "PRE_OS entry",
          "init instructions", "PRE_OS instructions", "init data", "PRE_OS data",
          "table or script bounds", "destination alignment", "rounded overlap")
PRE_ONLY = (3<<6)|(3<<10)|sum(1<<n for n in (13,15,17,19,21))


def fingerprint(entry):
    value = entry.get(FINGERPRINT)
    if type(value) is not bytes or len(value)!=32 or len(set(value))<2:
        raise ValueError("Missing or malformed local board comparison")
    return value


def compare(row, endpoint, reference):
    from hmac import compare_digest
    from fusion_state import GPU
    if row.get("gpu")!="released" or type(endpoint) is not dict or type(reference) is not bytes:
        raise ValueError("Expected a completed One board read")
    validate(row,row.get("footprint"))
    nodes=[n for n in endpoint.get("IORegistryEntryChildren",())
           if n.get("IOObjectClass")=="OrchardGP106Qualification"]
    if (len(nodes)!=1 or nodes[0].get("CFBundleIdentifier")!=GPU or
            tuple(nodes[0].get(k) for k in FIELDS)!=tuple(row["footprint"])):
        raise ValueError("Missing or different board result")
    if not compare_digest(fingerprint(nodes[0]),reference):
        raise ValueError("Full board and reference differ")


def validate(row, values):
    if (row.get("one") is not True or row.get("dock") is not True or
            row.get("board")!="unrecognized-and-released" or
            row.get("layout_refusal")!="extension-version-match" or
            row.get("extension_kind")!=0x9c or row.get("extension_review")!=0x1b90 or
            type(values) not in (tuple,list) or len(values)!=4):
        raise ValueError("Unexpected GP106 footprint")
    flags, product, geometry, info = values
    if type(info) is not int or not (info==0 or 0x10000<=info<0x20000):
        raise ValueError("Malformed BIT information record")
    if (type(flags) is not int or flags>>26!=4 or (not flags&PRE and flags&PRE_ONLY)
            or type(product) is not int or not 0<product<0xffff or product==0x1c20):
        raise ValueError("Incorrect footprint or extension product")
    if "trailer" in row:
        trailer = row["trailer"]
        if (type(trailer) not in (tuple,list) or len(trailer)!=3 or
                not all(type(n) is int for n in trailer) or geometry is not None
                or flags&0x01ffff00 or bool(flags&PRE)!=bool(trailer[1])):
            raise ValueError("Placement failure cannot be a size comparison")
    elif (type(geometry) is not int or not (geometry in (0x10000000,0x20000000) or
          (geometry>>28==5 and not geometry&0x0e00fe00 and (geometry>>16)&511 and geometry&511))):
        raise ValueError("No independent PMU reading")
    return tuple(values)


def describe(row):
    flags, product, geometry, info = validate(row, row["footprint"])
    parts = [f"E0 PCI product {product:04x}"]
    if info:
        device = info & 0xffff
        match = "primary" if device==0x1c20 else "E0" if device==product else "neither"
        parts.append(f"BIT i product {device:04x} ({match})")
    else:
        parts.append("BIT i product unavailable")
    for n,name in enumerate(TAILS):
        tail = (flags>>(2*n))&3
        if tail:
            parts.append(f"{name} tail {tail} B")
    for n,name in enumerate(FAULTS,12):
        if flags&(1<<n):
            parts.append(name+" rejected")
    if geometry is not None:
        if geometry>>28==5:
            parts.append(f"PMU {(geometry>>16)&511}/{geometry&511} IMEM/DMEM blocks, no comparison")
        else:
            parts.append("PMU reset" if geometry>>28==1 else "PMU occupied")
    return "; ".join(parts)+"."
