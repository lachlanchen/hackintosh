from hashlib import sha256
import os
import struct
import subprocess
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
from check_gp106_vbios import BOARD_BYTES, check, compare_saved, read_saved, review_window
import board_footprint as footprint
import compare_board as local
from fusion_state import GPU


class SavedRomTests(unittest.TestCase):
    def test_window_review_private_and_unchanged(self):
        with (tempfile.TemporaryDirectory() as tmp, patch("check_gp106_vbios.window_reader") as reader,
              patch("check_gp106_vbios.subprocess.run") as run):
            path = Path(tmp) / "board.rom"
            bad = path.with_name("other")
            data = bytes(BOARD_BYTES)
            for size in (0, BOARD_BYTES-1, BOARD_BYTES+1):
                path.write_bytes(bytes(size))
                path.chmod(0o600)
                self.assertRaises(ValueError, review_window, path)
            path.write_bytes(data)
            path.chmod(0o644)
            self.assertRaises(ValueError, review_window, path)
            path.chmod(0o600)
            bad.symlink_to(path)
            self.assertRaises(ValueError, review_window, bad)
            bad.unlink()
            os.link(path, bad)
            self.assertRaises(ValueError, review_window, path)
            bad.unlink()
            reader.assert_not_called()
            run.assert_not_called()
            reader.return_value = Path("reader")
            for rc in (0, 77):
                run.return_value.returncode = rc
                self.assertEqual(review_window(path), rc)
                run.assert_called_with([reader.return_value], input=data, timeout=20)
            def change(*args, **kwargs):
                path.rename(bad)
                path.write_bytes(data)
                path.chmod(0o600)
                return subprocess.CompletedProcess(args, 0)
            run.side_effect = change
            self.assertRaises(ValueError, review_window, path)
            bad.unlink()
            reader.side_effect = change
            run.reset_mock()
            self.assertRaises(ValueError, review_window, path)
            run.assert_not_called()

    def test_saved_reader_links_only_image_parsers(self):
        with tempfile.TemporaryDirectory() as tmp, patch("check_gp106_vbios.subprocess.run") as run:
            from check_gp106_vbios import window_reader
            window_reader(Path(tmp))
            survey, host = [c.args[0] for c in run.call_args_list]
            self.assertIn("-DORCHARD_EFI_CACHE_SURVEY", survey)
            self.assertNotIn("-DORCHARD_EFI_CACHE_SURVEY", host)
            for cmd in (survey, host):
                self.assertIn("-DORCHARD_HOST_PREOS", cmd)
                self.assertIn("-fsanitize=address,undefined", cmd)
            self.assertEqual({p.name for p in survey + host if isinstance(p, Path) and p.suffix == ".cpp"},
                             {"gp106_saved_window.cpp", "Vbios.cpp"})

    def test_shadow_never_reads_as_reference_or_power_input(self):
        with patch("check_gp106_vbios.read_saved") as read, patch("check_gp106_vbios.subprocess.run") as run:
            for mixed in (dict(nvgpu=Path("ref")),dict(proof=True),dict(sequence=True),dict(port=True),
                          dict(dmem_words=True),dict(nvdriver=Path("other")),dict(reference_sha256="a"*64),
                          dict(reference_rom=Path("ref"))):
                self.assertRaises(ValueError,check,None,Path("private"),shadow=True,**mixed)
            read.assert_not_called()
            run.assert_not_called()
            read.return_value=bytes(512)
            run.return_value.returncode=77
            self.assertEqual(check(None,Path("private"),shadow=True),77)
            self.assertEqual(run.call_args.args[0][1:],["--saved-shadow"])
            self.assertEqual(run.call_args.kwargs["input"],read.return_value)
            self.assertIn("-DORCHARD_EFI_CACHE_SURVEY",run.call_args_list[0].args[0])
            self.assertNotIn("-DORCHARD_EFI_CACHE_SURVEY",run.call_args_list[1].args[0])
            self.assertTrue(all("-DORCHARD_EFI_PACKING" in c.args[0] for c in run.call_args_list[:2]))

    def test_window_only_accepts_complete_diagnostic_image(self):
        with patch("check_gp106_vbios.read_saved") as read, patch("check_gp106_vbios.subprocess.run") as run:
            path = Path("private")
            self.assertRaises(ValueError, check, None, path, board_window=True)
            self.assertRaises(ValueError, check, None, None, shadow=True, board_window=True)
            read.assert_not_called()
            for size in (0x80000, BOARD_BYTES-1, BOARD_BYTES+1):
                read.return_value = bytes(size)
                self.assertRaises(ValueError, check, None, path, shadow=True, board_window=True)
            run.assert_not_called()
            read.return_value = bytes(BOARD_BYTES)
            run.return_value.returncode = 77
            self.assertEqual(check(None, path, shadow=True, board_window=True), 77)
            self.assertEqual(run.call_args.args[0][1:], ["--saved-window"])
            self.assertEqual(run.call_args.kwargs["input"], read.return_value)

    def test_surface_mode_is_separate_from_ordinary_layout_and_live_reader(self):
        data=bytes(BOARD_BYTES)
        pin=sha256(data).hexdigest()
        with tempfile.TemporaryDirectory() as tmp, patch.object(local,"login_snapshot") as live, \
                patch.object(local.subprocess,"run") as run:
            reference=Path(tmp)/"board"
            reference.write_bytes(data)
            for product,count in ((0x1c20,1),(0x1c01,1),(0x1c00,0),(0x1c00,6)):
                self.assertRaises(ValueError,local.offline_layout,reference,pin,product,count,surface=True)
            self.assertRaises(ValueError,local.offline_layout,reference,"0"*64,0x1c00,2,surface=True)
            run.assert_not_called()
            run.return_value.stdout=struct.pack("<IIII",63,89,1,73)
            text=local.offline_layout(reference,pin,0x1c00,2,surface=True)
            build,check=run.call_args_list
            self.assertIn("-DORCHARD_SURFACE_REPORT",build.args[0])
            self.assertNotIn(pin,str(build.args))
            self.assertEqual(check.kwargs["input"],struct.pack("<IHH32s",len(data),0x1c00,2,bytes.fromhex(pin))+data)
            self.assertIn("strict layout rejected",text)
            self.assertIn("63 IMEM and 89 DMEM",text)
            self.assertIn("table tail, source pointers, data transfer.", text)
            run.return_value.stdout=struct.pack("<IIII",63,89,1,256)
            text=local.offline_layout(reference,pin,0x1c00,2,surface=True)
            self.assertIn("DEVINIT packing concerns: gap before tables.",text)
            run.return_value.stdout=struct.pack("<IIII",63,89,1,512)
            text=local.offline_layout(reference,pin,0x1c00,2,surface=True)
            self.assertIn("Program packing concerns: PRE_OS data word.",text)
            run.return_value.stdout=struct.pack("<IIII",63,89,0,512)
            self.assertRaises(ValueError,local.offline_layout,reference,pin,0x1c00,2,surface=True)
            run.return_value.stdout=struct.pack("<IIII",63,89,1,1024)
            self.assertRaises(ValueError,local.offline_layout,reference,pin,0x1c00,2,surface=True)
            run.side_effect=subprocess.CalledProcessError(77,"check-bank")
            self.assertRaises(subprocess.CalledProcessError,local.offline_layout,reference,pin,0x1c00,2,surface=True)
            live.assert_not_called()

    def test_offline_layout_has_no_live_or_transfer_path(self):
        data=bytes(BOARD_BYTES)
        pin=sha256(data).hexdigest()
        with tempfile.TemporaryDirectory() as tmp, patch.object(local,"login_snapshot") as live, \
                patch.object(local.subprocess,"run") as run:
            reference=Path(tmp)/"board"
            reference.write_bytes(data)
            for product,count in ((0,1),(0xffff,2),(0x1c20,3),(0x1c01,0),(0x1c01,6),(True,1)):
                self.assertRaises(ValueError,local.offline_layout,reference,pin,product,count)
            self.assertRaises(ValueError,local.offline_layout,reference,"e"*64,0x1c01,1)
            run.assert_not_called()
            run.return_value.stdout=struct.pack("<III",12,15,1)
            text=local.offline_layout(reference,pin,0x1c01,2)
            build,check=run.call_args_list
            sources={Path(p).name for p in build.args[0] if str(p).endswith(".cpp")}
            self.assertNotIn("-DORCHARD_SURFACE_REPORT",build.args[0])
            self.assertEqual(sources,{"gp106_review_bank.cpp","Vbios.cpp"})
            self.assertNotIn(pin,str(build.args))
            self.assertEqual(check.kwargs["input"],struct.pack("<IHH32s",len(data),0x1c01,2,
                                                               bytes.fromhex(pin))+data)
            self.assertNotIn(pin,text)
            self.assertIn("12 IMEM and 15 DMEM",text)
            for bad in ((0,1,1),(1,257,0),(1,10,2)):
                run.return_value.stdout=struct.pack("<III",*bad)
                self.assertRaises(ValueError,local.offline_layout,reference,pin,0x1c01,2)
            run.side_effect=subprocess.CalledProcessError(77,"check-bank")
            self.assertRaises(subprocess.CalledProcessError,local.offline_layout,reference,pin,0x1c01,2)
            live.assert_not_called()

    def test_cold_comparison_uses_full_private_window_and_external_reference(self):
        bank = bytearray(0x80000)
        bank[:2] = b"\x55\xaa"
        bank[0x18] = 0x40
        bank[0x40:0x48] = b"PCIR\xde\x10\x20\x1c"
        bank[0x4f] = 3
        bank[65535] = 12
        window = bank + bank[:65536]
        with tempfile.TemporaryDirectory() as tmp, patch.object(local, "login_snapshot") as live, \
                patch.object(local.subprocess, "run") as run:
            a, b = Path(tmp)/"capture", Path(tmp)/"reference"
            for mirror, data in ((True, bank), (False, window)):
                pin = sha256(data).hexdigest()
                b.write_bytes(data)
                a.write_bytes(window)
                a.chmod(0o600)
                result = local.captured_surface(a, b, pin, 2, bank=mirror)
                self.assertNotIn(pin, result)
                build, check = run.call_args_list
                self.assertEqual({Path(x).name for x in build.args[0] if str(x).endswith(".cpp")},
                                 {"gp106_review_bank.cpp", "Vbios.cpp", "BankCatalog.cpp"})
                self.assertIn("-DORCHARD_COLD_SURFACE", build.args[0])
                self.assertNotIn("-DORCHARD_BANK_REPLAY", build.args[0])
                self.assertEqual(check.kwargs["input"], struct.pack("<IHH32s", len(data), 0x1c00,
                                                                   2, bytes.fromhex(pin)) + window)
                run.reset_mock()
                report = local.captured_surface(a, b, pin, 2, bank=mirror, nested=True)
                self.assertIn("Nested Surface", report)
                self.assertNotIn(pin, report)
                build, check = run.call_args_list
                self.assertIn("-include", build.args[0])
                self.assertEqual(Path(build.args[0][build.args[0].index("-include")+1]).name, "NestedProfile.hpp")
                self.assertNotIn("-DORCHARD_COLD_SURFACE", build.args[0])
                self.assertEqual({Path(x).name for x in build.args[0] if str(x).endswith(".cpp")},
                                 {"gp106_review_bank.cpp", "Vbios.cpp", "BankCatalog.cpp"})
                self.assertEqual(check.kwargs["input"], struct.pack("<IHH32s", len(data), 0x1c00,
                                                                   2, bytes.fromhex(pin)) + window)
                run.reset_mock()
                for count in (True, 1, 2.0, 3, 5):
                    self.assertRaises(ValueError, local.captured_surface, a, b, pin, count,
                                      bank=mirror, nested=True)
                self.assertRaises(ValueError, local.captured_surface, a, a, pin, 2, bank=mirror, nested=True)
                self.assertRaises(ValueError, local.captured_surface, a, b, pin, 2, bank=mirror, nested="yes")
                for pos in (0, 65535, len(bank)-1, len(bank), len(window)-1):
                    bad = window.copy()
                    bad[pos] ^= 1
                    a.write_bytes(bad)
                    self.assertRaises(ValueError, local.captured_surface, a, b, pin, 2, bank=mirror)
                    self.assertRaises(ValueError, local.captured_surface, a, b, pin, 2, bank=mirror, nested=True)
                a.write_bytes(window)
                for count in (0, True, 6):
                    self.assertRaises(ValueError, local.captured_surface, a, b, pin, count, bank=mirror)
                self.assertRaises(ValueError, local.captured_surface, a, b, "0"*64, 2, bank=mirror)
                self.assertRaises(ValueError, local.captured_surface, a, a, pin, 2, bank=mirror)
                a.chmod(0o644)
                self.assertRaises(ValueError, local.captured_surface, a, b, pin, 2, bank=mirror)
                a.chmod(0o600)
                alias = Path(tmp)/"alias"
                alias.symlink_to(a)
                self.assertRaises(ValueError, local.captured_surface, alias, b, pin, 2, bank=mirror)
                alias.unlink()
                os.link(a, alias)
                self.assertRaises(ValueError, local.captured_surface, a, b, pin, 2, bank=mirror)
                alias.unlink()
                a.write_bytes(window[:-1])
                self.assertRaises(ValueError, local.captured_surface, a, b, pin, 2, bank=mirror)
                run.assert_not_called()
            live.assert_not_called()

    def test_bank_interpretation_does_not_accept_a_partial_match(self):
        data=bytearray(512*1024)
        data[:2]=b"\x55\xaa"
        data[0x18]=0x40
        data[0x40:0x48]=b"PCIR\xde\x10\x20\x1c"
        data[0x4f]=3
        data[65535]=13
        data[-1]=37
        pin=sha256(data).hexdigest()
        full=data+data[:65536]
        login={"trial":"one"}
        with tempfile.TemporaryDirectory() as tmp:
            ref=Path(tmp)/"bank.rom"
            ref.write_bytes(data)
            self.assertRaises(ValueError,local.reviewed,ref,pin)
            self.assertRaises(ValueError,local.reviewed,ref,sha256(full).hexdigest(),bank=True)
            result=local.reviewed(ref,pin,bank=True)
            self.assertEqual(result,sha256(full).digest())
            for pos in (0,65535,len(data)-1,len(data),len(full)-1):
                bad=full.copy()
                bad[pos]^=1
                self.assertNotEqual(result,sha256(bad).digest())
            with (patch.object(local,"baseline"),patch.object(local,"login_snapshot",return_value=login) as current,
                  patch.object(local,"stopped",return_value=False),patch.object(local,"profile_name",return_value="one.cfg"),
                  patch.object(local,"observe") as observe):
                note=local.check(ref,pin,bank=True)
                self.assertIn("Bank comparison only",note)
                self.assertNotIn(pin,note)
                self.assertNotIn(result.hex(),note)
                observe.assert_called_once_with(login,board_reference=result)
                current.side_effect=[login,{}]
                self.assertRaises(ValueError,local.check,ref,pin,bank=True)
            for bad in (data[:-1],data+b"\0",full,data[:len(data)//2]*2):
                ref.write_bytes(bad)
                self.assertRaises(ValueError,local.reviewed,ref,sha256(bad).hexdigest(),bank=True)
            for pos in (0,0x18,0x40,0x44,0x46,0x4f,0x54):
                bad=data.copy()
                bad[pos]^=1
                ref.write_bytes(bad)
                self.assertRaises(ValueError,local.reviewed,ref,sha256(bad).hexdigest(),bank=True)
            ref.write_bytes(data)
            os.link(ref,Path(tmp)/"alias.rom")
            self.assertRaises(ValueError,local.reviewed,ref,pin,bank=True)

    def test_rust_comparison_only_on_generated_triple_reference_inputs(self):
        p=Path("unopened")
        with patch("check_gp106_vbios.read_saved") as read, patch("check_gp106_vbios.subprocess.run") as run:
            for args in ((None,None,p,True),(p,None,None,True),(p,None,p,False),(p,p,p,True)):
                nouveau,image,nvgpu,words=args
                self.assertRaises(ValueError,check,nouveau,image,nvgpu,dmem_words=words,nvdriver=p)
            read.assert_not_called()
            run.assert_not_called()

    def test_dmem_comparison_does_not_take_saved_images(self):
        for args in ({"image":Path("unopened")}, {"image":None,"proof":True},
                     {"image":None,"reference_rom":Path("unopened")},
                     {"image":None,"reference_sha256":"0"*64}):
            with self.assertRaisesRegex(ValueError, "DMEM comparison"):
                check(None, **args, dmem_words=True)

    def test_one_local_comparison_only_for_complete_result(self):
        data = bytes(range(256)) * (BOARD_BYTES // 256)
        digest = sha256(data).digest()
        with tempfile.TemporaryDirectory() as tmp:
            ref=Path(tmp)/"reviewed"
            ref.write_bytes(data)
            self.assertEqual(local.reviewed(ref,digest.hex()),digest)
            for pin in (None,True,"","0"*64,digest.hex()+"\n"):
                self.assertRaises(ValueError,local.reviewed,ref,pin)
            for other in (data[:-1],data+b"\0"):
                ref.write_bytes(other)
                self.assertRaises(ValueError,local.reviewed,ref,sha256(other).hexdigest())
        row = dict(one=True,dock=True,gpu="released",board="unrecognized-and-released",
                   layout_refusal="extension-version-match",extension_kind=0x9c,extension_review=0x1b90,
                   footprint=(0x12800100,0x1c60,0x50040004,0x11c20))
        record=dict(zip(footprint.FIELDS,row["footprint"]),OrchardBoardFingerprint=digest,
                    IOObjectClass="OrchardGP106Qualification",CFBundleIdentifier=GPU)
        endpoint={"IORegistryEntryChildren":[record]}
        footprint.compare(row,endpoint,digest)
        self.assertNotIn(footprint.FINGERPRINT,row)
        for changed in (dict(row,one=False),dict(row,gpu="retired"),dict(row,extension_kind=0)):
            self.assertRaises(ValueError,footprint.compare,changed,endpoint,digest)
        for nodes in ([],[record,record],[dict(record,OrchardBankProduct=0x1c20)],
                      [dict(record,CFBundleIdentifier="other")],[dict(record,OrchardBoardFingerprint=b"")]):
            self.assertRaises(ValueError,footprint.compare,row,{"IORegistryEntryChildren":nodes},digest)
        self.assertRaisesRegex(ValueError,"differ",footprint.compare,row,endpoint,sha256(data[:-1]).digest())

    def test_full_board_comparison(self):
        self.assertEqual(BOARD_BYTES, 576 * 1024)
        with tempfile.TemporaryDirectory() as tmp:
            board, ref = Path(tmp)/"local", Path(tmp)/"known"
            data = bytes(range(256)) * (BOARD_BYTES // 256)
            pin = sha256(data).hexdigest()
            board.write_bytes(data)
            ref.write_bytes(data)
            self.assertEqual(compare_saved(board, ref, pin.upper()), data)
            for wrong in (None, "", pin[:-1], pin+"\n", "x"*64, "0"*64):
                with self.assertRaises(ValueError):
                    compare_saved(board, ref, wrong)
            for alias in (board, ref):
                with self.assertRaisesRegex(ValueError, "Separate"):
                    compare_saved(alias, alias, pin)
            link = Path(tmp)/"ref"
            link.symlink_to(ref)
            with self.assertRaises(ValueError):
                compare_saved(board, link, pin)
            os.link(ref, Path(tmp)/"hard")
            with self.assertRaisesRegex(ValueError, "Separate"):
                compare_saved(board, ref, pin)

    def test_whole_image_not_an_audit_prefix(self):
        with tempfile.TemporaryDirectory() as tmp:
            board, ref = Path(tmp)/"local", Path(tmp)/"known"
            data = bytes(BOARD_BYTES)
            pin = sha256(data).hexdigest()
            ref.write_bytes(data)
            for n in (16384, 512*1024, BOARD_BYTES-1, BOARD_BYTES+1):
                board.write_bytes(bytes(n))
                with self.assertRaisesRegex(ValueError, "576 KiB"):
                    compare_saved(board, ref, pin)
            for off in (0, 16384+9, BOARD_BYTES-1):
                board.write_bytes(data[:off]+b"X"+data[off+1:])
                with self.assertRaisesRegex(ValueError, "differ"):
                    compare_saved(board, ref, pin)

    def test_reference_must_stay_in_place(self):
        with tempfile.TemporaryDirectory() as tmp:
            board, ref, other = (Path(tmp)/n for n in ("local", "known", "same"))
            data = bytes(BOARD_BYTES)
            for path in (board, ref, other):
                path.write_bytes(data)

            def replace_reference(path):
                if path == board:
                    other.replace(ref)
                return read_saved(path)

            with patch("check_gp106_vbios.read_saved", side_effect=replace_reference):
                with self.assertRaisesRegex(ValueError, "changed"):
                    compare_saved(board, ref, sha256(data).hexdigest())

    def test_incomplete_comparison_cannot_run_a_fixture(self):
        with patch("check_gp106_vbios.subprocess.run") as run:
            for image, ref, pin in ((None, Path("ref"), "0"*64), (Path("b"), None, ""),
                                    (None, None, ""), (Path("b"), Path("ref"), None)):
                with self.assertRaises(ValueError):
                    check(None, image, reference_rom=ref, reference_sha256=pin)
            for test in ({"port": True}, {"sequence": True}):
                with self.assertRaisesRegex(ValueError, "generated"):
                    check(None, Path("b"), reference_rom=Path("ref"), reference_sha256="0"*64, **test)
            run.assert_not_called()

    def test_replay_is_not_a_reference_or_power_test(self):
        with patch("check_gp106_vbios.subprocess.run") as run:
            for flags in ({"reference_rom":Path("ref")},{"reference_sha256":"0"*64},
                          {"port":True},{"sequence":True},{"nvgpu":Path("reference")}):
                with self.assertRaisesRegex(ValueError,"separate"):
                    check(None,Path("image"),proof=True,**flags)
            self.assertRaises(ValueError,check,Path("nouveau"),None,proof=True)
            run.assert_not_called()

    def test_size_and_file_type(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            path = root / "board.rom"
            for n in (512, 2 * 1024 * 1024):
                data = bytes(n)
                path.write_bytes(data)
                self.assertEqual(read_saved(path), data)
            link = root / "alias"
            link.symlink_to(path)
            pipe = root / "input"
            os.mkfifo(pipe)
            for invalid in (link, pipe, root):
                with self.assertRaises(ValueError):
                    read_saved(invalid)
            for n in (511, 2 * 1024 * 1024 + 1):
                path.write_bytes(bytes(n))
                with self.assertRaises(ValueError):
                    read_saved(path)

    def test_replace_and_modify(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "board.rom"
            other = Path(tmp) / "other.rom"
            path.write_bytes(bytes(512))
            other.write_bytes(bytes(512))
            saved_open = os.open

            def replace(name, flags):
                other.replace(path)
                return saved_open(name, flags)

            with patch("check_gp106_vbios.os.open", replace):
                with self.assertRaisesRegex(ValueError, "replaced"):
                    read_saved(path)

            def shorten(name, flags):
                with open(name, "r+b") as output:
                    output.truncate(511)
                return saved_open(name, flags)

            with patch("check_gp106_vbios.os.open", shorten):
                with self.assertRaisesRegex(ValueError, "changed"):
                    read_saved(path)
