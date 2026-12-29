from hashlib import sha256
from pathlib import Path
import shutil
import sys
import tempfile
import unittest
from unittest.mock import Mock, patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
import check_startup as check
import native_startup as startup
import station_update as update


class RefusalTests(unittest.TestCase):
    def test_login_install_rejects_unhealthy_service_and_plugin_before_device_checks(self):
        with patch("bluetooth_health.profiler_ready", return_value=False) as healthy, \
             patch.object(update, "trusted", return_value=True), \
             patch("stage_combo.combo_desktop") as current, \
             patch("surface_bluetooth.plugin_loaded", return_value=True), \
             patch.object(update.subprocess, "check_output", side_effect=[b"24G720", "loaded"]) as inspect:
            self.assertRaisesRegex(ValueError, "healthy", update.login_guard)
            inspect.assert_not_called()
            healthy.return_value = True
            self.assertRaisesRegex(ValueError, "without BlueToolFixup", update.login_guard)
            current.assert_not_called()

    def test_resampling_requires_terminal_prelogin_configuration_stop(self):
        claim = b"Orchard normal: claim, console=system, uptime=27s\n"
        end = b"Orchard normal: stopped: configuration. No retry., console=system, uptime=29s\n"
        self.assertTrue(update.configuration_stop(claim+end))
        for bad in (claim, end, claim+end[:-1], claim+end+b"extra\n",
                    claim.replace(b"system", b"user")+end, claim+end.replace(b"system", b"user"),
                    claim+end.replace(b"29s", b"26s"), claim+end.replace(b"29s", b"208s"),
                    claim+end.replace(b"configuration", b"route"),
                    claim+b"Orchard normal: firmware request, console=system, uptime=28s\n"+end):
            self.assertFalse(update.configuration_stop(bad))

    def test_resampling_refuses_unverified_service_before_accessing_media(self):
        data = dict(ac_power=True, marvell_controller_attached=True, marvell_interface_published=False,
                    marvell_bluetooth_usb=False)
        with patch.object(update, "report", return_value=data), \
             patch.object(update, "startup_profile", return_value="normal"), \
             patch("bluetooth_health.profiler_ready", return_value=False), \
             patch.object(update, "claim_tail") as log:
            self.assertRaisesRegex(ValueError, "healthy plain boot", update.configuration_guard)
            log.assert_not_called()

    def test_configuration_gap_needs_stable_sample_and_publication(self):
        claim = b"Orchard normal: claim, console=system, uptime=27s\n"
        wait = b"Orchard normal: waiting before firmware: configuration, console=system, uptime=29s\n"
        stop = b"Orchard normal: stopped: configuration. No retry., console=system, uptime=29s\n"
        stable = b"Orchard normal: stable before firmware, console=system, uptime=31s\n"
        done = (b"Orchard normal: firmware request, console=system, uptime=32s\n"
                b"Orchard normal: native port published, console=system, uptime=35s\n")
        for cause in (b"configuration", b"registryChanged"):
            start = claim + wait.replace(b"configuration", cause)
            self.assertEqual(update.startup_reason(start + stop.replace(b"configuration", cause)), cause.decode())
            self.assertIsNone(update.publication_timing(start + done))
            for usb, label in ((False, b"normal"), (True, b"USB")):
                log = (start + stable + done).replace(b"normal", label)
                self.assertEqual(update.publication_timing(log, usb=usb), (27, 32, 35))
                self.assertIsNone(update.publication_timing(log.replace(cause, b"route"), usb=usb))

    def test_system_to_user_usb_deadline_only(self):
        claim = b"Orchard USB: claim, console=system, uptime=47s\n"
        stop = b"Orchard USB: stopped: deadline. No retry., console=user, uptime=94s\n"
        self.assertTrue(update.usb_deadline(claim+stop))
        for invalid in (claim, stop, claim+stop[:-1], claim+stop+b"anything\n",
                        claim.replace(b"USB",b"normal")+stop, claim+stop.replace(b"deadline",b"route"),
                        claim+stop.replace(b"94",b"52"),claim+stop.replace(b"94",b"350"),
                        claim+b"Orchard USB: firmware request, console=user, uptime=54s\n"+stop):
            self.assertFalse(update.usb_deadline(invalid))

    def test_work_clock_is_separate_from_the_normal_installer(self):
        claim = b"Orchard USB: claim, console=system, uptime=36s\n"
        request = b"Orchard USB: firmware request, console=user, uptime=97s\n"
        port = b"Orchard USB: native port published, console=user, uptime=103s\n"
        full = claim+request+port
        self.assertEqual(update.publication_timing(full, usb=True), (36, 97, 103))
        self.assertIsNone(update.publication_timing(full))
        self.assertFalse(update.refusal(claim+update.STOP+b"\n"))
        for bad in (claim+request.replace(b"USB", b"normal")+port, full+claim, full[:-1],
                    claim+port, claim+request+request+port):
            self.assertIsNone(update.publication_timing(bad, usb=True))

    def test_publication_requires_ordered_terminal_evidence(self):
        claim = b"Orchard normal: claim, console=system, uptime=27s\n"
        wait = b"Orchard normal: waiting before firmware: console, console=user, uptime=40s\n"
        stable = b"Orchard normal: stable before firmware, console=system, uptime=46s\n"
        request = b"Orchard normal: firmware request, console=system, uptime=48s\n"
        port = b"Orchard normal: native port published, console=system, uptime=51s\n"
        full = claim+wait+stable+request+port
        for valid in (full, claim+request+port, b"old\n"+full, full+full):
            self.assertEqual(update.publication_timing(valid), (27, 48, 51))
            self.assertFalse(update.refusal(valid))
        for bad in (port, full[:-1], full+claim, full+port, claim+stable+request+port,
                    claim+wait+request+port, full.replace(b"51s", b"47s"), full.replace(b"51s", b"208s"),
                    full.replace(b"system", b"private"), full.replace(b"console, ", b"unknown, "),
                    claim+request+request+port, full.replace(stable,stable.replace(b"firmware",b"attachment"))):
            self.assertIsNone(update.publication_timing(bad))

    def test_diagnostic_never_expands_installer_or_reports_an_arbitrary_log_line(self):
        claim = b"Orchard normal: claim, console=user, uptime=23s\n"
        wait = b"Orchard normal: waiting before firmware: console, console=unknown, uptime=25s\n"
        end = b"Orchard normal: stopped: cameraClient. No retry., console=user, uptime=29s\n"
        for record in (claim+end, claim+wait+end, b"old\n"+claim+wait+end):
            self.assertEqual(update.startup_reason(record), "cameraClient")
            self.assertFalse(update.refusal(record))
        self.assertIn("unknown", update.startup_reason(claim+update.STOP+b"\n"))
        for record in (end, claim+wait+end[:-1], claim+end+b"\n", claim+b"other\n"+end,
                       claim+wait+end.replace(b"29s", b"24s"), claim+end.replace(b"29s", b"22s"),
                       claim+end.replace(b"cameraClient", b"private"), claim+end.replace(b"normal", b"USB"),
                       claim+wait.replace(b"waiting before firmware: console", b"firmware request")+end):
            self.assertIsNone(update.startup_reason(record))

    def test_repair_is_not_a_successful_start(self):
        path = check.RADIO_JOB
        args = ["/bin/sh", str(check.RADIO / "start-trial.sh")]
        cfg = {"Label": path.stem, "ProgramArguments": args, "RunAtLoad": True}
        job = (f"\tstate = not running\n\truns = 1\n\tlast exit code = 77: EX_NOPERM\n"
               f"\tprogram = /bin/sh\n\targuments = {{\n\t\t/bin/sh\n\t\t{args[1]}\n\t}}\n"
               f"\tpath = {path}\n\tproperties = runatload | system service\n")

        def matches(text, *, stopped=True, oneshot=True):
            return check.job_matches(cfg, path, args, text, "disabled services = {",
                                     stopped=stopped, oneshot=oneshot)

        self.assertTrue(matches(job))
        self.assertFalse(matches(job, stopped=False))
        self.assertFalse(matches(job, oneshot=False))
        self.assertTrue(matches(job.replace("77: EX_NOPERM", "0"), stopped=False))
        for old, new in (("not running", "running"), ("runs = 1", "runs = 2"), ("77: EX_NOPERM", "0"),
                         ("77: EX_NOPERM", "77"), ("runatload", "keepalive"), ("start-trial", "wrong")):
            self.assertFalse(matches(job.replace(old, new)))
        for extra in ("\tpid = 14\n", "\tlast terminating signal = Terminated\n", "\truns = 1\n"):
            self.assertFalse(matches(job + extra))

    def test_exact_terminal_record(self):
        tail = b"Orchard normal: claim, console=user, uptime=23s\nOrchard station stopped: environment No retry.\n"
        self.assertTrue(update.refusal(tail))
        self.assertTrue(update.refusal(b"older records\n" + tail.replace(b"user", b"system")))
        for bad in (tail[:-1], tail + b"request", tail + b"\n", tail.replace(b"user", b"unknown"),
                    tail.replace(b"claim", b"firmware request"), tail.replace(b"normal", b"work"),
                    tail.replace(b"environment", b"query"), tail.replace(b"\n", b"\nrequest\n", 1)):
            self.assertFalse(update.refusal(bad))


