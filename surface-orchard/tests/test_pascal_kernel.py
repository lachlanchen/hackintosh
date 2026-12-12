from pathlib import Path
import struct
import sys
import tempfile
import unittest
from unittest.mock import patch

GPU = Path(__file__).resolve().parents[1] / "gpu"
sys.path.insert(0, str(GPU))
import cuda_pascal as cuda
from pascal_step_image import extract


class PascalKernelTests(unittest.TestCase):
    def test_native_step_upload_uses_compiled_abi_not_the_elf_header(self):
        from hashlib import sha256
        blob = (GPU/"step.sm61.cubin").read_bytes()
        step = extract(blob)
        self.assertEqual(sha256(step.text).hexdigest(),"66ff4ee564ca04efef87bc16f5596da316beb05aa68d93b53689c9447f54defb")
        self.assertEqual((step.constants,step.registers,step.threads,step.parameters),
                         (bytes(336),7,(32,1,1),(320,328)))
        self.assertEqual((step.driver.api,step.driver.exit_offset),(124,144))
        self.assertEqual(step.driver.workarounds, ("SW2393858", "SW1850030"))
        self.assertEqual(len(step.driver.relocation_actions),16)
        with self.assertRaises(ValueError):
            extract(blob[:1120]+bytes(192)+blob[1312:])

    def test_metadata_checks_are_independent_of_file_digest(self):
        from hashlib import sha256
        blob = (GPU/"step.sm61.cubin").read_bytes()
        # Simulate a future rebuild under review. No mutated image is persisted or loaded.
        for at in (572, 576, 612, 620, 625, 629, 660, 676, 680, 688, 744, 759, 1120+144):
            changed = blob[:at] + bytes([blob[at] ^ 1]) + blob[at+1:]
            with self.subTest(offset=at), patch("pascal_step_image.CUBIN_HASH", sha256(changed).hexdigest()):
                with self.assertRaises(ValueError):
                    extract(changed)

    def test_reviewed_binary_and_ptx_are_separate_paths(self):
        ptx, label = cuda.training_image(None)
        self.assertEqual(label, "PTX")
        self.assertIn(b".reqntid 32, 1, 1", ptx)
        binary, label = cuda.training_image(GPU / "step.sm61.cubin")
        self.assertEqual(label, "sm_61 cubin")
        self.assertEqual(binary[:6], b"\x7fELF\x02\x01")
        self.assertEqual(struct.unpack_from("<HH", binary, 16), (2, 190))  # ET_EXEC, EM_CUDA
        self.assertEqual(struct.unpack_from("<I", binary, 48)[0] & 0xff, 61)

    def test_modified_inputs_are_rejected(self):
        path = GPU / "step.sm61.cubin"
        original = path.read_bytes()
        with tempfile.TemporaryDirectory() as tmp:
            damaged = Path(tmp) / "candidate"
            for data in (original[:-1], original + b"x", original[:-1] + bytes([original[-1] ^ 1])):
                damaged.write_bytes(data)
                with self.assertRaises(ValueError):
                    cuda.training_image(damaged)
        with patch.object(cuda, "PTX", cuda.PTX + b"\n"):
            for candidate in (None, path):
                with self.subTest(candidate=candidate), self.assertRaises(ValueError):
                    cuda.training_image(candidate)
