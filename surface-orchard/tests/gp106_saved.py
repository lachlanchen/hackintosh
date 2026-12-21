"""Verify the small host reader using only the cold-service build's generated fixture."""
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


if __name__ == "__main__":
    check(sys.stdin.buffer.read(BOARD_BYTES + 1))