class UpdateTests(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.root = root = Path(folder.name).resolve()
        self.paths = []
        self.sources = {}
        old, new = {}, {}
        for name in check.SETTLED_PINS:
            content = name.encode()
            (root / name).write_bytes(content)
            old[name] = sha256(content).hexdigest()
            new[name] = sha256(content + b"new").hexdigest()
            for i in range(2):
                path = root / "build" / (name + str(i)) / name
                path.parent.mkdir(parents=True)
                path.write_bytes(content + b"new")
                self.paths.append(path)
            self.sources[name] = self.paths[-2]
        (root / update.SCRIPT).write_bytes(b"dispatch")

        def trusted(path, pin):
            return path.is_file() and not path.is_symlink() and update.digest(path) == pin

        def admin(program, *args):
            self.assertIn(program, ("/usr/bin/install", "/bin/mv"))
            self.assertEqual(args[-1].parent, root)
            if program == "/usr/bin/install":
                shutil.copyfile(*args[-2:])
            else:
                args[-2].replace(args[-1])

        for p in (patch.multiple(startup, RADIO=root, admin=admin, trusted=trusted),
                  patch.multiple(update, ROOT=root, RADIO=root, trusted=trusted, signed=Mock(),
                                 COMBO_SCRIPT=sha256(b"dispatch").hexdigest()),
                  patch.object(check, "RADIO", root), patch.dict(check.SETTLED_PINS, new),
                  patch.dict(check.SECOND_EARLY, old)):
            p.start()
            self.addCleanup(p.stop)

    def assert_previous(self):
        for name in self.sources:
            self.assertEqual((self.root / name).read_bytes(), name.encode())
            self.assertEqual((self.root / (name+"-v2")).read_bytes(), name.encode())

    def test_two_distinct_pairs(self):
        self.assertEqual(update.candidates(self.paths), self.sources)
        for wrong in (self.paths[:3], self.paths[::-1], self.paths[:2]*2, self.paths[::2]*2,
                      [self.paths[0]]*2 + self.paths[2:]):
            self.assertRaises(ValueError, update.candidates, wrong)
        self.paths[1].write_bytes(b"not a match")
        self.assertRaises(ValueError, update.candidates, self.paths)

    def test_verified_pair_and_restore(self):
        update.install(self.sources, lambda: None)
        update.installed()
        for name in self.sources:
            pins = check.early_files(usb=name == "native-boot")
            self.assertEqual(pins[name], check.SETTLED_PINS[name])
            self.assertEqual(pins[name+"-v2"], check.SECOND_EARLY[name])
            self.assertIn(name+"-login", pins)
        update.restore()
        update.restore()
        self.assert_previous()

    def test_second_helper_fails(self):
        self.sources["native-boot"].write_bytes(b"change between checks")
        self.assertRaises(ValueError, update.install, self.sources, lambda: None)
        self.assert_previous()

    def test_registry_upgrade_preserves_both_generations_and_rolls_back(self):
        update.install(self.sources, lambda: None)
        pins = {}
        for name, path in self.sources.items():
            path.write_bytes(name.encode()+b"registry")
            pins[name] = update.digest(path)
        with patch.dict(check.REGISTRY_PINS, pins):
            self.assertRaises(ValueError, update.install, self.sources,
                              Mock(side_effect=[None,ValueError()]),update.REGISTRY)
            update.installed()
            update.install(self.sources,lambda: None,update.REGISTRY)
            update.installed(update.REGISTRY)
            for name in self.sources:
                files = check.early_files(usb=name == "native-boot")
                self.assertEqual(files[name],pins[name])
                self.assertEqual(files[name+"-v3"],check.SETTLED_PINS[name])
                self.assertEqual(files[name+"-v2"],check.SECOND_EARLY[name])
            update.restore(update.REGISTRY)
            update.installed()

    def test_resample_pair_preserves_registry_and_restores_after_failure(self):
        update.install(self.sources, lambda: None)
        for name, path in self.sources.items():
            path.write_bytes(name.encode()+b"registry")
        registry = {name: update.digest(path) for name, path in self.sources.items()}
        with patch.dict(check.REGISTRY_PINS, registry):
            update.install(self.sources, lambda: None, update.REGISTRY)
            for name, path in self.sources.items():
                path.write_bytes(name.encode()+b"resample")
            pins = {name: update.digest(path) for name, path in self.sources.items()}
            with patch.dict(check.RESAMPLE_PINS, pins):
                self.assertRaises(ValueError, update.install, self.sources,
                                  Mock(side_effect=[None, ValueError()]), update.RESAMPLE)
                update.installed(update.REGISTRY)
                update.install(self.sources, lambda: None, update.RESAMPLE)
                update.installed(update.RESAMPLE)
                for name in pins:
                    files = check.early_files(usb=name == "native-boot")
                    self.assertEqual(files[name], pins[name])
                    self.assertEqual(files[name+"-v4"], registry[name])
                    self.assertEqual(files[name+"-v3"], check.SETTLED_PINS[name])
                    self.assertEqual(files[name+"-v2"], check.SECOND_EARLY[name])
                update.restore(update.RESAMPLE)
                update.installed(update.REGISTRY)

    def test_login_install_has_a_separate_revision_and_keeps_pending_guards(self):
        update.install(self.sources, lambda: None)
        for name, path in self.sources.items():
            path.write_bytes(name.encode()+b"registry")
        registry = {name: update.digest(path) for name, path in self.sources.items()}
        with patch.dict(check.REGISTRY_PINS, registry):
            update.install(self.sources, lambda: None, update.REGISTRY)
            for name, path in self.sources.items():
                path.write_bytes(name.encode()+b"login")
            pins = {name: update.digest(path) for name, path in self.sources.items()}
            markers = [self.root/name for name in (check.EARLY_PENDING, check.EARLY_USB_PENDING)]
            for marker in markers:
                marker.mkdir()
            before = [m.stat().st_ino for m in markers]
            with patch.dict(check.LOGIN_PINS, pins):
                update.install(self.sources, lambda: None, update.LOGIN)
                update.installed(update.LOGIN)
                self.assertRaises(ValueError, update.installed, update.RESAMPLE)
                for name in pins:
                    files = check.early_files(usb=name == "native-boot")
                    self.assertEqual(files[name], pins[name])
                    self.assertEqual(files[name+"-v4"], registry[name])
                for name, path in self.sources.items():
                    path.write_bytes(name.encode()+b"snapshot")
                snapshots = {name: update.digest(path) for name, path in self.sources.items()}
                with patch.dict(check.SNAPSHOT_PINS, snapshots):
                    update.install(self.sources, lambda: None, update.SNAPSHOT)
                    update.installed(update.SNAPSHOT)
                    for name in snapshots:
                        files = check.early_files(usb=name == "native-boot")
                        self.assertEqual(files[name], snapshots[name])
                        self.assertEqual(files[name+"-v5"], pins[name])
                        self.assertEqual(files[name+"-v4"], registry[name])
                    for name, path in self.sources.items():
                        path.write_bytes(name.encode()+b"direct")
                    direct = {name: update.digest(path) for name, path in self.sources.items()}
                    with patch.dict(check.DIRECT_PINS, direct):
                        second = self.sources["native-boot"]
                        original = second.read_bytes()
                        second.write_bytes(b"changed")
                        self.assertRaises(ValueError, update.install, self.sources, lambda: None, update.DIRECT)
                        update.installed(update.SNAPSHOT)
                        second.write_bytes(original)
                        self.assertRaises(ValueError, update.install, self.sources,
                                          Mock(side_effect=[None, ValueError()]), update.DIRECT)
                        update.installed(update.SNAPSHOT)
                        update.install(self.sources, lambda: None, update.DIRECT)
                        update.installed(update.DIRECT)
                        for name in direct:
                            files = check.early_files(usb=name == "native-boot")
                            self.assertEqual(files[name], direct[name])
                            self.assertEqual(files[name+"-v6"], snapshots[name])
                            self.assertEqual(files[name+"-v5"], pins[name])
                        update.restore(update.DIRECT)
                        update.installed(update.SNAPSHOT)
                    update.restore(update.SNAPSHOT)
                    update.installed(update.LOGIN)
                update.restore(update.LOGIN)
                update.installed(update.REGISTRY)
            self.assertEqual([m.stat().st_ino for m in markers], before)

    def test_offline_receipt_requires_newer_pair_and_verified_backups(self):
        update.install(self.sources, lambda: None)
        pins = {}
        for name, path in self.sources.items():
            path.write_bytes(name.encode()+b"registry")
            pins[name] = update.digest(path)
        with patch.dict(check.REGISTRY_PINS,pins), patch.object(update,"deadline_guard") as guard:
            guard.return_value = (("boot",1,2,100,0),3,4)
            self.assertRaises(ValueError, update.repaired_inputs)
            update.install(self.sources, lambda: None, update.REGISTRY)
            self.assertTrue(update.repaired_inputs())
            oldest = min((self.root/name).stat().st_ctime_ns for name in self.sources)
            guard.return_value = (("boot",1,2,100,oldest),3,4)
            self.assertRaises(ValueError, update.repaired_inputs)
            guard.return_value = (("boot",1,2,100,0),3,4)
            (self.root/"native-boot-v3").write_bytes(b"changed")
            self.assertRaises(ValueError, update.repaired_inputs)
            self.assertRaises(ValueError, update.restore, update.REGISTRY)
            for name in pins:
                self.assertEqual(update.digest(self.root/name),pins[name])

    def test_recheck_failure_after_both_replacements(self):
        self.assertRaises(ValueError, update.install, self.sources, Mock(side_effect=[None, ValueError()]))
        self.assert_previous()

    def test_unknown_backup_never_overwritten(self):
        other = self.root / "native-boot-v2"
        other.write_bytes(b"different")
        self.assertRaises(ValueError, update.install, self.sources, lambda: None)
        self.assertEqual(other.read_bytes(), b"different")
        for name in self.sources:
            self.assertEqual((self.root / name).read_bytes(), name.encode())

    def test_rollback_preflights_both_targets(self):
        update.install(self.sources, lambda: None)
        (self.root / "normal-boot-v2").write_bytes(b"lost")
        self.assertRaises(ValueError, update.restore)
        for name, pin in check.SETTLED_PINS.items():
            self.assertTrue(update.trusted(self.root / name, pin))
