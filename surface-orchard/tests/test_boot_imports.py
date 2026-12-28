from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import Mock, patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]/"tools"))
import boot_imports as boot
import gp106_imports as gpu
import stage_battery_core as battery


class BootImportTests(unittest.TestCase):
    def test_diagnostic_word_extends_only_audit_imports(self):
        pci = "com.apple.iokit.IOPCIFamily"
        table = {s:pci for s in gpu.CONFIG_READS | {"_metadata"}}
        table[gpu.ACK_SYMBOL] = "com.apple.kpi.iokit"
        for lib, count in zip(("iokit","libkern","mach","bsd"), gpu.AUDIT[2]):
            for i in range(count-(lib=="iokit")):
                table[f"_{lib}{i}"] = "com.apple.kpi."+lib
        self.assertEqual(len(table), 326)
        previous = gpu.sha256("\n".join(sorted(table)).encode("ascii")).hexdigest()
        with tempfile.TemporaryDirectory() as tmp, patch.object(gpu, "AUDIT_IMPORTS", previous), \
                patch.object(gpu, "digest", return_value=gpu.WORD_OBJECT), patch.object(gpu, "nm") as nm, \
                patch.object(gpu, "reference_report") as report:
            obj = Path(tmp).resolve()/"WordReview.o"
            obj.touch()
            for other in ("__ZN11IOPCIDevice21extendedConfigWrite32Eyj", gpu.LEAD_SYMBOL, "_writer"):
                nm.return_value = set(table) | {other}
                self.assertRaisesRegex(ValueError, "imports", gpu.verify_word, obj)
            nm.return_value = set(table)-{"_metadata"} | {gpu.WORD_WRITE, "_alternate"}
            self.assertRaisesRegex(ValueError, "imports", gpu.verify_word, obj, build=True)
            table[gpu.WORD_WRITE] = pci
            nm.return_value = set(table)
            gpu.verify_word(obj, build=True)
            report.assert_not_called()
            def resolve():
                report.return_value = "\n".join(
                    f"{s} in {boot.KERNEL}: {lib} ({boot.VERSIONS[lib]})" for s,lib in table.items())
                gpu.verify_word(obj)
            resolve()
            table[gpu.WORD_WRITE],table["_iokit0"] = table["_iokit0"],pci
            self.assertRaisesRegex(ValueError, "providers", resolve)

    def test_pmu_port_requires_read_only_config_and_no_dma_commands(self):
        owners = gpu.PMU_PORT_IMPORTS
        self.assertEqual(14, len(owners))
        self.assertEqual(gpu.CONFIG_READS, {s for s, v in owners.items()
                                          if v == "com.apple.iokit.IOPCIFamily"})
        self.assertFalse(any("DMA" in s for s in owners))
        self.assertFalse({gpu.LEAD_SYMBOL, gpu.ACK_SYMBOL} & set(owners))
        for symbol in ("__ZN8IOMapper7gSystemE", "__ZN8IOMapper9metaClassE"):
            self.assertEqual("com.apple.kpi.iokit", owners[symbol])
        self.check_exact_providers("PmuPortTrace.o", gpu.PMU_PORT_OBJECT,
                                   gpu.verify_pmu_port, owners, "_kernel_task")

    def test_power_visit_rejects_replaced_import_and_swapped_inherited_owners(self):
        owners = {n: v for n, v in gpu.PMU_PORT_IMPORTS.items() if n not in ("___bzero", "_memcpy")}
        owners[gpu.ACK_SYMBOL] = "com.apple.kpi.iokit"
        owners["_IOSleep"] = "com.apple.kpi.iokit"
        for lib, count in (("iokit", 241), ("libkern", 61)):
            name = "com.apple.kpi." + lib
            missing = count - list(owners.values()).count(name)
            owners.update({f"_{lib}{i}": name for i in range(missing)})
        self.assertEqual(len(owners), 308)
        names = "\n".join(sorted(owners))
        pairs = "\n".join(n + " " + owners[n] for n in sorted(owners))
        with patch.object(gpu, "POWER_VISIT_NAMES", gpu.sha256(names.encode()).hexdigest()), \
             patch.object(gpu, "POWER_VISIT_PROVIDERS", gpu.sha256(pairs.encode()).hexdigest()):
            self.check_exact_providers("PowerVisitDriver.o", gpu.POWER_VISIT_OBJECT,
                                       gpu.verify_power_visit, owners, "_iokit0", "_libkern0")
            with tempfile.TemporaryDirectory() as tmp, patch.object(gpu, "nm") as imports, \
                 patch.object(gpu, "digest", return_value=gpu.POWER_VISIT_OBJECT):
                obj = Path(tmp).resolve()/"PowerVisitDriver.o"
                obj.touch()
                imports.return_value = set(owners) - {"_iokit0"} | {"_Unexpected"}
                self.assertRaisesRegex(ValueError, "Changed power visit imports",
                                       gpu.verify_power_visit, obj, build=True)

    def test_pmu_host_adds_only_simple_lock_and_delay(self):
        owners = gpu.PMU_HOST_IMPORTS
        self.assertEqual(17, len(owners))
        self.assertEqual({**gpu.PMU_PORT_IMPORTS,
                          "_IODelay": "com.apple.kpi.iokit",
                          "_IOSimpleLockLock": "com.apple.kpi.iokit",
                          "_IOSimpleLockUnlock": "com.apple.kpi.iokit"}, owners)
        self.assertNotEqual(gpu.PMU_PORT_OBJECT, gpu.PMU_HOST_OBJECT)
        self.check_exact_providers("PmuHostTrace.o", gpu.PMU_HOST_OBJECT,
                                   gpu.verify_pmu_host, owners, "_IOSimpleLockLock")

    def test_pmu_poll_requires_distinct_worker_without_new_providers(self):
        self.assertNotIn(gpu.PMU_POLL_OBJECT, (gpu.PMU_PORT_OBJECT, gpu.PMU_HOST_OBJECT))
        self.check_exact_providers("PmuPollTrace.o", gpu.PMU_POLL_OBJECT,
                                   gpu.verify_pmu_poll, gpu.PMU_HOST_IMPORTS, "_IODelay")

    def test_pmu_cold_start_adds_only_command_width_write_and_sleepable_lock(self):
        owners = gpu.PMU_DECODE_IMPORTS
        write = "__ZN11IOPCIDevice21extendedConfigWrite16Eyt"
        self.assertNotIn(gpu.PMU_DECODE_OBJECT, (gpu.PMU_PORT_OBJECT, gpu.PMU_HOST_OBJECT, gpu.PMU_POLL_OBJECT))
        self.assertEqual({**gpu.PMU_HOST_IMPORTS, write: "com.apple.iokit.IOPCIFamily",
                          "_IOLockLock": "com.apple.kpi.iokit", "_IOLockUnlock": "com.apple.kpi.iokit"}, owners)
        self.assertFalse({gpu.LEAD_SYMBOL, gpu.ACK_SYMBOL} & set(owners))
        self.assertFalse(any("DMA" in s for s in owners))
        self.check_exact_providers("PmuDecodeTrace.o", gpu.PMU_DECODE_OBJECT,
                                   gpu.verify_pmu_decode, owners, write)

    def test_pmu_post_survey_adds_registry_identity_and_stack_protection(self):
        owners = gpu.PMU_POST_IMPORTS
        self.assertNotIn(gpu.PMU_POST_OBJECT, (gpu.PMU_PORT_OBJECT, gpu.PMU_HOST_OBJECT,
                                               gpu.PMU_POLL_OBJECT, gpu.PMU_DECODE_OBJECT))
        self.assertEqual({**gpu.PMU_DECODE_IMPORTS,
                          gpu.ENTRY_SYMBOL: "com.apple.kpi.iokit",
                          "___stack_chk_fail": "com.apple.kpi.libkern",
                          "___stack_chk_guard": "com.apple.kpi.libkern"}, owners)
        self.assertFalse(any("DMA" in s for s in owners))
        self.check_exact_providers("PmuPostTrace.o", gpu.PMU_POST_OBJECT,
                                   gpu.verify_pmu_post, owners, gpu.ENTRY_SYMBOL)

    def test_initial_route_survey_needs_comparison_but_no_dma(self):
        owners = gpu.PMU_ROUTES_IMPORTS
        self.assertNotIn(gpu.PMU_ROUTES_OBJECT, (gpu.PMU_POST_OBJECT, gpu.COLD_JOB_OBJECT, gpu.QUEUE_OBJECT))
        self.assertEqual({**gpu.PMU_POST_IMPORTS, "_memcmp": "com.apple.kpi.libkern"}, owners)
        self.assertFalse(any("DMA" in name for name in owners))
        self.check_exact_providers("PmuRoutesTrace.o", gpu.PMU_ROUTES_OBJECT,
                                   gpu.verify_pmu_routes, owners, gpu.ENTRY_SYMBOL)

    def test_cold_copy_combines_full_import_maps_not_partial_counts(self):
        owners = gpu.COLD_COPY_IMPORTS
        self.assertEqual(31, len(owners))
        self.assertNotIn(gpu.COLD_COPY_OBJECT, (gpu.PMU_POST_OBJECT, gpu.COPY_OBJECT, gpu.QUEUE_OBJECT))
        self.assertEqual({**gpu.PMU_POST_IMPORTS, **gpu.QUEUE_IMPORTS,
                          gpu.ACK_SYMBOL: "com.apple.kpi.iokit"}, owners)
        self.assertNotIn(gpu.LEAD_SYMBOL, owners)
        self.assertFalse(any("ConfigWrite32" in name for name in owners))
        self.check_exact_providers("ColdCopy.o", gpu.COLD_COPY_OBJECT,
                                   gpu.verify_cold_copy, owners, "__ZN11IOPCIDevice21extendedConfigWrite16Eyt")

    def test_cold_job_uses_same_providers_but_its_own_worker(self):
        self.assertNotIn(gpu.COLD_JOB_OBJECT, (gpu.COLD_COPY_OBJECT, gpu.PMU_POST_OBJECT, gpu.COPY_OBJECT))
        self.check_exact_providers("ColdJob.o", gpu.COLD_JOB_OBJECT, gpu.verify_cold_job,
                                   gpu.COLD_COPY_IMPORTS, gpu.ACK_SYMBOL)

    def test_cold_owner_keeps_exact_bank_imports_and_a_distinct_pin(self):
        expected = gpu.COLD_COPY_IMPORTS | {
            "_SHA256_"+op: "com.apple.kpi.libkern" for op in ("Init", "Update", "Final")
        }
        self.assertEqual(expected, gpu.COLD_BANK_IMPORTS)
        self.assertNotIn(gpu.COLD_OPEN_OBJECT, (gpu.COLD_BANK_OBJECT, gpu.COLD_JOB_OBJECT))
        for name, pin, verify in (("ColdBank.o", gpu.COLD_BANK_OBJECT, gpu.verify_cold_bank),
                                  ("ColdOpen.o", gpu.COLD_OPEN_OBJECT, gpu.verify_cold_open)):
            with self.subTest(name=name):
                self.check_exact_providers(name, pin, verify, expected, gpu.ACK_SYMBOL)

    def test_cold_watch_only_adds_interest_registration_and_removal(self):
        register = "__ZN9IOService24registerInterestedDriverEPS_"
        remove = "__ZN9IOService26deRegisterInterestedDriverEPS_"
        owners = gpu.COLD_WATCH_IMPORTS
        self.assertNotEqual(gpu.COLD_OPEN_OBJECT, gpu.COLD_WATCH_OBJECT)
        self.assertEqual(36, len(owners))
        self.assertEqual({**gpu.COLD_BANK_IMPORTS, register: "com.apple.kpi.iokit",
                          remove: "com.apple.kpi.iokit"}, owners)
        self.check_exact_providers("ColdWatch.o", gpu.COLD_WATCH_OBJECT,
                                   gpu.verify_cold_watch, owners, register)

    def test_service_pins_inherited_names_and_dispatch_provider(self):
        dispatch = "__ZN9IOService8DispatchE5IORPC"
        additions = {f"__ZN9IOService{i}": "com.apple.kpi.iokit" for i in range(232)}
        additions.update({f"__ZN8OSObject{i}": "com.apple.kpi.libkern" for i in range(53)})
        additions[dispatch] = "com.apple.kpi.libkern"
        fingerprint = gpu.sha256("\n".join(sorted(additions)).encode("ascii")).hexdigest()
        owners = gpu.COLD_WATCH_IMPORTS | additions
        self.assertEqual(322, len(owners))
        self.assertNotEqual(gpu.COLD_WATCH_OBJECT, gpu.COLD_SERVICE_OBJECT)
        self.assertNotIn(gpu.COLD_SURFACE_OBJECT, (gpu.COLD_WATCH_OBJECT, gpu.COLD_SERVICE_OBJECT))
        with patch.object(gpu, "COLD_SERVICE_ADDITIONS", fingerprint):
            self.check_exact_providers("ColdServiceDriver.o", gpu.COLD_SERVICE_OBJECT,
                                       gpu.verify_cold_service, owners, "__ZN9IOService0", dispatch)
            self.check_exact_providers("ColdSurfaceDriver.o", gpu.COLD_SURFACE_OBJECT,
                                       gpu.verify_cold_surface, owners, "__ZN9IOService0", dispatch)

    def test_queue_controller_requires_both_mappers_and_exact_dma_providers(self):
        for name,expected,check in (("Queue", gpu.QUEUE_OBJECT, gpu.verify_queue),
                                    ("Training", gpu.TRAINING_OBJECT, gpu.verify_training),
                                    ("Upload", gpu.UPLOAD_OBJECT, gpu.verify_upload)):
            with self.subTest(name=name):
                self.check_queue_providers(name, expected, check)

    def check_queue_providers(self, name, expected, check):
        owners = gpu.QUEUE_IMPORTS
        self.assertEqual(15, len(owners))
        self.assertEqual("com.apple.kpi.mach", owners["_kernel_task"])
        self.assertEqual("com.apple.kpi.iokit", owners["__ZN8IOMapper7gSystemE"])
        self.assertFalse(set(owners) & (gpu.CONFIG_READS | {gpu.LEAD_SYMBOL, gpu.ACK_SYMBOL}))
        self.check_exact_providers(f"{name}WindowTrace.o", expected, check, owners, "_IOFree")

    def check_exact_providers(self, filename, expected, check, owners, first, second="_memcpy"):
        def report(table):
            return "\n".join(f"{n} in {boot.KERNEL}: {owner} ({boot.VERSIONS[owner]})"
                             for n, owner in table.items())

        with tempfile.TemporaryDirectory() as temp, patch.object(gpu, "nm") as names, \
                patch.object(gpu, "reference_report") as probe, patch.object(gpu, "digest") as digest:
            obj = Path(temp).resolve()/filename
            obj.touch()
            wrong = obj.with_name("OtherTrace.o")
            wrong.touch()
            digest.return_value = expected
            self.assertRaisesRegex(ValueError, "reviewed", check, wrong)
            digest.return_value = gpu.BOUND_OBJECT
            self.assertRaisesRegex(ValueError, "reviewed", check, obj)
            names.assert_not_called()
            digest.return_value = expected
            unexpected = gpu.LEAD_SYMBOL if gpu.LEAD_SYMBOL not in owners else "_IOUnreviewed"
            for n in owners:
                names.return_value = set(owners) - {n} | {unexpected}
                self.assertRaisesRegex(ValueError, "imports", check, obj)
            probe.assert_not_called()
            names.return_value = set(owners)
            swapped = owners.copy()
            self.assertNotEqual(owners[first], owners[second])
            swapped[first], swapped[second] = owners[second], owners[first]
            probe.return_value = report(swapped)
            self.assertRaisesRegex(ValueError, "providers", check, obj)
            probe.return_value = report(owners)
            check(obj)
            digest.side_effect = [expected, "0"*64]
            self.assertRaisesRegex(ValueError, "changed", check, obj)

    def test_falcon_controller_requires_exact_memory_and_stack_helpers(self):
        imports = {"___bzero", "___stack_chk_guard", "___stack_chk_fail", "_memcpy", "_memcmp"}
        lib = "com.apple.kpi.libkern"
        with tempfile.TemporaryDirectory() as temp, patch.object(gpu, "nm") as names, \
                patch.object(gpu, "reference_report") as probe, patch.object(gpu, "digest") as digest:
            obj = Path(temp).resolve()/"FalconBootTrace.o"
            obj.touch()
            digest.return_value = gpu.ACR_OBJECT
            self.assertRaisesRegex(ValueError, "reviewed", gpu.verify_falcon, obj)
            names.assert_not_called()
            digest.return_value = gpu.FALCON_OBJECT
            for extra in (gpu.LEAD_SYMBOL, gpu.ENTRY_SYMBOL, gpu.ACK_SYMBOL, *gpu.CONFIG_READS):
                names.return_value = imports - {"_memcmp"} | {extra}
                self.assertRaisesRegex(ValueError, "imports", gpu.verify_falcon, obj)
            probe.assert_not_called()
            names.return_value = imports
            probe.return_value = "\n".join(
                f"{n} in {boot.KERNEL}: {lib} ({boot.VERSIONS[lib]})" for n in imports)
            gpu.verify_falcon(obj)
            digest.side_effect = [gpu.FALCON_OBJECT, "0"*64]
            self.assertRaisesRegex(ValueError, "changed", gpu.verify_falcon, obj)
            digest.side_effect = None
            self.assertRaisesRegex(ValueError, "Choose one", gpu.verify_falcon, obj, mode="copy")
            for mode, label, pin in (("falcon-window", "Falcon", gpu.WINDOW_OBJECT),
                                     ("graphics-window", "Graphics", gpu.GRAPHICS_OBJECT),
                                     ("bound-window", "Bound", gpu.BOUND_OBJECT)):
                view = obj.with_name(label+"WindowTrace.o")
                view.touch()
                self.assertRaisesRegex(ValueError, "reviewed", gpu.verify_falcon, view, mode=mode)
                digest.return_value = pin
                for other in gpu.CONTROLLER_OBJECTS:
                    if other!=mode:
                        self.assertRaisesRegex(ValueError, "reviewed", gpu.verify_falcon, view, mode=other)
                names.return_value = imports
                gpu.verify_falcon(view, mode=mode)
                names.return_value = imports - {"_memcpy"} | {gpu.LEAD_SYMBOL}
                self.assertRaisesRegex(ValueError, "imports", gpu.verify_falcon, view, mode=mode)

    def test_firmware_preflight_cannot_inherit_copy_powers(self):
        owners = {f"_ref_{k}_{i}": owner for k, (owner, count) in enumerate(gpu.ACR_PROVIDERS.items())
                  for i in range(count)}
        for i, n in enumerate(sorted(gpu.CONFIG_READS)):
            owners[n] = owners.pop(f"_ref_3_{i}")
        owners[gpu.ENTRY_SYMBOL] = owners.pop("_ref_0_1")

        def report(table):
            return "\n".join(f"{n} in {boot.KERNEL}: {owner} ({boot.VERSIONS[owner]})"
                             for n, owner in table.items())

        with tempfile.TemporaryDirectory() as temp, patch.object(gpu, "nm") as names, \
                patch.object(gpu, "reference_report") as probe, patch.object(gpu, "digest") as digest:
            obj = Path(temp).resolve()/"AcrPreflight.o"
            obj.touch()
            digest.return_value = gpu.COPY_OBJECT
            self.assertRaisesRegex(ValueError, "reviewed", gpu.verify_acr, obj)
            names.assert_not_called()
            digest.return_value = gpu.ACR_OBJECT
            for n in gpu.CONFIG_READS | {gpu.ENTRY_SYMBOL}:
                names.return_value = set(owners) - {n} | {"_other"}
                self.assertRaisesRegex(ValueError, "imports", gpu.verify_acr, obj)
            for n in (gpu.LEAD_SYMBOL, gpu.ACK_SYMBOL):
                names.return_value = set(owners) - {"_ref_0_0"} | {n}
                self.assertRaisesRegex(ValueError, "imports", gpu.verify_acr, obj)
            probe.assert_not_called()
            names.return_value = set(owners)
            for n in gpu.CONFIG_READS:
                swapped = owners.copy()
                swapped["_ref_0_0"], swapped[n] = owners[n], owners["_ref_0_0"]
                probe.return_value = report(swapped)
                self.assertRaisesRegex(ValueError, "providers", gpu.verify_acr, obj)
            probe.return_value = report(owners)
            gpu.verify_acr(obj)
            digest.side_effect = [gpu.ACR_OBJECT, "0"*64]
            self.assertRaisesRegex(ValueError, "changed", gpu.verify_acr, obj)

    def test_copy_object_and_lead_provider_are_pinned(self):
        owners = {f"_ref_{k}_{i}": owner for k, (owner, count) in enumerate(gpu.COPY_PROVIDERS.items())
                  for i in range(count)}
        owners[gpu.LEAD_SYMBOL] = owners.pop("_ref_3_0")
        owners[gpu.ENTRY_SYMBOL] = owners.pop("_ref_0_1")
        owners[gpu.ACK_SYMBOL] = owners.pop("_ref_0_2")

        def report(table):
            return "\n".join(f"{n} in {boot.KERNEL}: {owner} ({boot.VERSIONS[owner]})"
                             for n, owner in table.items())

        with tempfile.TemporaryDirectory() as temp, patch.object(gpu, "nm") as names, \
                patch.object(gpu, "reference_report") as probe, patch.object(gpu, "digest") as digest:
            obj = Path(temp).resolve()/"CopyPreflight.o"
            obj.touch()
            digest.return_value = "0"*64
            self.assertRaisesRegex(ValueError, "reviewed", gpu.verify_copy, obj)
            names.assert_not_called()
            digest.return_value = gpu.COPY_OBJECT
            for symbol in (gpu.LEAD_SYMBOL, gpu.ENTRY_SYMBOL, gpu.ACK_SYMBOL):
                names.return_value = set(owners) - {symbol} | {"_other"}
                self.assertRaisesRegex(ValueError, "imports", gpu.verify_copy, obj)
            probe.assert_not_called()
            names.return_value = set(owners)
            probe.return_value = report(owners)
            gpu.verify_copy(obj)
            self.assertEqual(probe.call_args.args[0], set(owners))
            swapped = owners.copy()
            swapped["_ref_0_0"], swapped[gpu.LEAD_SYMBOL] = owners[gpu.LEAD_SYMBOL], owners["_ref_0_0"]
            probe.return_value = report(swapped)
            self.assertRaisesRegex(ValueError, "providers", gpu.verify_copy, obj)
            for symbol in (gpu.ENTRY_SYMBOL, gpu.ACK_SYMBOL):
                swapped = owners.copy()
                swapped["_ref_1_0"], swapped[symbol] = owners[symbol], owners["_ref_1_0"]
                probe.return_value = report(swapped)
                self.assertRaisesRegex(ValueError, "providers", gpu.verify_copy, obj)
            probe.return_value = report(owners)
            digest.side_effect = [gpu.COPY_OBJECT, "0"*64]
            self.assertRaisesRegex(ValueError, "changed", gpu.verify_copy, obj)

    def test_build_qualification_pin_is_mode_specific_without_local_boot_collection(self):
        name="OrchardGP106Qualification"
        modes={"qualification":gpu.BUILDS[name],"capacity":gpu.CAPACITY,
               "inventory":gpu.INVENTORY,"board":gpu.BOARD,"paths":gpu.PATHS,"drain":gpu.DRAIN,
               "lease":gpu.LEASE,"host-survey":gpu.HOST_SURVEY,"sizing":gpu.SIZING,
               "pmu":gpu.PMU,"audit":gpu.AUDIT,"pace":gpu.PACE,"owner":gpu.OWNER,"mirror":gpu.MIRROR,"span":gpu.SPAN,"proof":gpu.PROOF,"step":gpu.STEP,"bridge":gpu.BRIDGE}
        with tempfile.TemporaryDirectory() as temp, patch.object(gpu,"resolve") as resolve:
            bundle=Path(temp).resolve()/(name+".kext")
            bundle.mkdir()
            for expected,(info,code,_) in modes.items():
                files={"Contents/Info.plist":info,"Contents/MacOS/"+name:code}
                with patch.object(gpu,"inventory",return_value=files):
                    gpu.check_build(expected,bundle)
                    for mode in (*modes,"other"):
                        if mode!=expected:
                            self.assertRaises(ValueError,gpu.check_build,mode,bundle)
                    files["Contents/MacOS/"+name]="0"*64
                    self.assertRaises(ValueError,gpu.check_build,expected,bundle)
            resolve.assert_not_called()

    def test_host_build_reports_cannot_cross_over(self):
        import orchard_setup
        name="OrchardGP106Qualification"
        with tempfile.TemporaryDirectory() as temp, patch.object(gpu,"resolve") as resolve:
            bundle=Path(temp).resolve()/(name+".kext")
            bundle.mkdir()
            for flag,pins in (("--host-survey",gpu.HOST_SURVEY),("--sizing",gpu.SIZING),
                              ("--pmu",gpu.PMU),("--audit",gpu.AUDIT),("--pace",gpu.PACE),("--owner",gpu.OWNER),
                              ("--mirror",gpu.MIRROR),("--span",gpu.SPAN),("--proof",gpu.PROOF),("--step",gpu.STEP),("--bridge",gpu.BRIDGE)):
                info,code,counts=pins
                providers={str(i)+key:"com.apple.kpi."+key for key,n in zip(
                    ("iokit","libkern","mach","bsd"),counts) for i in range(n)}
                resolve.return_value=providers|{str(i):"com.apple.iokit.IOPCIFamily" for i in range(4)}
                files={"Contents/Info.plist":info,"Contents/MacOS/"+name:code}
                with patch.object(gpu,"inventory",return_value=files):
                    resolve.reset_mock()
                    for mode in ("--host-survey","--sizing","--pmu","--audit","--pace","--owner","--mirror","--span","--proof","--step","--lease"):
                        if mode!=flag:
                            self.assertRaises(ValueError,orchard_setup.main,["verify-gpu",mode,str(bundle)])
                    self.assertRaises(ValueError,gpu.verify,bundle,host_survey=True,sizing=True)
                    resolve.assert_not_called()
                    self.assertEqual(orchard_setup.main(["verify-gpu",flag,str(bundle)]),0)
                    resolve.assert_called_once_with(bundle)

    def test_gpu_requires_exact_bundle_before_and_after_resolution(self):
        import orchard_setup
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp).resolve()
            name = "OrchardGP106Identity"
            bundle = root/(name+".kext")
            bundle.mkdir()
            info, code, counts = gpu.BUILDS[name]
            files = {"Contents/Info.plist":info, "Contents/MacOS/"+name:code}
            with patch.object(gpu, "resolve") as resolve:
                for bad in (root, bundle, root/"renamed.kext"):
                    with self.assertRaises(ValueError):
                        gpu.verify(bad)
                link = root/"link"
                link.symlink_to(root, target_is_directory=True)
                with self.assertRaises(ValueError):
                    gpu.verify(link/bundle.name)
                resolve.assert_not_called()
                providers = {str(i)+key: "com.apple.kpi."+key for key, n in zip(
                    ("iokit", "libkern", "mach", "bsd"), counts) for i in range(n)}
                providers.update({str(i):"com.apple.iokit.IOPCIFamily" for i in range(4)})
                resolve.return_value = providers
                with patch.object(gpu, "inventory", return_value=files):
                    self.assertEqual(orchard_setup.main(["verify-gpu", str(bundle)]), 0)
                    resolve.assert_called_once_with(bundle)
                    resolve.return_value = providers | {"0":"com.apple.kpi.iokit"}
                    with self.assertRaisesRegex(ValueError, "providers"):
                        gpu.verify(bundle)
                resolve.return_value = providers
                with patch.object(gpu, "inventory", side_effect=[files, files | {"Contents/Info.plist":"changed"}]):
                    with self.assertRaisesRegex(ValueError, "changed"):
                        gpu.verify(bundle)

    def test_capacity_binary_requires_explicit_opt_in(self):
        import orchard_setup
        name="OrchardGP106Qualification"
        with tempfile.TemporaryDirectory() as temp, patch.object(gpu,"resolve") as resolve:
            root=Path(temp).resolve()
            bundle=root/(name+".kext")
            bundle.mkdir()
            info,code,counts=gpu.CAPACITY
            files={"Contents/Info.plist":info,"Contents/MacOS/"+name:code}
            with patch.object(gpu,"inventory",return_value=files):
                with self.assertRaisesRegex(ValueError,"differs"):
                    gpu.verify(bundle)
                resolve.assert_not_called()
                providers = {str(i)+key:"com.apple.kpi."+key for key,n in zip(
                    ("iokit","libkern","mach","bsd"),counts) for i in range(n)}
                resolve.return_value=providers|{str(i):"com.apple.iokit.IOPCIFamily" for i in range(4)}
                self.assertEqual(orchard_setup.main(["verify-gpu","--capacity",str(bundle)]),0)
                resolve.assert_called_once_with(bundle)
                files["Contents/MacOS/"+name]=gpu.BUILDS[name][1]
                with self.assertRaisesRegex(ValueError,"differs"):
                    gpu.verify(bundle,capacity=True)
                resolve.assert_called_once_with(bundle)
                files["Contents/MacOS/"+name]=gpu.INVENTORY[1]
                for mode in ({},{"capacity":True},{"capacity":True,"survey":True}):
                    with self.assertRaises(ValueError):
                        gpu.verify(bundle,**mode)
                resolve.assert_called_once_with(bundle)
                self.assertEqual(orchard_setup.main(["verify-gpu","--inventory",str(bundle)]),0)
                self.assertEqual(resolve.call_count,2)

    def test_board_binary_and_extra_marker_must_both_match(self):
        import orchard_setup
        name="OrchardGP106Qualification"
        files={"Contents/Info.plist":gpu.INVENTORY[0],"Contents/MacOS/"+name:gpu.INVENTORY[1]}
        with tempfile.TemporaryDirectory() as temp, patch.object(gpu,"resolve") as resolve, \
                patch.object(gpu,"inventory",return_value=files):
            bundle=Path(temp).resolve()/(name+".kext")
            bundle.mkdir()
            with self.assertRaisesRegex(ValueError,"differs"):
                gpu.verify(bundle,board=True)
            info,code,counts=gpu.BOARD
            files["Contents/MacOS/"+name]=code
            with self.assertRaisesRegex(ValueError,"differs"):
                gpu.verify(bundle,board=True)
            files["Contents/Info.plist"]=info
            for mode in ({},{"capacity":True},{"survey":True},{"board":True,"survey":True},
                         {"board":True,"capacity":True}):
                with self.assertRaises(ValueError):
                    gpu.verify(bundle,**mode)
            resolve.assert_not_called()
            with self.assertRaisesRegex(ValueError,"providers"):
                gpu.verify(bundle,board=True)
            providers={str(i)+key:"com.apple.kpi."+key for key,n in zip(
                ("iokit","libkern","mach","bsd"),counts) for i in range(n)}
            resolve.return_value=providers|{str(i):"com.apple.iokit.IOPCIFamily" for i in range(4)}
            self.assertEqual(orchard_setup.main(["verify-gpu","--board",str(bundle)]),0)
            self.assertEqual(resolve.call_count,2)

    def test_boot_collection_only_exact_version_owner_and_coverage(self):
        def line(name, owner, version="24.6.0"):
            return f"\t\t{name} in {boot.KERNEL}: {owner} ({version})"
        expected = {"_read": "com.apple.kpi.iokit", "_time": "com.apple.kpi.mach"}
        required, declared = set(expected), set(expected.values())
        a, b = (line(n, owner) for n, owner in expected.items())
        text = f"For arch x86_64:\n{a}\n{b}\n"
        self.assertEqual(boot.check(text, required, declared), expected)
        for bad in (a, b, text+a, text+line("_extra", expected["_time"]), text.replace("24.6.0", "24.6.1"),
                    text.replace("BootKernel", "SystemKernel"), text.replace(str(boot.KERNEL), "/tmp/Boot.kc"),
                    text.replace("kpi.mach", "kpi.private"), text.replace("kpi.iokit", "kpi.libkern")):
            with self.assertRaises(ValueError):
                boot.check(bad, required, declared)
        with self.assertRaises(ValueError):
            boot.check("", set(), declared)

    def test_resolver_blocks_other_systems_or_empty_symbol_lists(self):
        with patch.object(boot.subprocess, "check_output") as run, patch.object(boot, "digest") as digest:
            for build, fingerprint in (("future",boot.KERNEL_HASH), ("24G720","different")):
                run.return_value = build
                digest.return_value = fingerprint
                with self.assertRaisesRegex(ValueError, "24G720"):
                    boot.resolve(Path("missing.kext"))
                run.assert_called_with(["/usr/bin/sw_vers", "-buildVersion"], text=True, timeout=10)
            for bad in ("", "\n", " invalid symbol"):
                run.return_value = bad
                with self.assertRaisesRegex(ValueError, "symbol"):
                    boot.nm(Path("missing"), "-uj")

    def test_reserved_names_can_only_be_reused_in_unchanged_hid_slots(self):
        first = 0x2500
        expected = {first+(299+i)*8: f"__ZN11IOHIDDevice22_RESERVEDIOHIDDevice{12+i}Ev" for i in range(6)}
        def image(bindings):
            instance = Mock()
            instance.table.return_value = (first, range(328))
            instance.bindings.return_value = bindings
            instance.names = {n:{f"slot{n}"} for n in range(328)}
            return instance

        kernel = image({})
        kernel.family_names.side_effect = lambda slot: {"__ZN11IOHIDDevice"+battery.HID_METHODS[slot-299]}
        base, candidate = image(expected), image(expected)
        self.assertEqual(battery.reserved_buttons(base, candidate, kernel), set(expected.values()))
        for changed in (expected | {0: next(iter(expected.values()))},
                        expected | {first+8:"different"}, expected | {first+299*8:"wrong"}):
            with self.assertRaises(ValueError):
                battery.reserved_buttons(base, image(changed), kernel)
        kernel.family_names.side_effect = lambda slot: {"different"}
        with self.assertRaisesRegex(ValueError, "slot 299"):
            battery.reserved_buttons(base, candidate, kernel)
