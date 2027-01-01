from contextlib import nullcontext, redirect_stderr, redirect_stdout
from io import StringIO
from pathlib import Path
import struct
import sys
import tempfile
import unittest
from unittest.mock import Mock, patch

GPU = Path(__file__).resolve().parents[1] / "gpu"
sys.path.insert(0, str(GPU.parent / "tools"))
sys.path.insert(0, str(GPU))
import cuda_pascal as cuda
from graphics_health import RecoveryFault
from build_pascal_kernel import compiler_observation, controls
from pascal_step_image import attributes, block_dimensions, compare_archive, driver_notes, extract, section_table


class PascalKernelTests(unittest.TestCase):
    def test_cuda_launch_serializes_and_waits_for_display_after_cleanup(self):
        import trial_fusion
        watch = Mock()
        with (tempfile.TemporaryDirectory() as tmp, patch.object(trial_fusion, "HELPERS", Path(tmp)),
              patch.object(sys, "platform", "darwin"), patch.object(cuda, "LIBRARIES", (Path(__file__),)),
              patch.object(cuda, "cuda_target", return_value="target"),
              patch.object(cuda.subprocess, "check_output", side_effect=[b"24G720", "boot"] * 2),
              patch("graphics_health.trial_check") as check,
              patch("graphics_health.live_watch", return_value=nullcontext(watch)),
              patch.object(cuda.C, "CDLL") as load, patch.object(cuda, "train") as train,
              redirect_stdout(StringIO()) as output, redirect_stderr(StringIO()) as errors):
            (Path(tmp) / "request-trial").touch()
            with trial_fusion.device_lock():
                self.assertEqual(cuda.main([]), 1)
            check.assert_not_called()
            load.assert_not_called()

            def late_fault():
                train.assert_called_once()
                with self.assertRaisesRegex(ValueError, "still running"), trial_fusion.device_lock():
                    self.fail("released the lock before settling")
                raise RecoveryFault("late reset")

            watch.settle_gtx.side_effect = late_fault
            self.assertEqual(cuda.main([]), 1)
            self.assertIn("late reset", errors.getvalue())
            self.assertNotIn("PASS", output.getvalue())

    def test_preflight_checks_x86_exports_without_loading(self):
        path = GPU / "unused.dylib"
        cached = ("lifetime", (3, 4), {"pci.bus_id": "00000000:02:00.0"})
        listing = "\n".join("_" + name for name in cuda.CUDA_API if name != "cuMemFree_v2")
        with patch.object(cuda.C, "CDLL", side_effect=AssertionError), \
                patch.object(cuda.subprocess, "check_output", return_value=listing) as nm:
            self.assertEqual(cuda.missing_exports(path), ["cuMemFree_v2"])
            self.assertEqual(nm.call_args.args[0][2:4], ["-arch", "x86_64"])
            nm.return_value += "\n_cuMemFree_v2\n"
            self.assertEqual(cuda.missing_exports(path), [])
        changed = ("new",) + cached[1:]
        with self.assertRaises(RuntimeError):
            cuda.cuda_target(Mock(side_effect=[cached, changed]))

    def test_no_init_with_incomplete_driver_or_changed_base(self):
        cached = ("lifetime", (3, 4), {"pci.bus_id": "00000000:02:00.0"})
        snapshot = Mock(return_value=cached)
        target = cuda.cuda_target(snapshot)
        broken = Mock(spec=list(cuda.CUDA_API.keys() - {"cuMemFree_v2"}))
        with self.assertRaises(AttributeError):
            cuda.train(broken, target, *cuda.training_image(None), snapshot)
        broken.cuInit.assert_not_called()
        snapshot.return_value = ("replugged",) + cached[1:]
        complete = Mock(spec=list(cuda.CUDA_API))
        with self.assertRaisesRegex(RuntimeError, "changed"):
            cuda.train(complete, target, *cuda.training_image(None), snapshot)
        complete.cuInit.assert_not_called()

    def test_preflight_reports_software_even_without_endpoint(self):
        snapshot = Mock(return_value=None)
        with patch.object(cuda.C, "CDLL", side_effect=AssertionError), \
                patch.object(cuda, "missing_exports", return_value=["cuInit"]) as exports:
            with self.assertRaisesRegex(RuntimeError, "no stable Microsoft GP106.*no macOS CUDA driver"):
                cuda.preflight(snapshot, "sm_61 cubin", None)
            exports.assert_not_called()
            snapshot.assert_called_once_with(exclude_trials=False)
            path = GPU / "unused.dylib"
            with self.assertRaisesRegex(RuntimeError, "no stable Microsoft GP106.*missing x86_64 exports: cuInit"):
                cuda.preflight(snapshot, "sm_61 cubin", path)
            exports.assert_called_once_with(path)

    def test_wrong_device_or_changed_context_stops_before_module_load(self):
        cached = ("lifetime", (3, 4), {"pci.bus_id": "00000000:02:00.0"})
        snapshot = Mock(return_value=cached)
        target = cuda.cuda_target(snapshot)
        lib = Mock(spec=list(cuda.CUDA_API))
        lib.cuDeviceGetByPCIBusId.side_effect = lambda p, _: setattr(p._obj, "value", 3)
        def capability(a, b, device):
            a._obj.value, b._obj.value = 6, 1
        lib.cuDeviceComputeCapability.side_effect = capability
        with self.assertRaisesRegex(RuntimeError, "PCI function"):
            cuda.train(lib, target, *cuda.training_image(None), snapshot)
        lib.cuCtxCreate_v2.assert_not_called()
        lib.cuDeviceGetPCIBusId.side_effect = lambda p, *_: setattr(p, "value", target[2])
        with self.assertRaisesRegex(RuntimeError, "context device"):
            cuda.train(lib, target, *cuda.training_image(None), snapshot)
        lib.cuCtxDestroy_v2.assert_called_once()
        lib.cuModuleLoadData.assert_not_called()

    def test_display_fault_after_launch_does_not_skip_sync_or_cleanup(self):
        snapshot = Mock(return_value=("lifetime", (3, 4), {"pci.bus_id": "00000000:02:00.0"}))
        target = cuda.cuda_target(snapshot)
        lib = Mock(spec=list(cuda.CUDA_API))
        lib.cuDeviceGetByPCIBusId.side_effect = lambda p, _: setattr(p._obj, "value", 3)
        lib.cuDeviceGetPCIBusId.side_effect = lambda p, *_: setattr(p, "value", target[2])
        lib.cuCtxGetDevice.side_effect = lambda p: setattr(p._obj, "value", 3)

        def capability(a, b, device):
            a._obj.value, b._obj.value = 6, 1

        def permit():
            if lib.cuLaunchKernel.called:
                raise RecoveryFault("display restart")

        lib.cuDeviceComputeCapability.side_effect = capability
        with self.assertRaisesRegex(RecoveryFault, "display restart"):
            cuda.train(lib, target, *cuda.training_image(None), snapshot, permit=permit)
        lib.cuLaunchKernel.assert_called_once()
        lib.cuCtxSynchronize.assert_called_once()
        lib.cuMemcpyDtoH_v2.assert_not_called()
        self.assertEqual(lib.cuMemFree_v2.call_count, 2)
        lib.cuModuleUnload.assert_called_once()
        lib.cuCtxDestroy_v2.assert_called_once()

    def test_compile_controls_do_not_change_loader_inputs(self):
        original = cuda.PTX
        variants = list(controls())
        self.assertEqual(len({(level, source) for _,level,source in variants}), 8)
        self.assertEqual({level for _,level,source in variants if source==original}, {0,1,2})
        self.assertEqual(original, cuda.training_image(None)[0])
        data = (GPU/"step.sm61.cubin").read_bytes()
        step = extract(data)
        metadata = "SHT_CUDA_RELOCINFO " + " ".join(
            "EIATTR_"+name+"_WAR" for name in step.driver.workarounds)
        self.assertEqual(compiler_observation(data, metadata), (
            step.text, 7, 336, (32,1,1), step.driver.workarounds, step.driver.relocation_actions))
        with self.assertRaisesRegex(ValueError, "disagrees"):
            compiler_observation(data, "")
        _, sections, _ = section_table(data)
        changed = bytearray(data)
        changed[sections[".text.step"][4]] ^= 1
        self.assertNotEqual(compiler_observation(bytes(changed), metadata)[0], step.text)
        with self.assertRaisesRegex(ValueError, "reviewed"):
            extract(bytes(changed))

    def test_block_size_is_independent_of_code(self):
        data = (GPU/"step.sm61.cubin").read_bytes()
        _, sections, payload = section_table(data)
        record = struct.pack("<BBHIII", 4, 0x10, 12, 32, 1, 1)
        header = sections[".nv.info.step"]
        offset = header[4] + payload(header).index(record)
        changed = bytearray(data)
        struct.pack_into("<I", changed, offset+4, 16)
        info = "SHT_CUDA_RELOCINFO"
        self.assertEqual(compiler_observation(data, info)[0], compiler_observation(changed, info)[0])
        self.assertEqual(compiler_observation(changed, info)[3], (16,1,1))
        with self.assertRaisesRegex(ValueError, "reviewed"):
            extract(changed)
        for bad in (b"", record+record, record[:3], record[:-1], struct.pack("<BBH",4,0x10,0)):
            with self.assertRaises(ValueError):
                block_dimensions(attributes(bad))

    def test_compare_needs_a_consistent_section_table(self):
        data = (GPU/"step.sm61.cubin").read_bytes()
        start = struct.unpack_from("<Q", data, 40)[0]
        # Oversized table, bad names index, missing name data and duplicate name.
        for offset, fmt, value in ((40, "<Q", len(data)), (60, "<H", 65), (62, "<H", 0),
                                    (start+64+24, "<Q", len(data)), (start+2*64, "<I", 0)):
            changed = bytearray(data)
            struct.pack_into(fmt, changed, offset, value)
            with self.subTest(offset=offset), self.assertRaises(ValueError):
                section_table(bytes(changed))

    def test_comparison_does_not_admit_another_cubin_to_the_loader(self):
        data = (GPU/"step.sm61.cubin").read_bytes()
        with self.assertRaisesRegex(ValueError, "10.2.89"):
            compare_archive(data, data)
        with self.assertRaisesRegex(ValueError, "reviewed"):
            compare_archive(bytes(1736), data[:-1])
        wrong = bytearray(data)
        struct.pack_into("<I", wrong, 20, 102)
        for parser in (extract, section_table):
            with self.assertRaises(ValueError):
                parser(bytes(wrong))
        with self.assertRaisesRegex(ValueError, "immutable"):
            extract(bytearray(data))

    def test_archive_has_no_api_attribute_or_action_section(self):
        data = (GPU/"step.sm61.cubin").read_bytes()
        _, sections, payload = section_table(data)
        text = payload(sections[".text.step"])
        # The 10.2 format uses a MAX_STACK_SIZE and no API attribute.
        # Only test the attribute reader here, not an alternative file.
        attrs = list(attributes(payload(sections[".nv.info.step"])))[1:]
        global_attrs = [(k,struct.pack("<II",3,v)) for k,v in
                        ((0x2f,7),(0x23,0),(0x12,0),(0x11,0))]
        notes = driver_notes(global_attrs, attrs, 3, text, None, archived=True)
        self.assertIsNone(notes.api)
        self.assertFalse(notes.relocation_actions)
        self.assertEqual(notes.workarounds, extract(data).driver.workarounds)
        for records, entry, actions in (
                (global_attrs, attrs, b""),
                (global_attrs, attrs, payload(sections[".nv.rel.action"])),
                (global_attrs, attrs[1:], None),
                (global_attrs, [(0x37,struct.pack("<I",102))]+attrs, None),
                (global_attrs[:-1], attrs, None),
                (global_attrs[::-1], attrs, None)):
            with self.assertRaises(ValueError):
                driver_notes(records, entry, 3, text, actions, archived=True)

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
