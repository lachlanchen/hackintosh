"""Verify the small host reader using only the cold-service build's generated fixture."""
from hashlib import sha256
from pathlib import Path
import struct
import subprocess
import sys
import tempfile

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
from check_gp106_vbios import BOARD_BYTES, window_reader


def check(fixture):
    if len(fixture) != BOARD_BYTES:
        raise ValueError("Missing generated window")
    with tempfile.TemporaryDirectory() as tmp:
        exe = window_reader(Path(tmp))
        def expect(body, code, note=b""):
            p = subprocess.run([exe], input=body, stdout=subprocess.PIPE, timeout=20)
            if p.returncode != code or note not in p.stdout:
                raise ValueError("Unexpected window report")

        expect(fixture[:-1], 77)
        expect(fixture + b"!", 77)
        for mirror in (False, True):
            def window(size, dirty=False, version=False):
                b = bytearray(fixture)
                struct.pack_into("<I", b, 2304 + 44, size)
                start = 2304 + 48 + 512 + 4 * (17 + 17 % 7)
                b[start+size:start+128] = bytes(128-size)
                if dirty:
                    b[start+127] = 1
                if version:
                    b[404] ^= 1
                b[4095] = (b[4095]-sum(b[:4096])) & 255
                if mirror:
                    b[0x80000:] = b[:0x10000]
                return b

            expect(window(128), 0, b"exact first 64 KiB" if mirror else b"no 512 KiB repeat")
            expect(window(128, version=True), 77, b"Version records conflict")
            for length in range(125, 128):
                expect(window(length), 0, b"63/89")
                expect(window(length, dirty=True), 77, b"PRE_OS data word")
        torn = window(128)
        torn[-1] ^= 1
        expect(torn, 77, b"No full matching")
    print("Saved board reader: 8 structural matches, 11 refusals. Generated data only.")


def nested(fixture):
    from compare_board import captured_surface
    if len(fixture) != BOARD_BYTES or fixture[:65536] != fixture[0x80000:]:
        raise ValueError("Missing generated nested fixture")
    with tempfile.TemporaryDirectory() as tmp:
        a, b = Path(tmp)/"capture", Path(tmp)/"reference"
        a.write_bytes(fixture)
        a.chmod(0o600)
        for bank in (True, False):
            data = fixture[:0x80000] if bank else fixture
            b.write_bytes(data)
            pin = sha256(data).hexdigest()
            report = captured_surface(a, b, pin, 2, bank=bank, nested=True)
            if "Nested Surface" not in report or pin in report:
                raise ValueError("Missing nested capture match")

        def refuse(use_nested):
            try:
                captured_surface(a, b, sha256(b.read_bytes()).hexdigest(), 2, nested=use_nested)
            except subprocess.CalledProcessError as error:
                if error.returncode == 77:
                    return
                raise
            raise ValueError("Wrong chain or conflicting version accepted")

        refuse(False)  # Never reinterpret this as the EFI-first layout.
        changed = bytearray(fixture)
        changed[400] ^= 1
        last = 121*512 - 1
        changed[last] = (changed[last] - sum(changed[:last+1])) & 255
        changed[0x80000:] = changed[:65536]
        a.write_bytes(changed)
        b.write_bytes(changed)
        refuse(True)
    print("Nested board reader: generated bank and aperture passed, wrong chain and changed B version refused.")


if __name__ == "__main__":
    if sys.argv[1:] == ["--nested"]:
        nested(sys.stdin.buffer.read(BOARD_BYTES + 1))
    elif len(sys.argv) == 1:
        check(sys.stdin.buffer.read(BOARD_BYTES + 1))
    else:
        raise SystemExit("Expected no arguments or --nested")
