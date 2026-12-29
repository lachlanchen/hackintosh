import copy
import hashlib
from pathlib import Path
import plistlib
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]/"tools"))
import review_gpu_mapper as review
import review_radio_mapper as radio
import check_mapper_vm as vm
import stage_compute as compute
import stage_daily as daily
import stage_pair as pair
import review_daily_host as host


class MapperReviewTests(unittest.TestCase):
    def setUp(self):
        self.config = {
            "Misc": {"Boot": {"LauncherOption": "Disabled", "Timeout": 5},
                     "Security": {"AllowSetDefault": False}},
            "NVRAM": {"Add": {review.APPLE: {"boot-args": "-v dart=0 debug=0", "other": b"keep"}},
                      "Delete": {}, "LegacySchema": {}, "LegacyOverwrite": False, "WriteFlash": True},
            "UEFI": {"Quirks": {"RequestBootVarRouting": True, "ForceOcWriteFlash": False},
                     "Drivers": [dict(Path=p, Enabled=True, LoadEarly=False, Arguments="")
                                 for p in ("OpenRuntime.efi", "ResetNvramEntry.efi")]},
            "Kernel": {"Quirks": {"DisableIoMapper": True, "DisableIoMapperMapping": False},
                       "Add": [dict(Arch="x86_64", Enabled=True, BundlePath=review.NEW+".kext",
                                    MinKernel="24.6.0", MaxKernel="24.6.0")]},
            "DeviceProperties": {"Add": {review.GPU: {review.OPT_IN: b"\1"}}},
            "ACPI": {"Delete": [], "Add": [], "Patch": []},
        }

    def test_private_review_only(self):
        original = copy.deepcopy(self.config)
        new = review.candidate(self.config)
        self.assertEqual(self.config, original)
        self.assertEqual(new["Misc"], original["Misc"])
        self.assertEqual(new["ACPI"], original["ACPI"])
        nv = new["NVRAM"]
        self.assertFalse(nv["WriteFlash"])
        self.assertEqual(nv["Add"][review.APPLE], {"boot-args": "-v debug=0", "other": b"keep"})
        self.assertEqual(nv["Delete"], {})
        self.assertEqual(nv["LegacySchema"], {})
        drivers = new["UEFI"]["Drivers"]
        self.assertEqual([d["Path"] for d in drivers if d["LoadEarly"] and d["Enabled"]],
                         [review.VARIABLE, "OpenRuntime.efi"])
        self.assertFalse(drivers[-1]["Enabled"])
        self.assertEqual(new["DeviceProperties"]["Add"][review.GPU],
                         {review.OPT_IN: b"\1", review.TRIAL: b"\1"})
        self.assertFalse(new["Kernel"]["Quirks"]["DisableIoMapper"])
        trial = new["Kernel"]["Add"][-1]
        self.assertEqual((trial["MinKernel"], trial["MaxKernel"]), ("24.6.0", "24.6.0"))
        with self.assertRaises(ValueError):
            review.candidate(new)

    def test_manual_replaces_automatic_probe(self):
        entry = self.config["Kernel"]["Add"][0]
        with self.assertRaises(ValueError):
            review.manual_candidate(self.config)
        entry.update(ExecutablePath="Contents/MacOS/"+review.NEW, PlistPath="Contents/Info.plist")
        original = copy.deepcopy(self.config)
        result = review.manual_candidate(self.config)
        self.assertEqual(self.config, original)
        self.assertEqual(result["DeviceProperties"]["Add"][review.GPU],
                         {review.MANUAL_MARKER: b"\1", review.TRIAL: b"\1"})
        trial, = result["Kernel"]["Add"]
        self.assertEqual(trial["BundlePath"], review.MANUAL+".kext")
        self.assertEqual(trial["ExecutablePath"], "Contents/MacOS/"+review.MANUAL)
        self.assertEqual(result["NVRAM"], review.candidate(self.config)["NVRAM"])
        self.assertEqual(result["ACPI"], self.config["ACPI"])
        for other in (review.NEW, review.MANUAL, review.MEMORY, "MarvellW8897Kext", "OrchardCamera"):
            bad = copy.deepcopy(self.config)
            bad["Kernel"]["Add"].insert(0, dict(BundlePath=other.lower()+".kext", Enabled=True))
            with self.subTest(other=other), self.assertRaises(ValueError):
                review.manual_candidate(bad)

    def test_compute_stays_manual(self):
        self.config["Misc"]["Boot"]["ShowPicker"] = True
        self.config["Kernel"]["Add"][0].update(
            ExecutablePath="Contents/MacOS/"+review.NEW, PlistPath="Contents/Info.plist")
        ready = review.manual_candidate(self.config)
        compute.policy(ready)
        for path,value in (
            (("NVRAM","WriteFlash"), True), (("NVRAM","LegacyOverwrite"),True),
            (("NVRAM","Delete"),{review.APPLE:["boot-args"]}),
            (("NVRAM","LegacySchema"),{review.APPLE:["boot-args"]}),
            (("NVRAM","Add",review.APPLE,"boot-args"),"dart=0"),
            (("UEFI","Quirks","ForceOcWriteFlash"),True),
            (("Misc","Boot","Timeout"),0), (("Misc","Security","AllowSetDefault"),True),
            (("UEFI","Drivers",0,"Enabled"),False), (("UEFI","Drivers",2,"Enabled"),True),
            (("Kernel","Add",0,"Enabled"), False),
            (("Kernel","Quirks","DisableIoMapper"),True),
            (("DeviceProperties","Add",review.GPU), {review.OPT_IN:b"\1"}),
            (("Kernel","Add"),[dict(BundlePath="OrchardCamera.kext")]+ready["Kernel"]["Add"])):
            changed=copy.deepcopy(ready)
            row=changed
            for step in path[:-1]:
                row=row[step]
            row[path[-1]]=value
            with self.subTest(path=path), self.assertRaises(ValueError):
                compute.policy(changed)

    def radio_base(self):
        self.config["Misc"]["Boot"]["ShowPicker"] = True
        self.config["Kernel"]["Add"][0].update(
            ExecutablePath="Contents/MacOS/"+review.NEW, PlistPath="Contents/Info.plist")
        self.config["DeviceProperties"]["Delete"] = {}
        return review.manual_candidate(self.config)

    def test_radio_mapping_is_an_independent_private_profile(self):
        ready = self.radio_base()
        saved = copy.deepcopy(ready)
        cfg = radio.candidate(ready)
        self.assertEqual(ready, saved)
        with self.assertRaises(ValueError):
            compute.policy(cfg)
        entry = cfg["Kernel"]["Add"].pop()
        self.assertEqual(entry["BundlePath"], radio.NAME+".kext")
        self.assertEqual(entry["ExecutablePath"], "Contents/MacOS/"+radio.NAME)
        self.assertEqual(cfg["DeviceProperties"]["Add"].pop(radio.WLAN), {radio.MARKER: b"\1"})
        self.assertEqual(cfg, saved)
        for key in ("Add","Delete"):
            conflict = copy.deepcopy(ready)
            conflict["DeviceProperties"][key][radio.WLAN.lower()] = {}
            with self.assertRaises(ValueError):
                radio.candidate(conflict)
        bad = copy.deepcopy(ready)
        bad["DeviceProperties"]["Add"]["another"] = {radio.MARKER: b"\1"}
        with self.assertRaises(ValueError):
            radio.candidate(bad)
        for key in ("Arch", "MinKernel", "MaxKernel", "PlistPath"):
            bad = copy.deepcopy(ready)
            bad["Kernel"]["Add"][-1][key] = ""
            with self.subTest(key=key), self.assertRaises(ValueError):
                radio.candidate(bad)
        for name in ("MarvellW8897Kext", "OrchardFrontVideo", radio.NAME):
            bad = copy.deepcopy(ready)
            bad["Kernel"]["Add"].insert(0, dict(BundlePath=name+".kext", Enabled=True))
            with self.assertRaises(ValueError):
                radio.candidate(bad)

    def test_pair_is_additive_and_exact(self):
        self.assertEqual(pair.PAIR.profile, radio.SURVEY_TARGET)
        self.assertNotEqual(pair.PAIR.profile, compute.INVENTORY)
        self.assertEqual(pair.PAIR.shortcut, b"if chainloader /SB2/pair/OpenCore.efi; then\n  boot\nfi\n")
        with tempfile.TemporaryDirectory() as work:
            root = Path(work).resolve()
            target = root/"pair"
            target.mkdir()
            files = {str(i): "fixture" for i in range(385)}
            with patch.object(pair, "SURVEY_TREE", daily.fingerprint(files)), \
                    patch.object(pair, "inventory", return_value=files) as contents:
                pair.check(target, files)
                link = root/"redirect"
                link.symlink_to(target)
                with self.assertRaises(ValueError):
                    pair.check(link, files)
                with self.assertRaises(ValueError):
                    pair.check(target, files | {"1":"capacity"})
                contents.return_value = files | {"additional":"unexpected"}
                with self.assertRaises(ValueError):
                    pair.check(target, files)
                contents.return_value = {k:v for k,v in files.items() if k != "0"}
                with self.assertRaises(ValueError):
                    pair.check(target, files)

    def test_radio_mapping_file_scope(self):
        source = plistlib.dumps(self.radio_base())
        base = {str(i): "same" for i in range(382)}
        base["config.plist"] = hashlib.sha256(source).hexdigest()
        with patch.object(radio, "CAPACITY_TREE", daily.fingerprint(base)):
            files, config = radio.manifest(base, source)
            with self.assertRaises(ValueError):
                radio.manifest(base, source, survey=True)
            revised = base | {"7": "inventory binary"}
            with patch.object(radio, "INVENTORY_TREE", daily.fingerprint(revised)):
                with self.assertRaises(ValueError):
                    radio.manifest(revised, source)
                both, combined = radio.manifest(revised, source, survey=True)
                self.assertEqual(combined, config)
                self.assertEqual(both, files | {"7": "inventory binary"})
                self.assertNotEqual(radio.TARGET, radio.SURVEY_TARGET)
                self.assertNotEqual(radio.TREE, radio.SURVEY_TREE)
            self.assertEqual({k for k in base if base[k] != files[k]}, {"config.plist"})
            self.assertEqual(files.keys()-base.keys(),
                             {"Kexts/"+radio.NAME+".kext/"+k for k in radio.FILES})
            self.assertEqual(files["config.plist"], hashlib.sha256(config).hexdigest())
            for manifest, data in ((base,source+b"x"), (base | {"7": "changed"},source),
                                   (base | {"extra": "new"}, source)):
                with self.assertRaises(ValueError):
                    radio.manifest(manifest, data)

    def test_radio_imports_and_replacement(self):
        fake = iter(["com.apple.kpi.iokit"]*242 + ["com.apple.kpi.libkern"]*64 +
                    ["com.apple.iokit.IOPCIFamily"]*4 + ["com.apple.kpi.mach"]*2 +
                    ["com.apple.kpi.bsd"])
        providers = dict(enumerate(fake))
        with tempfile.TemporaryDirectory() as d:
            path = Path(d).resolve()
            (path/"request-radio-map").touch()
            (path/(radio.NAME+".kext")).mkdir()
            with patch.object(radio,"inventory",return_value=radio.FILES) as read, \
                    patch.object(radio,"digest",return_value=radio.HELPER), \
                    patch.object(radio,"resolve",return_value=providers):
                self.assertEqual(radio.inputs(path), path/(radio.NAME+".kext"))
                with self.assertRaises(ValueError):
                    radio.inputs(path, survey=True)
                with patch.object(radio, "digest", return_value=radio.SURVEY_HELPER):
                    self.assertEqual(radio.inputs(path, survey=True), path/(radio.NAME+".kext"))
                    with self.assertRaises(ValueError):
                        radio.inputs(path)
                with patch.object(radio, "digest", side_effect=[radio.SURVEY_HELPER, radio.HELPER]):
                    with self.assertRaises(ValueError):
                        radio.inputs(path, survey=True)
                read.side_effect = [radio.FILES,radio.FILES | {"extra": "unexpected"}]
                with self.assertRaises(ValueError):
                    radio.inputs(path)
                read.side_effect = None
                providers[0] = "com.apple.kpi.mach"
                with self.assertRaises(ValueError):
                    radio.inputs(path)
                (path/"request-radio-map").unlink()
                (path/"request-radio-map").symlink_to("missing")
                with self.assertRaises(ValueError):
                    radio.inputs(path)

    def test_compute_rejects_changed_media_or_profile(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            with self.assertRaises(ValueError):
                compute.validate(root,{"config.plist":"changed"})
            mounted = (root,root/"other")
            mounted[1].mkdir()
            with patch.object(compute,"inventory",return_value={}), patch.object(compute,"validate"), \
                    patch.object(compute,"check_preview"), patch.object(compute,"disk"), \
                    patch.object(compute,"transition") as change, \
                    patch.object(compute,"volumes",side_effect=[mounted,mounted[::-1]]):
                with self.assertRaisesRegex(ValueError,"media changed"):
                    compute.media("upgrade")
                change.assert_not_called()
            shortcut = root/"compute.cfg"
            shortcut.write_bytes(b"existing")
            with patch.object(daily,"verify_inputs",return_value=({}, {}, {}, {})), \
                    patch.object(daily,"publish_verified") as write:
                with self.assertRaises(FileExistsError):
                    daily.add_profile(*mounted,compute.COMPUTE,{},compute.validate)
                write.assert_not_called()
            self.assertEqual(shortcut.read_bytes(),b"existing")

    def test_inventory_pair_has_no_implicit_sideways_upgrade(self):
        self.assertEqual(compute.selection(survey=True),
                         (compute.INVENTORY,compute.INVENTORY_TREE,compute.PHYSICAL,compute.PHYSICAL_TREE))
        with self.assertRaises(ValueError):
            compute.selection(capacity=True,survey=True)
        old={compute.KEY:"a"*64,"config.plist":"b"*64}
        cap={**old,compute.KEY:"c"*64}
        inv={**old,compute.KEY:"d"*64}
        changed={**inv,"config.plist":"e"*64}
        with patch.object(compute,"PHYSICAL_TREE",compute.fingerprint(old)), \
                patch.object(compute,"CAPACITY_TREE",compute.fingerprint(cap)), \
                patch.object(compute,"INVENTORY_TREE",compute.fingerprint(inv)):
            for a,b in ((old,inv),(inv,old)):
                self.assertEqual(compute.require_adjacent(a,b),(compute.fingerprint(a),compute.fingerprint(b)))
            for a,b in ((cap,inv),(inv,cap),(inv,inv),(old,changed)):
                with self.assertRaisesRegex(ValueError,"executable"):
                    compute.require_adjacent(a,b)
            with patch.object(compute,"INVENTORY_TREE",compute.fingerprint(changed)), \
                    self.assertRaisesRegex(ValueError,"executable"):
                compute.require_adjacent(old,changed)

    def test_compute_swap_and_recovery(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            target, source, backup = root/"trial", root/"new", root/"saved"
            (target/compute.KEY).parent.mkdir(parents=True)
            source.write_bytes(b"new")
            backup.write_bytes(b"old")
            (target/compute.KEY).write_bytes(backup.read_bytes())
            (target/"config.plist").write_bytes(b"unchanged")
            previous = compute.inventory(target)
            new = {**previous, compute.KEY:compute.digest(source)}
            def check(folder, files, *, tree):
                self.assertEqual(compute.fingerprint(files),tree)
                self.assertEqual(compute.inventory(folder),files)
            def noop():
                pass
            def disconnected():
                raise ValueError("not the same stick")
            flushed = []
            def fail_once():
                flushed.append(compute.inventory(target))
                if len(flushed)==1:
                    raise OSError("flush failure")
            with patch.object(compute,"TREE",compute.fingerprint(previous)), \
                    patch.object(compute,"PHYSICAL_TREE",compute.fingerprint(new)), \
                    patch.object(compute,"validate",side_effect=check):
                args = (target, previous, new, source, backup)
                with self.assertRaisesRegex(ValueError,"same stick"):
                    compute.transition(*args,disconnected,noop)
                self.assertEqual(compute.inventory(target),previous)
                with self.assertRaisesRegex(OSError,"flush failure"):
                    compute.transition(*args,noop,fail_once)
                self.assertEqual(flushed,[new,previous])
                compute.transition(*args,noop,noop)
                self.assertEqual(compute.inventory(target),new)
                candidate=root/"capacity"
                candidate.write_bytes(b"third-stage")
                capacity={**new,compute.KEY:compute.digest(candidate)}
                with patch.object(compute,"CAPACITY_TREE",compute.fingerprint(capacity)):
                    for a,b in ((previous,capacity),(capacity,previous),(capacity,capacity)):
                        with self.assertRaisesRegex(ValueError,"executable"):
                            compute.require_adjacent(a,b)
                    flushed.clear()
                    with self.assertRaisesRegex(OSError,"flush failure"):
                        compute.transition(target,new,capacity,candidate,source,noop,fail_once)
                    self.assertEqual(flushed,[capacity,new])
                    compute.transition(target,new,capacity,candidate,source,noop,noop)
                    self.assertEqual(compute.inventory(target),capacity)
                    compute.transition(target,capacity,new,source,candidate,noop,noop)
                    self.assertEqual(compute.inventory(target),new)
                compute.transition(target,new,previous,backup,source,noop,noop)
                self.assertEqual(compute.inventory(target),previous)
                altered = {**new, "config.plist":new[compute.KEY]}
                with patch.object(compute,"PHYSICAL_TREE",compute.fingerprint(altered)), \
                        self.assertRaisesRegex(ValueError,"executable"):
                    compute.transition(target,previous,altered,source,backup,noop,noop)
                source.write_bytes(b"changed")
                with self.assertRaisesRegex(ValueError,"source or fallback"):
                    compute.transition(*args,noop,noop)
                self.assertEqual(compute.inventory(target),previous)

    def test_release_shapes_and_exact_manual_changes(self):
        original=copy.deepcopy(self.config)
        original["Kernel"]["Add"][0].update(ExecutablePath="Contents/MacOS/"+review.NEW,
                                           PlistPath="Contents/Info.plist", Comment="original")
        original["Misc"]["Serial"]={"Override":False,"Custom":{"BaudRate":115200}}
        original["Booter"]={"Quirks":{"EnableForAll":False}}
        original["ACPI"]["Quirks"]={"EnableForAll":False}
        for driver in original["UEFI"]["Drivers"]:
            driver["Comment"]="original"
        original["NVRAM"]["Add"][review.APPLE]["numeric"]=1
        schema=copy.deepcopy(original)
        target=review.manual_candidate(original)
        review.validate_shapes(schema,original,target)
        for path,value in (
            (("Misc","Boot","Timeout"),True),
            (("Misc","Boot","SkipCustomEntryCheck"),True),
            (("Misc","Serial","Override"),True),
            (("Misc","Serial","Custom","BaudRate"),9600),
            (("Booter","Quirks","EnableForAll"),True),
            (("ACPI","Quirks","EnableForAll"),0),
            (("UEFI","Drivers",-1,"Enabled"),0),
            (("UEFI","Drivers",-1,"Path"),"unreviewed.efi"),
            (("Kernel","Add",0,"Enabled"),False),
            (("NVRAM","Add",review.APPLE,"numeric"),True),
            (("DeviceProperties","Add",review.GPU,review.TRIAL),True)):
            candidate=copy.deepcopy(target)
            item=candidate
            for key in path[:-1]:
                item=item[key]
            item[path[-1]]=value
            with self.subTest(path=path),self.assertRaises(ValueError):
                review.validate_shapes(schema,original,candidate)
        for area in ("ACPI","Booter"):
            changed=copy.deepcopy(original)
            changed[area]["Quirks"]["EnableForAll"]=True
            with self.assertRaises(ValueError):
                review.validate_shapes(schema,changed,review.manual_candidate(changed))
        altered=copy.deepcopy(target)
        altered["UEFI"]["Drivers"].append(dict(altered["UEFI"]["Drivers"][1]))
        with self.assertRaises(ValueError):
            review.validate_shapes(schema,original,altered)

    def test_guest_strips_hardware_and_uses_the_candidate_policy(self):
        sample = copy.deepcopy(self.config)
        for name in ("ACPI", "Booter"):
            sample[name] = {"Quirks": {"EnableForAll": False}}
        sample["Misc"]["Boot"]["SkipCustomEntryCheck"] = True
        sample["Misc"]["Debug"] = {}
        sample["PlatformInfo"] = {}
        sample["UEFI"]["Drivers"].append({"Path": "PrivateDriver.efi"})
        for emulate in (False, True):
            result = plistlib.loads(vm.profile(plistlib.dumps(sample), emulate))
            nv = result["NVRAM"]
            self.assertEqual(nv["Add"], {review.APPLE: {"boot-args": "orchard-vm-test=1"}})
            self.assertEqual(nv["Delete"], {})
            self.assertEqual(nv["LegacySchema"], {})
            self.assertFalse(nv["WriteFlash"])
            self.assertEqual(result["Kernel"]["Add"], [])
            self.assertEqual(result["DeviceProperties"], {"Add": {}, "Delete": {}})
            self.assertFalse(result["PlatformInfo"]["UpdateNVRAM"])
            drivers = [(d["Path"], d["LoadEarly"]) for d in result["UEFI"]["Drivers"]]
            self.assertEqual(drivers, ([(review.VARIABLE, True)] if emulate else []) +
                             [("OpenRuntime.efi", emulate), ("After.efi", False)])
            host = plistlib.loads(vm.profile(plistlib.dumps(sample), emulate, daily_host=True))
            nv["Add"][review.APPLE]["boot-args"] = vm.INITIAL + " bt-transport-override=0"
            self.assertEqual(host, result)

    def test_binding_12_host_preserves_dma_and_refuses_imports_and_overrides(self):
        for suffix in (" bt-transport-override=0", " bt-transport-override=1", " dart=0", " dart=1"):
            target = copy.deepcopy(self.config)
            target["NVRAM"]["Add"][review.APPLE]["boot-args"] += suffix
            before = copy.deepcopy(target)
            with self.assertRaises(ValueError):
                review.configure_variables(target, daily_host=True)
            self.assertEqual(target, before)
        for key in ("Delete", "LegacySchema"):
            target = copy.deepcopy(self.config)
            target["NVRAM"][key] = {review.APPLE: ["boot-args"]}
            with self.assertRaises(ValueError):
                review.configure_variables(target, daily_host=True)
        with self.assertRaises(ValueError):
            vm.run(None, None, None, None, grub_dir=Path("not-used"), daily_host=True)

    def test_daily_host_configuration_scope(self):
        cfg = copy.deepcopy(self.config)
        cfg["Misc"]["Boot"]["LauncherOption"] = "Full"
        cfg["Misc"]["Security"]["AllowSetDefault"] = True
        cfg["Kernel"] = {"Add": [
            dict(BundlePath="USBPorts.kext", Enabled=True),
            dict(BundlePath="BlueToolFixup.kext", Enabled=True, Comment="V2.6.9")], "Force":[]}
        before = {host.CONFIG:"old", host.RUNTIME:"runtime", "camera":"keep", "wifi":"keep"}
        flow = {f"other{n}":str(n) for n in range(389)}
        flow.update({host.VARIABLE:"volatile", host.RUNTIME:"runtime",
                     host.bt.PLIST:hashlib.sha256(host.bt.payload(composite=True, host=True)).hexdigest()})
        guarded = before | {f"payload{n}":str(n) for n in range(403)}
        with (patch.object(host.mesh, "FLOW_TREE", host.work.fingerprint(flow)),
              patch.object(host.typing, "candidate") as typing):
            typing.return_value = (guarded, plistlib.dumps(cfg))
            self.assertRaises(ValueError, host.candidate, b"", before, flow)
            expected = copy.deepcopy(cfg)
            expected["Misc"]["Boot"]["LauncherOption"] = "Disabled"
            expected["Misc"]["Security"]["AllowSetDefault"] = False
            expected["Kernel"]["Add"][1]["Enabled"] = False
            expected = plistlib.loads(plistlib.dumps(expected))
            review.configure_variables(expected, daily_host=True)
            data = host.bt.extend(plistlib.dumps(expected, sort_keys=False), mesh=True)
            files = guarded | {host.CONFIG:hashlib.sha256(data).hexdigest(),
                               host.VARIABLE:flow[host.VARIABLE], host.bt.PLIST:flow[host.bt.PLIST]}
            with patch.object(host, "TREE", host.work.fingerprint(files)):
                result, encoded = host.candidate(b"", before, flow)
                self.assertEqual((result, encoded), (files, data))
                for extra in ({host.VARIABLE:"duplicate"}, {host.RUNTIME:"mixed"}, {host.bt.PLIST:"old"}):
                    self.assertRaises(ValueError, host.candidate, b"", before | extra, flow)
                self.assertRaises(ValueError, host.candidate, b"", before, flow | {host.VARIABLE:"new"})
                cfg["Kernel"]["Add"].append(cfg["Kernel"]["Add"][-1])
                typing.return_value = (guarded, plistlib.dumps(cfg))
                self.assertRaises(ValueError, host.candidate, b"", before, flow)

    def test_only_the_blank_template_accepts_the_synthetic_record(self):
        with self.assertRaises(ValueError):
            vm.seeded(bytes(540672))
        blank = bytes(100) + b"\xff" * 4096
        with patch.object(vm, "STORE", hashlib.sha256(blank).hexdigest()):
            after = vm.seeded(blank)
            self.assertEqual(len(after), len(blank))
            self.assertEqual(after[:100], blank[:100])
            self.assertEqual(after[160:180], "boot-args\0".encode("utf-16-le"))
            self.assertEqual(after[180:205], b"orchard-vm-test=1 dart=0\0")
            self.assertEqual(after[205:], blank[205:])
            self.assertTrue(vm.retained(after, len(blank)))
            for i in range(100,205):
                change = bytearray(after)
                change[i] ^= 1
                self.assertFalse(vm.retained(change, len(blank)))
            self.assertFalse(vm.retained(after[:-1], len(blank)))
            duplicate = after[:-len(vm.BOOT_NAME)] + vm.BOOT_NAME
            self.assertFalse(vm.retained(duplicate, len(blank)))
            with self.assertRaises(ValueError):
                vm.seeded(after)

    def test_guest_imports_only_the_pinned_ubuntu_loaders(self):
        samples = {"bootx64.efi": b"shim", "grubx64.efi": b"grub"}
        pins = {k:(len(v), hashlib.sha256(v).hexdigest()) for k,v in samples.items()}
        with tempfile.TemporaryDirectory() as d, patch.object(vm, "GRUB_FILES", pins):
            root = Path(d)
            for name, data in samples.items():
                (root / name).write_bytes(data)
            (root / "grub.cfg").write_bytes(b"host config must not enter the guest")
            expected = {"EFI/BOOT/" + k:v for k,v in samples.items()}
            self.assertEqual(vm.grub_files(root), expected)
            for name, data in samples.items():
                path = root / name
                for bad in (data[:-1], data + b"!", data[::-1]):
                    path.write_bytes(bad)
                    with self.subTest(name=name, bad=bad), self.assertRaises(ValueError):
                        vm.grub_files(root)
                path.unlink()
                with self.assertRaises(ValueError):
                    vm.grub_files(root)
                original = root / (name + ".original")
                original.write_bytes(data)
                path.symlink_to(original)
                with self.assertRaises(ValueError):
                    vm.grub_files(root)
                path.unlink()
                path.write_bytes(data)
            alias = root / "alias"
            alias.symlink_to(root, target_is_directory=True)
            with self.assertRaises(ValueError):
                vm.grub_files(alias)
            self.assertEqual(vm.grub_files(root), expected)

    def test_guest_cannot_pass_on_missing_exit_or_stale_observation(self):
        with tempfile.TemporaryDirectory() as d, patch.object(vm.subprocess, "run") as launch:
            work = Path(d)
            args = (Path("qemu"), Path("roms"), work)
            with self.assertRaises(ValueError):
                vm.guest(*args, work / "unexpected.img")
            launch.assert_not_called()
            old = work / "result.txt"
            old.write_bytes(b"after:new:ram\n")
            launch.return_value = subprocess.CompletedProcess([], 67)
            with self.assertRaises(ValueError):
                vm.guest(*args, work / "control.img")
            self.assertFalse(old.exists())
            command = launch.call_args.args[0]
            self.assertIn("pc,accel=tcg", command)
            self.assertEqual(command[command.index("-nic") + 1], "none")
            self.assertFalse(any("host_device" in str(arg) for arg in command))
            launch.side_effect = subprocess.TimeoutExpired("qemu", 45)
            with self.assertRaisesRegex(ValueError, "timed out"):
                vm.guest(*args, work / "emulated.img")

    def test_ambiguous_changes_rejected(self):
        for path, value in (
            (("NVRAM", "Delete"), {review.APPLE: ["boot-args"]}),
            (("NVRAM", "LegacySchema"), {review.APPLE: ["*"]}),
            (("NVRAM", "Add", review.APPLE, "boot-args"), "dart=0 dart=1"),
            (("NVRAM", "Add", review.APPLE, "boot-args"), "-v"),
            (("Misc", "Boot", "Timeout"), 0),
            (("Misc", "Security", "AllowSetDefault"), True),
            (("Kernel", "Add", 0, "MaxKernel"), "24.99.99"),
            (("Kernel", "Quirks", "DisableIoMapperMapping"), True),
            (("DeviceProperties", "Add", review.GPU, review.OPT_IN), True),
            (("UEFI", "Quirks", "RequestBootVarRouting"), False),
            (("UEFI", "Quirks", "ForceOcWriteFlash"), True),
            (("UEFI", "Drivers", 0, "LoadEarly"), True),
            (("UEFI", "Drivers", 1, "Path"), "OpenRuntime.efi"),
        ):
            bad = copy.deepcopy(self.config)
            obj = bad
            for step in path[:-1]:
                obj = obj[step]
            obj[path[-1]] = value
            with self.subTest(path=path), self.assertRaises(ValueError):
                review.candidate(bad)

    def test_projection_is_separate_and_narrow(self):
        source=copy.deepcopy(self.config)
        source["ACPI"]["Quirks"]={"EnableForAll":False}
        source["Booter"]={"Quirks":{"EnableForAll":False}}
        key="csr-active-config"
        source["NVRAM"]["Add"][review.APPLE][key]=b"xy"
        candidate=review.candidate(source)
        copy_for_check=review.stock_projection(candidate,b"xy")
        self.assertNotIn(key,copy_for_check["NVRAM"]["Add"][review.APPLE])
        self.assertEqual(candidate["NVRAM"]["Add"][review.APPLE][key],b"xy")
        self.assertEqual(copy_for_check["Kernel"],candidate["Kernel"])
        self.assertEqual(copy_for_check["NVRAM"]["Add"][review.APPLE]["other"],b"keep")
        for group in ("ACPI","Booter"):
            with patch.dict(candidate[group]["Quirks"],EnableForAll=True),self.assertRaises(ValueError):
                review.stock_projection(candidate,b"xy")
        with self.assertRaises(ValueError):
            review.stock_projection(candidate,b"xz")
        with tempfile.TemporaryDirectory() as tmp,patch.object(review,"validate_pair") as check:
            root=Path(tmp)
            a,b=root/"a.plist",root/"b.plist"
            a.write_bytes(plistlib.dumps(source))
            b.write_bytes(plistlib.dumps(candidate))
            for original_ok, projected_ok in ((False,True),(True,False),(True,True)):
                check.reset_mock()
                check.side_effect=[dict(no_additional_validation_errors=original_ok),
                                   dict(fully_validated=projected_ok)]
                if original_ok and projected_ok:
                    review.validate_review(a,b)
                else:
                    with self.assertRaises(ValueError):
                        review.validate_review(a,b)
                self.assertEqual(check.call_count,1+int(original_ok))
                self.assertEqual(set(root.iterdir()),{a,b})
                self.assertEqual(plistlib.loads(a.read_bytes()),source)
                self.assertEqual(plistlib.loads(b.read_bytes()),candidate)

    def test_missing_driver_rejected_before_parsing_archive(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            archive = root/"fake"
            archive.write_bytes(b"test")
            (root/"Drivers").mkdir()
            with patch.object(review, "ARCHIVE_SIZE", 4), \
                    patch.object(review, "ARCHIVE_HASH", hashlib.sha256(b"test").hexdigest()), \
                    self.assertRaisesRegex(ValueError, "inventory"):
                review.release(archive, root)
