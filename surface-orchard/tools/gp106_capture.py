"""One-use Surface USB slot or attended two-pass copy. Neither grants firmware approval."""
import os
from pathlib import Path
import stat
from struct import unpack_from
import tempfile
from zlib import crc32

from fusion_state import require

NAME = "SB2ROM.DAT"
HEADER = 512
SIZE = HEADER + 0x90000
ARMED = b"SB2ROM-SLOT-V1".ljust(SIZE, b"\0")
MARKER = b"SB2ROM-READ-V1".ljust(16, b"\0")
STATES = ("no matching device", "ambiguous device", "no RAM cache", "invalid size",
          "unstable copy", "not readable in RAM", "unrecognized layout",
          "Surface metadata only", "other layout")


def decode(data):
    if len(data) != SIZE or data[:16] != MARKER or any(data[28:HEADER]):
        raise ValueError("No completed USB result")
    state, size, crc = unpack_from("<III", data, 16)
    if crc != crc32(data[:24] + bytes(4) + data[28:]):
        raise ValueError("Incomplete or changed USB result")
    if (state >= len(STATES) or bool(size) != (state == 7) or size > SIZE - HEADER or size % 512 or
            any(data[HEADER + size:]) or (size and data[HEADER:HEADER+2] != b"\x55\xaa")):
        raise ValueError("Malformed USB result")
    return STATES[state], data[HEADER:HEADER + size]


def read_slot(root, device):
    handle = os.open(NAME, os.O_RDONLY | os.O_NOFOLLOW | os.O_NONBLOCK, dir_fd=root)
    with os.fdopen(handle, "rb") as stream:
        before = os.fstat(handle)
        require(before.st_dev == device and stat.S_ISREG(before.st_mode) and before.st_nlink == 1
                and before.st_size == SIZE, "Unexpected USB slot file")
        data = stream.read(SIZE + 1)
        after = os.stat(NAME, dir_fd=root, follow_symlinks=False)
        require(len(data) == SIZE and os.path.samestat(before, after) and
                (after.st_size, after.st_mtime_ns) == (SIZE, before.st_mtime_ns), "USB slot changed")
        return data


def create_slot(root, device):
    # Neither a new boot nor a repeated CLI call may overwrite a capture.
    handle = os.open(NAME, os.O_EXCL | os.O_CREAT | os.O_WRONLY | os.O_NOFOLLOW, 0o600, dir_fd=root)
    with os.fdopen(handle, "wb") as out:
        require(os.fstat(handle).st_dev == device and out.write(ARMED) == SIZE, "Incomplete slot")
        out.flush()
        os.fsync(handle)
    require(read_slot(root, device) == ARMED, "Slot did not survive readback")


def private_folder(parent, kind):
    st = parent.lstat()
    require(parent.resolve(strict=True) == parent and stat.S_ISDIR(st.st_mode) and
            st.st_uid == os.getuid() and not st.st_mode & 0o077, "Expected private local directory")
    return Path(tempfile.mkdtemp(prefix=f"gp106-{kind}.", dir=parent))


def save_private(parent, data):
    _, body = decode(data)
    require(body, "No Surface ROM in this result")
    path = private_folder(parent, "cache") / "board.rom"
    with os.fdopen(os.open(path, os.O_CREAT | os.O_EXCL | os.O_NOFOLLOW | os.O_WRONLY, 0o600), "wb") as out:
        require(out.write(body) == len(body), "Short private copy")
        out.flush()
        os.fsync(out.fileno())
    require(path.read_bytes() == body, "Private copy did not verify")
    return path


def check_archive(usb):
    # The ROM slot was introduced with Peer. Verify its archival entry,
    # but never select that profile or execute the optional EFI reader.
    from stage_wireless import PEER, check_peer, lease
    files = lease.inventory(PEER.profile)
    check_peer(PEER.profile, files)
    lease.checked_entry(usb, PEER, files, check_peer)


def verified_slot(usb, device, *, provision=False):
    from stage_gp106_cache import folder
    with folder(usb, device) as root:
        if provision:
            create_slot(root, device)
        data = read_slot(root, device)
        require(read_slot(root, device) == data, "Changed slot on second read")
    return data


def run(usb, *, provision=False, save=False, board=False):
    from stage_wireless import lease

    require(os.getuid() == os.geteuid() != 0 and sum((provision, save, board)) <= 1,
            "Select one operation as the signed-in user")
    original = lease.base.volume_identity(usb, internal=False)
    require(original[1], "No Kingston volume identity")
    active = None
    if board:
        from gp106_board_copy import attended, check_live
        from independent_devices import DESKTOP
        initial = check_live()
        if initial[1] in DESKTOP:
            active = initial[1]
    check_archive(usb)
    if provision or board:
        from check_defaults import check_usb
        lease.platform()
        mounts = lease.old.detected_paths()
        require(mounts[0] == usb, "Unexpected recovery disk")
        pair = lease.base.mounted_identity(mounts)
        recovery = lease.verify_inputs(*mounts)[1]
        check_usb(usb, recommend=False, live=active)
        require(lease.base.mounted_identity(mounts) == pair and pair[0] == original, "Media changed")
    data = verified_slot(usb, original[0], provision=provision)
    if provision or board:
        require(lease.base.mounted_identity(mounts) == pair and lease.verify_inputs(*mounts)[1] == recovery
                and (not provision or data == ARMED), "Recovery or slot changed")
        check_usb(usb, recommend=False, live=active)
    require(lease.base.volume_identity(usb, internal=False) == original, "Drive changed during readback")
    if board:
        if data != ARMED and len(decode(data)[1]) == SIZE - HEADER:
            print("Complete USB image already present. Use --save. No live board request.")
            return 77
        return attended(lease.base.ROOT, mounts, pair, initial)
    if data == ARMED:
        print("Blank USB slot verified. No GPU result yet.")
        return 0 if provision or not save else 77
    state, body = decode(data)
    print(f"USB cache: {state}. {len(body)} bytes. No firmware approval or execution.")
    if not body:
        return 77
    if save:
        path = save_private(lease.base.ROOT / "private", data)
        print("Verified private copy:", path.relative_to(lease.base.ROOT))
        print("The original is still on the USB. Keep both copies private.")
    return 0


def check_guest(image: Path, label, expected=None):
    from pyfatfs.PyFatFS import PyFatFS

    with PyFatFS(str(image), read_only=True) as disk:
        content = disk.readbytes(NAME)
    if label == "absent":
        if content != ARMED:
            raise ValueError("Slot changed with no reader")
        return
    state, body = decode(content)
    if (state != STATES[{"empty": 0, "short": 6, "fixture": 7}[label]] or body != (expected or b"")):
        raise ValueError("Unexpected virtual USB result: " + label)
    print(f"Virtual USB {label}: {state}, {len(body)} bytes checked.", flush=True)
