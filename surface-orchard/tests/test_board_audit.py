import io
import json
from contextlib import redirect_stdout
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

import sys
sys.path.insert(0, str(Path(__file__).resolve().parents[1]/"tools"))
import fusion_state as state
import orchard_postboot as post
import stage_audit as audit
import stage_daily as daily
import stage_link as link
import trial_fusion as request
import stage_pace as pace
import stage_owner as owner


class StationChoice(unittest.TestCase):
    def setUp(self):
        self.policy=dict(board=True,receipt=True,paths=True,drain=True,lease=True,pmu=True,audit=True)

    def test_display_only_combined_profiles_match_observer(self):
        source=Path(__file__).resolve().parents[1]/"menu/AutoJoin.swift"
        content=source.read_text().split("static func combined(",1)[1].split("let known = ",1)[1]
        table,_=json.JSONDecoder().raw_decode(content)
        expected=[
            (post.INVENTORY_UUID,state.CAMERA_UUID,state.WIFI_UUID),
            (post.INVENTORY_UUID,state.STATION_VIDEO_UUID,state.WIFI_UUID),
            (state.BOARD_GPU_UUID,state.BOARD_CAMERA_UUID,state.BOARD_WIFI_UUID),
            (state.BOARD_GPU_UUID,state.BOARD_CAMERA_UUID,state.RECEIPT_UUID),
            (state.PATH_GPU_UUID,state.BOARD_CAMERA_UUID,state.RECEIPT_UUID),
            (state.PATH_GPU_UUID,state.BOARD_CAMERA_UUID,state.ROLE_UUID),
            (state.DRAIN_GPU_UUID,state.BOARD_CAMERA_UUID,state.ROLE_UUID),
            (state.LEASE_GPU_UUID,state.LEASE_CAMERA_UUID,state.LEASE_WIFI_UUID),
            (state.PMU_GPU_UUID,state.PMU_CAMERA_UUID,state.PMU_WIFI_UUID),
            (state.AUDIT_GPU_UUID,state.AUDIT_CAMERA_UUID,state.AUDIT_WIFI_UUID),
            (state.AUDIT_GPU_UUID,state.AUDIT_CAMERA_UUID,state.HANDOFF_WIFI_UUID),
            (state.PACE_GPU_UUID,state.AUDIT_CAMERA_UUID,state.HANDOFF_WIFI_UUID),
            (state.OWNER_GPU_UUID,state.AUDIT_CAMERA_UUID,state.OWNER_WIFI_UUID),
            (state.MIRROR_GPU_UUID,state.AUDIT_CAMERA_UUID,state.MIRROR_WIFI_UUID),
            (state.SPAN_GPU_UUID,state.AUDIT_CAMERA_UUID,state.SPAN_WIFI_UUID),
            (state.PROOF_GPU_UUID,state.AUDIT_CAMERA_UUID,state.PROOF_WIFI_UUID),
            (state.STEP_GPU_UUID,state.AUDIT_CAMERA_UUID,state.STEP_WIFI_UUID),
            (state.BRIDGE_GPU_UUID,state.AUDIT_CAMERA_UUID,state.BRIDGE_WIFI_UUID),
            (state.DOCK_GPU_UUID,state.DOCK_CAMERA_UUID,state.DOCK_WIFI_UUID),
            (state.ONE_GPU_UUID,state.DOCK_CAMERA_UUID,state.ONE_WIFI_UUID),
            (state.ONE_GPU_UUID,state.DOCK_CAMERA_UUID,state.ONE_STATION_UUID),
        ]
        self.assertEqual(table,[[s.replace("-","").lower() for s in row] for row in expected])
        self.assertFalse({v for _,_,v in expected} & post.STATION_REVISIONS.keys())

    def test_no_station_action_on_other_profiles(self):
        with patch.object(audit,"checked_helpers",return_value=Path("pair")) as checked:
            for op in (*request.GPU,"station-only",*request.HANDOFF):
                exe="request-audit" if op in request.HANDOFF else "request-qualification"
                self.assertEqual(request.arguments(op,**self.policy),[Path("pair")/exe,"--"+op])
                for key in self.policy:
                    if key!="audit" or op=="station-only":
                        self.assertRaises(ValueError,request.arguments,op,**(self.policy|{key:False}))
            self.assertEqual(checked.call_count,len(request.HANDOFF)+len(request.GPU)+1)
        with tempfile.TemporaryDirectory() as root:
            self.assertRaises(ValueError,audit.checked_helpers,Path(root).resolve())
        self.assertFalse(set(audit.TOOLS.values()) & set(audit.lease.PMU_TOOLS.values()))

    def test_observer_distinguishes_retirement_from_active_survey(self):
        data={"fusion_"+key:True for key in (*self.policy,"roles")}
        data.update(station_video=True,fusion_trial="waiting",fusion_next="identify")
        self.assertIn("station-only",state.wifi_status(data))
        self.assertEqual(state.profile_name(data|{"fusion_station_only":True}),state.UNKNOWN_PROFILE)
        data.update(fusion_trial="manual",fusion_station_only=True)
        self.assertEqual(state.profile_name(data),state.UNKNOWN_PROFILE)
        data["fusion_next"]="map-camera"
        self.assertEqual(state.profile_name(data),"audit.cfg")
        self.assertIn("camera",state.wifi_status(data))
        for key in ("roles",*self.policy):
            other=dict(data)
            other.pop("fusion_"+key)
            self.assertEqual(state.profile_name(other),state.UNKNOWN_PROFILE)
        self.assertEqual(state.profile_name(data|{"fusion_station_only":1}),state.UNKNOWN_PROFILE)
        self.assertNotIn("station-only",state.wifi_status(data|{"fusion_trial":"stopped"}))

    def test_one_command_no_hardware_side_effects_in_guard(self):
        before=self.policy|dict(gpu="identify",inventory=state.WAIT,camera=state.WAIT,radio=state.WAIT,
                                roles=True,ir=state.IDLE,attached=False)
        first=(before,("identify","station-only"))
        final=(before|{"gpu":"retired"},("map-camera",))
        with (patch.object(request,"baseline"),patch.object(request,"login_snapshot",return_value={}),
              patch.object(request,"stopped",return_value=False),patch.object(request.os,"getuid",return_value=501),
              patch.object(request,"run",return_value=b"24G720"),
              patch.object(request,"registry",side_effect=lambda _,k,*a: k=="IOMapper"),
              patch.object(request,"recorded_dmar",return_value=True),patch.object(request,"check_helpers"),
              patch.object(request,"camera_wiring",return_value=True),
              patch.object(request,"verify_stream_release"),patch.object(request.sys.stdin,"isatty",return_value=True),
              patch.object(request,"observe") as observer,patch.object(request,"clock_path"),
              patch.object(audit,"checked_helpers",return_value=Path("audit")),
              patch.object(request.subprocess,"run") as run,redirect_stdout(io.StringIO())):
            run.return_value.returncode=0
            observer.side_effect=[first,first,final]
            self.assertEqual(request.check("station-only"),0)
            self.assertEqual([call.args[0] for call in run.call_args_list],
                [[Path("audit/request-audit")],
                 [*request.ADMIN,Path("audit/request-qualification"),"--station-only"]])
            for result in (first,(final[0]|{"layout":None},final[1]),(final[0],("map-radio",))):
                run.reset_mock()
                observer.side_effect=[first,first,result]
                self.assertRaisesRegex(ValueError,"retirement",request.check,"station-only")
                self.assertEqual(run.call_count,2)
            run.reset_mock()
            observer.side_effect=[final]
            self.assertRaises(ValueError,request.check,"station-only")
            run.assert_not_called()


