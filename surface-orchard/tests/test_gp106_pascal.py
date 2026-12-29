import json
from pathlib import Path
from subprocess import CompletedProcess
from tempfile import TemporaryDirectory
import unittest
from unittest.mock import patch

import compare_gp106_pascal as pascal


class PascalReview(unittest.TestCase):
    def test_pinned_readers_only(self):
        with patch.object(pascal.subprocess, "check_output", return_value=b"altered") as read:
            self.assertRaises(ValueError, pascal.source, Path("/unused"))
            self.assertEqual(read.call_count, 1)
            self.assertEqual(read.call_args.kwargs["env"]["GIT_ALLOW_PROTOCOL"], "")

    def test_status_and_shape(self):
        good = [7]*12
        result = CompletedProcess([], 77, stdout=json.dumps(good).encode(), stderr=b"")
        with patch.object(pascal.subprocess, "run", return_value=result):
            self.assertEqual(pascal.read_counts((), b""), good)
            for code, stderr, fields in ((0, b"", good), (77, b"warning", good),
                                         (77, b"", good+good), (77, b"", good[:-1]),
                                         (77, b"", [None]*12), (77, b"", [True]*12),
                                         (77, b"", [-1]*12), (77, b"", [65537]*12)):
                result.returncode, result.stderr, result.stdout = code, stderr, json.dumps(fields).encode()
                self.assertRaises(ValueError, pascal.read_counts, (), b"")

    @unittest.skipIf(pascal.os.getuid() == 0, "Private review requires an ordinary owner")
    def test_same_private_input_and_no_alias(self):
        readers = ("one", "two")
        with TemporaryDirectory() as tmp:
            path = Path(tmp)/"synthetic"
            buf = b"\0"*pascal.bios.BOARD_BYTES
            path.write_bytes(buf)
            path.chmod(0o600)
            with patch.object(pascal, "read_counts", return_value=[1]*12) as read:
                self.assertEqual(pascal.compare(readers, path), [1]*12)
                self.assertEqual([c.args[0] for c in read.call_args_list], list(readers))
                self.assertIs(read.call_args_list[0].args[1], read.call_args_list[1].args[1])
                read.side_effect = [[1]*12, [1]*11+[2]]
                self.assertRaises(ValueError, pascal.compare, readers, path)
                read.reset_mock()
                link = Path(tmp)/"alias"
                link.symlink_to(path)
                self.assertRaises(ValueError, pascal.compare, readers, link)
                link.unlink()
                link.hardlink_to(path)
                self.assertRaises(ValueError, pascal.compare, readers, path)
                link.unlink()
                path.chmod(0o640)
                self.assertRaises(ValueError, pascal.compare, readers, path)
                path.chmod(0o600)
                path.write_bytes(buf[:-1])
                self.assertRaises(ValueError, pascal.compare, readers, path)
                read.assert_not_called()
