import contextlib
import io
from pathlib import Path
import sys
import unittest
from unittest.mock import patch

sys.path.insert(0,str(Path(__file__).resolve().parents[1]/"tools"))
import surface_orchard as app


class DiagnosticsTests(unittest.TestCase):
    def test_combined_boot_name_does_not_guess_or_advise_on_unknown(self):
        for phase,station,label in (("waiting",True,"all.cfg"),("waiting",False,"fusion.cfg"),
                                    ("unconfirmed",True,None),("stopped",False,None),(None,False,None)):
            data=dict(macos_build="24G720",fusion_trial=phase,station_video=station,fusion_next="identify")
            output=io.StringIO()
            with contextlib.redirect_stdout(output):
                app.describe(data,None,False)
            if label:
                self.assertIn("Combined boot: "+label,output.getvalue())
            else:
                self.assertNotIn(".cfg",output.getvalue())
                self.assertNotIn("Run ./orchard",output.getvalue())

    def test_fusion_camera_phase_never_starts_format_probe(self):
        # Even a contradictory daily scene must not authorize AVFoundation here.
        data = dict(macos_build="24G720", legacy_camera_kext_loaded=False,
                    front_camera_trial=dict(front_scene=app.SCENE_ATTACHED, scene_build=app.DUAL_VIDEO))
        with patch.object(app.subprocess, "run") as runner:
            for phase, step, label in (
                    ("waiting", "identify", "locked during GTX"),
                    ("manual", "inspect-engines", "locked during GTX"),
                    ("manual", "map-camera", "sensors locked"),
                    ("manual", "ir-pulse", "IR idle"),
                    ("manual", "ir-standby", "physical check"),
                    ("manual", "ir-pattern", "no pattern"),
                    ("manual", "ir-still", "no passive image"),
                    ("manual", "seal-camera", "exposure stopped"),
                    ("manual", "seal-expired", "unused IR approval expired"),
                    ("manual", "measure-clock", "sealed until next boot"),
                    ("waiting", "ir-still", "state unconfirmed"),
                    ("manual", [], "state unconfirmed"),
                    ("unconfirmed", "ir-pattern", "state unconfirmed")):
                row = dict(data, fusion_trial=phase, fusion_next=step)
                with self.subTest(step=step), contextlib.redirect_stdout(io.StringIO()) as out:
                    self.assertEqual(app.check_cameras(row, "11", "11"), 77)
                    self.assertIn(label, out.getvalue())
                    self.assertIn("No stream tested", out.getvalue())
                with contextlib.redirect_stdout(io.StringIO()) as out:
                    app.describe(row, "11", False, "10")
                    self.assertIn(label, out.getvalue())
                    self.assertIn("extension not confirmed", out.getvalue())
            runner.assert_not_called()

    def test_published_color_is_not_blocked_by_no_association(self):
        flags="board receipt paths roles drain lease pmu audit handoff pace owner mirror span proof step bridge dock"
        data=dict(macos_build="24G720",boot_session="a",station_video=True,color_ready=True,
                  fusion_trial="manual",fusion_next="measure-clock",fusion_station=42,
                  marvell_interface_published=True,marvell_controller_attached=True,
                  **{"fusion_"+flag:True for flag in flags.split()})
        with patch.object(app,"formats",return_value=0) as probe, patch.object(app,"report") as live, \
                contextlib.redirect_stdout(io.StringIO()):
            for field,value in (("fusion_next","attach"),("fusion_gpio_fault","front"),("color_ready",False),
                                ("fusion_trial","stopped"),("fusion_station",True),("fusion_one",True),
                                ("fusion_dock",False),("macos_build","next")):
                self.assertEqual(app.check_cameras(data | {field:value},"11","11"),77)
            self.assertEqual(app.check_cameras(data,"11","10"),77)
            probe.assert_not_called()
            one=data|dict(fusion_one=True,fusion_peer=True)
            del one["fusion_receipt"]
            for row in (data,one):
                live.return_value=row
                self.assertEqual(app.check_cameras(row,"11","11"),0)
                probe.assert_called_with("11","sealed")
                live.return_value=dict(row,fusion_station=43)
                self.assertEqual(app.check_cameras(row,"11","11"),77)

    def test_format_probe_matches_release_and_detected_boot(self):
        camera = {"front_scene": app.SCENE_ATTACHED, "scene_build": app.DUAL_VIDEO}
        data = {"front_camera_trial": camera, "macos_build": "24G720", "legacy_camera_kext_loaded": False}
        with patch.object(app.subprocess, "run") as runner, contextlib.redirect_stdout(io.StringIO()):
            for version, active in (("5", "4"), ("4", "4"), ("5", None), ("6", "5"),
                                    ("5", "6"), ("6", "7"), ("7", "6"), ("7", "8"), ("8", "7"),
                                    ("8", "9"), ("9", "8"), ("9", "10"), ("10", "9"),
                                    ("8", "10"), ("10", "8"), ("11", "10"), ("10", "11"), ("11", "12"), ("12", "11"),
                                    ("12", "13"), ("13", "12"), ("14", "13"), ("13", "14"),
                                    ("15", "14"), ("14", "15"), ("16", "16")):
                self.assertEqual(app.check_cameras(data, version, active), 77)
            self.assertEqual(app.check_cameras(data | {"macos_build": "next"}, "5", "5"), 77)
            runner.assert_not_called()
            runner.return_value.returncode = 77
            self.assertEqual(app.check_cameras(data, "5", "5"), 77)
            self.assertNotIn("-DORCHARD_CONTROL_TEST", runner.call_args_list[-2].args[0])
            self.assertEqual(app.check_cameras(data, "6", "6"), 77)
            self.assertIn("-DORCHARD_CONTROL_TEST", runner.call_args_list[-2].args[0])
            self.assertNotIn("-DORCHARD_MIRROR_TEST", runner.call_args_list[-2].args[0])
            self.assertEqual(app.check_cameras(data, "7", "7"), 77)
            self.assertIn("-DORCHARD_MIRROR_TEST", runner.call_args_list[-2].args[0])
            self.assertNotIn("-DORCHARD_FRONT_MIRROR", runner.call_args_list[-2].args[0])
            self.assertEqual(app.check_cameras(data, "8", "8"), 77)
            self.assertIn("-DORCHARD_FRONT_MIRROR", runner.call_args_list[-2].args[0])
            self.assertEqual(app.check_cameras(data, "9", "9"), 77)
            self.assertIn("-DORCHARD_FRONT_MIRROR", runner.call_args_list[-2].args[0])
            self.assertEqual(app.check_cameras(data, "10", "10"), 77)
            self.assertIn("-DORCHARD_FRONT_MIRROR", runner.call_args_list[-2].args[0])
            self.assertEqual(runner.call_args.args[0][-1], "dual")
            self.assertEqual(app.check_cameras(data, "11", "11"), 77)
            self.assertEqual(runner.call_args.args[0][-1], "dual")
            preview = data | {"lab_trial":app.LAB_PREVIEW,
                              "front_camera_trial":camera | {"infrared_preview":"locked"}}
            runner.return_value.returncode = 0
            self.assertEqual(app.check_cameras(preview, "10", "10"), 77)
            self.assertEqual(app.check_cameras(preview | {"lab_trial":None}, "11", "11"), 77)
            self.assertEqual(app.check_cameras(preview, "11", "11"), 0)
            self.assertEqual(app.check_cameras(preview, "12", "11"), 77)
            self.assertEqual(app.check_cameras(preview, "12", "12"), 0)
            self.assertEqual(app.check_cameras(preview, "13", "12"), 77)
            self.assertEqual(app.check_cameras(preview, "13", "13"), 0)
            self.assertEqual(app.check_cameras(preview, "14", "14"), 0)
            self.assertEqual(app.check_cameras(preview, "15", "15"), 0)
            self.assertEqual(runner.call_args.args[0][-1], "infrared")
            camera["scene_build"] = "packed video and rear bars trial"
            runner.return_value.returncode = 0
            self.assertEqual(app.check_cameras(data, "5", "5"), 0)
            self.assertEqual(runner.call_args.args[0][-1], "front")

    def test_no_arguments_never_install_or_launch(self):
        with patch.object(sys,"argv",["surface_orchard.py"]), patch.object(app,"report",return_value={}), \
             patch.object(app.platform,"system",return_value="Darwin"), \
             patch.object(app.platform,"machine",return_value="x86_64"), \
             patch.object(app.subprocess,"check_output",return_value="en0 en1"), \
             patch.object(app.subprocess,"run") as command, patch("normal_camera_warmup.run") as install, \
             contextlib.redirect_stdout(io.StringIO()) as text:
            self.assertEqual(app.main(),0)
        self.assertIn("No live front camera",text.getvalue())
        self.assertIn("AWDL interface: absent",text.getvalue())
        command.assert_not_called()
        install.assert_not_called()

    def test_trial_is_not_a_video_or_airdrop_pass(self):
        trial={"front_scene":app.SCENE_ATTACHED,"scene_build":"four-frame video trial",
               "front_field":"wide","rear_id":"idle"}
        with contextlib.redirect_stdout(io.StringIO()) as text:
            app.describe({"front_camera_trial":trial},"3",True,"1")
        self.assertIn("builds differ",text.getvalue())
        self.assertIn("cannot request frame groups",text.getvalue())
        self.assertIn("transfer not tested",text.getvalue())

    def test_compute_is_not_daily_or_a_missing_installation(self):
        for revision in ("retired", "physical-v2", "capacity-v1", "inventory-v1"):
            with self.subTest(revision=revision), \
                    patch.object(app,"report",return_value={"compute_trial":revision}), \
                    patch.object(app.platform,"system",return_value="Darwin"), \
                    patch.object(app.platform,"machine",return_value="x86_64"), \
                    patch.object(app.subprocess,"check_output",return_value="en1"), \
                    patch("check_startup.audit") as daily, \
                    contextlib.redirect_stdout(io.StringIO()) as output:
                self.assertEqual(app.main(["--check-startup"]),77)
                daily.assert_not_called()
                text=output.getvalue()
                self.assertIn("ordinary macOS or native.cfg",text)
                self.assertNotIn("Check docs/CAMERA.md",text)
                self.assertEqual("Retired GPU driver" in text, revision=="retired")

    def test_paired_status_does_not_claim_radio(self):
        from orchard_postboot import RADIO_MAP_UUID, radio_map_snapshot, radio_map_state
        bundle = "art.lazying.driver.OrchardRadioQualification"
        loaded = f"{bundle} (0.1.0) {RADIO_MAP_UUID} <18 7>"
        service = dict(IOObjectClass="OrchardRadioQualification", CFBundleIdentifier=bundle,
                       IOPCIUseDeviceMapper=True, OrchardRadioMapPolicy="host-only-v1",
                       OrchardRadioMapState="waiting-for-local-request")
        pci = {"IOObjectClass":"IOPCIDevice", "pcidebug":"1:0:0", "IORegistryEntryChildren":[service],
               "orchard,8897-map-trial":b"\1", "iommu-selection":bytes(4)}
        pci.update({k:v.to_bytes(4, "little") for k,v in (("vendor-id", 0x11ab), ("device-id", 0x2b38),
                    ("subsystem-vendor-id", 7), ("subsystem-id", 0x045e), ("revision-id", 0), ("class-code", 0x020000))})
        self.assertIsNone(radio_map_state([], ""))
        self.assertEqual(radio_map_state([pci], loaded), "waiting")
        self.assertEqual(radio_map_snapshot([pci], loaded), ("unconfirmed",None))
        with patch.dict(pci,IORegistryEntryID=77), patch.dict(service,IORegistryEntryID=78):
            status, first = radio_map_snapshot([pci], loaded)
            self.assertEqual(status, "waiting")
            self.assertEqual(len(first), 64)
            for node in (pci,service):
                with patch.dict(node,IORegistryEntryID=79):
                    self.assertNotEqual(first, radio_map_snapshot([pci],loaded)[1])
                for bad in (0, -1, True, "123", 1<<64):
                    with patch.dict(node,IORegistryEntryID=bad):
                        self.assertEqual(radio_map_snapshot([pci],loaded), ("unconfirmed",None))
            for change in ({"orchard,station-mapped":b"\1"}, {"orchard,normal-station":b"\x0c"},
                           {"IORegistryEntryID":78}, {"IORegistryEntryChildren":[service,{}]}):
                with patch.dict(pci,change):
                    self.assertEqual(radio_map_snapshot([pci],loaded), ("unconfirmed",None))
        for key in pci:
            self.assertEqual(radio_map_state([{k:v for k,v in pci.items() if k != key}], loaded), "unconfirmed")
        for wrong in ("", loaded+"\n"+loaded, loaded.replace(RADIO_MAP_UUID, "0"*36)):
            self.assertEqual(radio_map_state([pci], wrong), "unconfirmed")
        self.assertEqual(radio_map_state([pci, pci], loaded), "unconfirmed")
        for key in service:
            with patch.dict(service, {key:None}):
                self.assertEqual(radio_map_state([pci], loaded), "unconfirmed")
        service["OrchardRadioMapState"] = "host-span-checked-and-released"
        del pci["iommu-selection"]
        self.assertEqual(radio_map_state([pci], loaded), "released")
        for state in ("waiting", "released", "unconfirmed"):
            with contextlib.redirect_stdout(io.StringIO()) as output:
                app.describe({"compute_trial":"inventory-v1", "radio_map_trial":state,
                              "gpu_aperture":{"state":"waiting-for-local-request","silicon_verified":False}},
                             "11", False, "11")
            self.assertEqual("check-compute-boot --inventory" in output.getvalue(), state == "waiting")
            self.assertEqual("pair.cfg" in output.getvalue(), state != "unconfirmed")
            self.assertIn("Marvell Wi-Fi, combo Bluetooth and dual video are omitted", output.getvalue())

    def test_compute_preflight_hint_only_while_waiting(self):
        waiting={"state":"waiting-for-local-request","silicon_verified":False}
        for phase in (waiting, None, {}, {"state":"checking"}, {"state":"BAR0-not-confirmed"},
                      {"state":"GP106-identified","silicon_verified":True}):
            with self.subTest(phase=phase), contextlib.redirect_stdout(io.StringIO()) as output:
                app.describe({"compute_trial":"physical-v2","gpu_aperture":phase},"11",False,"11")
                text=output.getvalue()
                self.assertEqual("check-compute-boot" in text,phase==waiting)
                self.assertEqual("./orchard gpu" in text,phase!=waiting)
                self.assertIn("Do not repeat",text)
            with self.subTest(capacity=phase), contextlib.redirect_stdout(io.StringIO()) as output:
                app.describe({"compute_trial":"capacity-v1","gpu_aperture":phase},"11",False,"11")
                self.assertEqual("check-compute-boot --capacity" in output.getvalue(),phase==waiting)
                self.assertEqual("./orchard gpu" in output.getvalue(),phase!=waiting)
            with contextlib.redirect_stdout(io.StringIO()) as output:
                app.describe({"compute_trial":"inventory-v1","gpu_aperture":phase},"11",False,"11")
                self.assertEqual("check-compute-boot --inventory" in output.getvalue(),phase==waiting)
                self.assertEqual("./orchard gpu" in output.getvalue(),phase!=waiting)

    @patch("check_native_startup.registry", return_value=[])
    def test_automatic_station_audits_only_the_matching_marker(self, cover):
        data={"marvell_build":"native-binding-trial", "boot_session":"current"}
        with patch.object(app,"report",return_value=data), \
                patch.object(app.platform,"system",return_value="Darwin"), \
                patch.object(app.platform,"machine",return_value="x86_64"), \
                patch.object(app.subprocess,"check_output",return_value="en1"), \
                patch.object(app,"active_extension",return_value="11"), \
                patch.object(app,"VIEWER") as viewer, patch.object(app.plistlib,"loads",return_value={"CFBundleVersion":"11"}), \
                patch("check_native_startup.startup_profile") as profile, \
                patch("bluetooth_health.check",return_value=True) as health, \
                patch("touch_status.check",return_value=0) as touch, \
                patch("check_native_startup.startup",return_value=True) as audit, \
                contextlib.redirect_stdout(io.StringIO()) as out:
            viewer.__truediv__.return_value.is_file.return_value=True
            profile.return_value=None
            self.assertEqual(app.main(["--check-startup"]),77)
            audit.assert_not_called()
            for label in ("native","normal"):
                profile.return_value=label
                self.assertEqual(app.main(["--check-startup"]),0)
                audit.assert_called_with(normal=label=="normal")
            self.assertIn("Boot profile: plain", out.getvalue())
            cover.assert_called_once_with("-c", "SurfaceTypeCoverHIDEventDriver", 1)
            self.assertIn("Boot profile: USB station (Work or native.cfg; guard not confirmed)", out.getvalue())
            self.assertNotIn("Boot profile: native.cfg", out.getvalue())
            touch.return_value=77
            self.assertEqual(app.main(["--check-startup"]),77)
            touch.return_value=0
            health.return_value=False
            self.assertEqual(app.main(["--check-startup"]),77)
            health.assert_called_with("current")
            health.return_value=True
            audit.return_value=None
            self.assertEqual(app.main(["--check-startup"]),77)
            data["fusion_trial"] = "auto"
            with patch("check_defaults.check",return_value=0) as inputs, patch("camera_runtime.registry"), \
                    patch("check_airdrop.station_status",return_value=True), \
                    patch("check_airdrop.powered_controller",return_value=10) as power, \
                    patch("typing_status.check",return_value=0), \
                    patch.object(app,"color_release",return_value=True),patch.object(app,"describe"):
                self.assertEqual(app.main(["--check-startup"]),0)
                power.assert_called_once_with()
                power.reset_mock()
                health.return_value=False
                self.assertEqual(app.main(["--check-startup"]),77)
                health.return_value=True
                with patch.dict(data, boot_session=None):
                    self.assertEqual(app.main(["--check-startup"]),77)
                inputs.return_value=77
                self.assertEqual(app.main(["--check-startup"]),77)
                power.assert_not_called()

    def test_only_one_activated_build_counts(self):
        old=f"TEAM {app.IDENTIFIER} (0.1/1) Orchard Front Camera [terminated waiting to uninstall on reboot]"
        live=f"*\t*\tTEAM {app.IDENTIFIER} (0.1/3) Orchard Front Camera [activated enabled]"
        self.assertEqual(app.active_extension([old,live]),"3")
        self.assertIsNone(app.active_extension([old]))
        self.assertIsNone(app.active_extension([live,live]))
        self.assertIsNone(app.active_extension([live.replace(app.IDENTIFIER,"other")]))

    def test_continuous_needs_matching_active_extension(self):
        data={"front_camera_trial":{"front_scene":app.SCENE_ATTACHED,"scene_build":"continuous video trial",
                                   "front_field":"full"}}
        for active in ("3","4","5","6",None):
            with contextlib.redirect_stdout(io.StringIO()) as text:
                app.describe(data,"4",False,active)
            self.assertIn("Sensor window: full",text.getvalue())
            self.assertEqual("Target: 24 fps" in text.getvalue(),active=="4")

    def test_no_rate_inferred_from_app_alone_or_failed_capture(self):
        trial={"front_scene":app.SCENE_ATTACHED,"scene_build":"four-frame video trial"}
        with contextlib.redirect_stdout(io.StringIO()) as text:
            app.describe({"front_camera_trial":trial},"3",False)
            trial["driver_status"]="empty raw payload"
            app.describe({"front_camera_trial":trial},"3",False,"3")
        self.assertIn("Zero RAW data",text.getvalue())
        self.assertNotIn("8 fps",text.getvalue())

    def test_native_window_is_not_reported_as_preview_size(self):
        data={"front_camera_trial":{"front_scene":app.SCENE_ATTACHED,"scene_build":"unbinned video trial",
                                   "front_field":"wide"}}
        with contextlib.redirect_stdout(io.StringIO()) as text:
            app.describe(data,"4",False,"4")
        self.assertIn("1280 x 960",text.getvalue())
        self.assertIn("preview: 640 x 480",text.getvalue())
        self.assertNotIn("Binned mode failed",text.getvalue())

    def test_packed_selection_is_not_a_live_framing_result(self):
        for mode,percent in (("standard","24.7%"),("wide","49.4%"),("full","98.8%")):
            for status in ("stream stopped","streaming"):
                camera={"front_scene":app.SCENE_ATTACHED,"scene_build":"packed video and rear bars trial",
                        "front_field":mode,"driver_status":status}
                with contextlib.redirect_stdout(io.StringIO()) as text:
                    app.describe({"front_camera_trial":camera},"4",False,"4")
                self.assertIn(percent+" of active sensor width",text.getvalue())
                self.assertIn("preview: 640 x 480",text.getvalue())
                self.assertEqual("Selected setting only" in text.getvalue(),status!="streaming")