class AuditMenu(unittest.TestCase):
    def test_link_requires_its_own_manifest_and_work_timeout(self):
        first,second=link.LINK.shortcut.split(b"--hotkey=a")
        self.assertIn(b"set default=0\nunset fallback\nset timeout_style=menu\nset timeout=5\n",first)
        self.assertIn(b"chainloader /SB2/work/OpenCore.efi;",first)
        self.assertIn(b"chainloader /SB2/link/OpenCore.efi;",second)
        self.assertNotIn(b"save_env",link.LINK.shortcut)
        self.assertNotEqual(link.TREE,audit.TREE)
        radio=link.lease.base.WIFI_BIN
        original={str(i):"a"*64 for i in range(390)}|{radio:audit.CHANGES[radio]}
        with patch.object(daily,"verify_inputs",return_value=(None,None,None,None)), \
             patch.object(daily,"publish_verified") as write, patch.object(audit,"default_entry") as fallback:
            self.assertRaises(ValueError,daily.add_profile,Path("usb"),None,link.LINK,original,link.check)
            fallback.assert_not_called()
            write.assert_not_called()
        with patch.object(link.lease.base,"fingerprint",side_effect=[audit.TREE,link.TREE]):
            updated=link.project(original)
        self.assertEqual(updated,original|{radio:link.WIFI})
        self.assertNotEqual(original,updated)
        with self.assertRaises(ValueError):
            link.project(updated)

    def test_owner_pair_requires_both_new_binaries(self):
        default,manual=owner.OWNER.shortcut.split(b"--hotkey=a")
        self.assertIn(b"set timeout=5\n",default)
        self.assertIn(b"chainloader /SB2/work/OpenCore.efi;",default)
        self.assertIn(b"chainloader /SB2/owner/OpenCore.efi;",manual)
        self.assertNotIn(b"save_env",owner.OWNER.shortcut)
        radio=owner.lease.base.WIFI_BIN
        original={str(i):"a"*64 for i in range(389)}|{pace.GPU:pace.gp106_imports.PACE[1],radio:link.WIFI}
        self.assertRaises(ValueError,owner.project,original)
        with patch.object(owner.lease.base,"fingerprint",side_effect=[pace.TREE,owner.TREE]):
            changed=owner.project(original)
        self.assertEqual({k for k in changed if changed[k]!=original[k]},{pace.GPU,radio})
        self.assertRaises(ValueError,owner.pair,[Path(__file__)]*2,lambda p:p)

    def test_proof_requires_span_reference_and_two_changes(self):
        radio=owner.lease.base.WIFI_BIN
        old={str(i):"a"*64 for i in range(389)}|{pace.GPU:pace.gp106_imports.SPAN[1],radio:owner.SPAN_WIFI}
        self.assertRaises(ValueError,owner.proof_project,old)
        self.assertRaises(ValueError,owner.pair_profiles,False,True,True)
        with patch.object(owner.lease.base,"fingerprint",side_effect=[owner.SPAN_TREE,owner.PROOF_TREE]):
            new=owner.proof_project(old)
        self.assertEqual({k for k in new if new[k]!=old[k]},{pace.GPU,radio})

    def test_step_requires_proof_and_distinct_executables(self):
        radio=owner.lease.base.WIFI_BIN
        old={str(i):"a"*64 for i in range(389)}|{pace.GPU:pace.gp106_imports.PROOF[1],radio:owner.PROOF_WIFI}
        self.assertRaises(ValueError,owner.step_project,old)
        self.assertRaises(ValueError,owner.pair_profiles,False,False,True,True)
        with patch.object(owner.lease.base,"fingerprint",side_effect=[owner.PROOF_TREE,owner.STEP_TREE]):
            new=owner.step_project(old)
        self.assertEqual({k for k in new if new[k]!=old[k]},{pace.GPU,radio})

    def test_bridge_requires_step_and_two_new_executables(self):
        radio=owner.lease.base.WIFI_BIN
        old={str(i):"a"*64 for i in range(389)}|{pace.GPU:pace.gp106_imports.STEP[1],radio:owner.STEP_WIFI}
        self.assertRaises(ValueError,owner.bridge_project,old)
        self.assertRaises(ValueError,owner.pair_profiles,False,False,False,True,True)
        with patch.object(owner.lease.base,"fingerprint",side_effect=[owner.STEP_TREE,owner.BRIDGE_TREE]):
            new=owner.bridge_project(old)
        self.assertEqual({k for k in new if new[k]!=old[k]},{pace.GPU,radio})

    def test_dock_requires_all_three_builds(self):
        import stage_dock as dock
        radio,camera=owner.lease.base.WIFI_BIN,owner.lease.CAMERA_BIN
        old={str(i):"a"*64 for i in range(388)}|{pace.GPU:pace.gp106_imports.BRIDGE[1],
                                                radio:owner.BRIDGE_WIFI,camera:"b"*64}
        self.assertRaises(ValueError,dock.project,old)
        with patch.object(owner.lease.base,"fingerprint",side_effect=[owner.BRIDGE_TREE,dock.TREE]):
            new=dock.project(old)
        self.assertEqual({k for k in new if new[k]!=old[k]},{pace.GPU,radio,camera})
        for key in (pace.GPU,radio,camera):
            with patch.object(owner.lease.base,"fingerprint",return_value=owner.BRIDGE_TREE):
                self.assertRaises(ValueError,dock.project,old|{key:new[key]})

    def test_new_menus_require_work_and_an_explicit_hardware_key(self):
        from stage_front_id import Choice, MENU_REVISIONS, WORK_MENUS
        for slug in WORK_MENUS:
            data=Choice(slug,"","",MENU_REVISIONS[slug]).shortcut
            daily,manual=data.split(b"--hotkey=t" if slug=="one" else b"--hotkey=a")
            if slug=="one":
                self.assertIn(b"--hotkey=a",daily)
                self.assertEqual(data.count(b"--hotkey="),2)
            self.assertTrue(daily.startswith(b"set default=0\nunset fallback\n"))
            self.assertIn(b"set timeout=5\n",daily)
            self.assertEqual(daily.count(b"chainloader "),1)
            self.assertIn(b"chainloader /SB2/work/OpenCore.efi;",daily)
            self.assertIn(b"chainloader /SB2/"+slug.encode()+b"/OpenCore.efi;",manual)
            self.assertNotIn(b"save_env",data)
        for bad in (Choice("unreviewed","","","-1"),Choice("span","","","-2")):
            with self.assertRaises(ValueError):
                _=bad.shortcut
        self.assertRaises(ValueError,owner.pair_profiles,True,True)
        radio=owner.lease.base.WIFI_BIN
        seed={str(i):"a"*64 for i in range(389)}|{pace.GPU:pace.gp106_imports.MIRROR[1],radio:owner.MIRROR_WIFI}
        self.assertRaises(ValueError,owner.span_project,seed)
        with patch.object(owner.lease.base,"fingerprint",side_effect=[owner.MIRROR_TREE,owner.SPAN_TREE]):
            changed=owner.span_project(seed)
        self.assertEqual({k for k in changed if changed[k]!=seed[k]},{pace.GPU,radio})

    def test_mirror_preserves_work_and_requires_owner_baseline(self):
        default,manual=owner.MIRROR.shortcut.split(b"--hotkey=a")
        self.assertIn(b"set timeout=5\n",default)
        self.assertIn(b"chainloader /SB2/work/OpenCore.efi;",default)
        self.assertIn(b"chainloader /SB2/mirror/OpenCore.efi;",manual)
        self.assertNotIn(b"save_env",owner.MIRROR.shortcut)
        radio=owner.lease.base.WIFI_BIN
        original={str(i):"a"*64 for i in range(389)}|{pace.GPU:pace.gp106_imports.OWNER[1],radio:owner.WIFI}
        self.assertRaises(ValueError,owner.mirror_project,original)
        with patch.object(owner.lease.base,"fingerprint",side_effect=[owner.TREE,owner.MIRROR_TREE]):
            changed=owner.mirror_project(original)
        self.assertEqual({k for k in changed if changed[k]!=original[k]},{pace.GPU,radio})
        for key in (radio,pace.GPU):
            with patch.object(owner.lease.base,"fingerprint",return_value=owner.TREE):
                self.assertRaises(ValueError,owner.mirror_project,original|{key:changed[key]})

    def test_pace_changes_only_gpu_and_keeps_work(self):
        default,manual=pace.PACE.shortcut.split(b"--hotkey=a")
        self.assertIn(b"set default=0\nunset fallback\nset timeout_style=menu\nset timeout=5\n",default)
        self.assertIn(b"chainloader /SB2/work/OpenCore.efi;",default)
        self.assertIn(b"chainloader /SB2/pace/OpenCore.efi;",manual)
        self.assertNotIn(b"save_env",pace.PACE.shortcut)
        original={str(i):"a"*64 for i in range(390)}|{pace.GPU:audit.CHANGES[pace.GPU]}
        self.assertRaises(ValueError,pace.project,original)
        with patch.object(pace.lease.base,"fingerprint",side_effect=[link.TREE,pace.TREE]):
            files=pace.project(original)
        self.assertEqual(files,original|{pace.GPU:pace.gp106_imports.PACE[1]})
        with patch.object(pace,"source",return_value=Path(__file__)):
            self.assertRaisesRegex(ValueError,"independent",pace.prepare,[Path("."),Path(".")],{})

    def test_pace_publication_checks_recovery_and_refuses_a_changed_volume(self):
        mounted=(Path("usb"),Path("disk"))
        lease=pace.lease
        with (patch.object(lease.old,"detected_paths",return_value=mounted),
              patch.object(lease.base,"mounted_identity",return_value=1) as identity,
              patch.object(lease,"verify_inputs") as recovery,patch.object(audit,"default_entry") as work,
              patch.object(lease,"checked_entry") as check,patch.object(audit,"checked_helpers"),
              patch.object(pace.work,"check_jobs",return_value=0),patch.object(lease,"add_profile") as write,
              redirect_stdout(io.StringIO())):
            pace.media({}, {},True)
            self.assertEqual([c.args for c in recovery.call_args_list],[mounted,mounted])
            self.assertEqual(work.call_count,2)
            self.assertEqual([c.args[1] for c in check.call_args_list],[link.LINK,link.LINK,pace.PACE])
            write.assert_called_once_with(*mounted,pace.PACE,{},pace.check)
            write.reset_mock()
            identity.side_effect=[1,2]
            self.assertRaises(ValueError,pace.media,{}, {},True)
            write.assert_not_called()

    def test_link_publication_checks_both_prior_menus(self):
        mounted=(Path("usb"),Path("disk"))
        lease=link.lease
        with (patch.object(lease.old,"detected_paths",return_value=mounted),
              patch.object(lease.base,"mounted_identity",return_value=1) as identity,
              patch.object(link.work,"manifest",return_value=({},b"")),
              patch.object(link.work,"media") as earlier,patch.object(link.work,"check_jobs",return_value=0),
              patch.object(lease,"checked_entry") as check,patch.object(audit,"checked_helpers"),
              patch.object(lease,"add_profile") as write,redirect_stdout(io.StringIO())):
            link.media({}, {},True)
            self.assertEqual(earlier.call_count,2)
            self.assertEqual([c.args[1] for c in check.call_args_list],[audit.AUDIT,audit.AUDIT,link.LINK])
            write.assert_called_once_with(*mounted,link.LINK,{},link.check)
            write.reset_mock()
            identity.side_effect=[1,2]
            self.assertRaises(ValueError,link.media,{}, {},True)
            write.assert_not_called()
        with patch.object(link,"source",return_value=Path(__file__)):
            self.assertRaisesRegex(ValueError,"independently",link.prepare,[Path("."),Path(".")],{})

    def test_timeout_uses_only_the_daily_work_loader(self):
        shortcut=audit.AUDIT.shortcut
        self.assertTrue(shortcut.startswith(b"set default=0\nunset fallback\nset timeout_style=menu\nset timeout=5\n"))
        self.assertIn(b"manual startup",shortcut)
        self.assertNotIn(b"All devices",shortcut)
        self.assertEqual(shortcut.count(b"chainloader "),2)
        first,second=shortcut.split(b"--hotkey=a")
        self.assertIn(b"chainloader /SB2/work/OpenCore.efi;",first)
        self.assertIn(b"chainloader /SB2/audit/OpenCore.efi;",second)
        self.assertNotIn(b"save_env",shortcut)
        self.assertNotEqual(audit.AUDIT.profile,audit.lease.NEXT.profile)
        self.assertRaises(ValueError,audit.project,{},b"")

    def test_target_requires_work_profile_and_verified_config(self):
        from dataclasses import replace
        choice=audit.AUDIT
        with (patch.object(daily,"verify_inputs",return_value=(None,None,None,None)),
              patch.object(daily,"publish_verified") as publish,patch.object(audit,"default_entry") as verify):
            for other in (daily.Trial("audit",choice.driver,choice.comment,"-1"),
                          replace(choice,revision="-2"),replace(choice,driver="different"),choice):
                self.assertRaises(ValueError,daily.add_profile,Path("usb"),None,other,{},audit.check)
            verify.assert_not_called()
            verify.side_effect=ValueError("Invalid daily fallback")
            with patch.object(daily,"fingerprint",return_value=audit.TREE):
                self.assertRaisesRegex(ValueError,"fallback",daily.add_profile,Path("usb"),None,choice,{},audit.check)
            verify.assert_called_once_with(Path("usb"))
            publish.assert_not_called()

    def test_chain_checks_recovery_and_the_daily_default_before_and_after(self):
        mounted=Path("usb"),Path("internal")
        lease=audit.lease
        with (patch.object(lease.old,"detected_paths",return_value=mounted),
              patch.object(lease.base,"mounted_identity",return_value=1) as identity,
              patch.object(audit.work,"manifest",return_value=({"daily":1},b"")),
              patch.object(audit.work,"media") as prior,patch.object(audit.work,"check_jobs",return_value=0) as jobs,
              patch.object(lease,"checked_entry") as readback,patch.object(audit,"checked_helpers") as pair,
              patch.object(lease,"add_profile") as write,redirect_stdout(io.StringIO())):
            audit.media({})
            self.assertEqual(prior.call_count,1)
            write.assert_not_called()
            jobs.assert_not_called()
            prior.reset_mock()
            audit.media({},True)
            write.assert_called_once_with(*mounted,audit.AUDIT,{},audit.check)
            readback.assert_called_with(mounted[0],audit.AUDIT,{},audit.check)
            pair.assert_called_once()
            self.assertEqual([call.args for call in prior.call_args_list],[({"daily":1},)]*2)
            write.reset_mock()
            for outcome in (77,1):
                jobs.return_value=outcome
                self.assertRaises(ValueError,audit.media,{},True)
            jobs.return_value=0
            identity.side_effect=[1,2]
            self.assertRaises(ValueError,audit.media,{},True)
            write.assert_not_called()
