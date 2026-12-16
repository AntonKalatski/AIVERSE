import base64
import hashlib
import json
import pathlib
import subprocess
import sys
import tempfile
import unittest

ROOT=pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0,str(ROOT/"tools"/"agent_bridge"))
from store import Store
import carry_over
import native_module
import pack_logic

IMAGE=base64.b64encode(b"\x89PNG\r\n\x1a\n\x00\x00\x00\x0dIHDR"+
                       (1).to_bytes(4,"big")*2+b"\x08\x06\x00\x00\x00"+b"\x00"*4).decode()
PARAMS=["period:int=20:1","amount:fixed=1.5:0","unit:type=mushroom"]
LOGIC={"SETUP":'state.values["pulse"] = 0;\n',
       "TICK":'const int64_t period = state.values.at("cfg.period");\n'
              'if (int64_t(sim.tick()) % period == 0) state.values["pulse"] += state.values.at("cfg.amount");\n'}
TWIN_TICK=('if game.tick() % s.v["cfg.period"] == 0 then\n'
           '  s.v.pulse = s.v.pulse + s.v["cfg.amount"]\n'
           'end\n')


def project(tmp,rules='// demo\n{\n  "types": {}\n}\n'):
    p=pathlib.Path(tmp)/"repo"/"game"
    p.mkdir(parents=True)
    (p/"rules.json").write_text(rules)
    return p


def write(base,changes):
    for rel,_,new in changes:
        (base/rel).parent.mkdir(parents=True,exist_ok=True)
        (base/rel).write_text(new)


class NativeModuleTests(unittest.TestCase):
    def test_golden_module_matches_generator(self):
        with tempfile.TemporaryDirectory() as tmp:
            p=project(tmp)
            changes=native_module.generate(p,"pulse",[native_module.parse_param(x) for x in PARAMS],
                                           "Pulse (LivePatch Stage 34 golden)",LOGIC)
            cpp={rel:new for rel,_,new in changes}["native/pulse/PulseModule.cpp"]
            self.assertEqual(cpp,(ROOT/"tests/livepatch/generated/PulseModule.cpp").read_text())
            self.assertIn("AIVERSE_NATIVE_MODULE_EXPORT(pulse, 1, createPulseModule)",cpp)   # Stage 35 hot library
            v2=dict(LOGIC,TICK=LOGIC["TICK"].replace("+= state","+= 2 * state"))
            q=project(pathlib.Path(tmp)/"v2")
            cpp2={rel:new for rel,_,new in native_module.generate(q,"pulse",[native_module.parse_param(x) for x in PARAMS],
                                                                   "Pulse (LivePatch Stage 34 golden)",v2)}
            self.assertEqual(cpp2["native/pulse/PulseModule.cpp"],
                             (ROOT/"tests/livepatch/generated/v2/PulseModule.cpp").read_text())
            self.assertIn("aiverse_native_module(ID pulse VERSION 1 ENTRY createPulseModule",
                          {rel:new for rel,_,new in changes}["native/pulse/CMakeLists.txt"])
            rules={rel:new for rel,_,new in changes}["rules.json"]
            self.assertTrue(rules.startswith("// demo\n{\n  \"nativeModules\": [{\"id\": \"pulse\""))

    def test_numeric_config_uses_q16_in_both_modes(self):
        params = [native_module.parse_param(p) for p in ("offset:int=-2", "rate:fixed=-0.125:-0.5")]
        body = native_module.read_params_body("example", params)
        self.assertIn("q16(v.fx()) % kQ16One", body)
        self.assertIn('const Real x = v.isNull() ? Json::numberText("-0.125").fx() : v.fx();', body)
        self.assertIn('out.values["cfg.rate"] = q16(x);', body)
        self.assertNotIn(".raw", body)

    def test_golden_twin_matches_generator(self):
        # LivePatch Stage 39: the generator writes the Lua twin next to the C++; the goldens are the files that
        # tests/livepatch/lua_twin.cpp runs against the C++ v1 and v2 modules.
        with tempfile.TemporaryDirectory() as tmp:
            params=[native_module.parse_param(x) for x in PARAMS]
            p=project(tmp)
            twin={rel:new for rel,_,new in native_module.generate(p,"pulse",params,"Pulse (LivePatch Stage 34 golden)",
                                                                 LOGIC,TWIN_TICK)}["native/pulse/pulse.twin.lua"]
            self.assertEqual(twin,(ROOT/"tests/livepatch/twins/pulse.twin.lua").read_text())
            q=project(pathlib.Path(tmp)/"v2")
            v2={rel:new for rel,_,new in native_module.generate(q,"pulse",params,"Pulse (LivePatch Stage 34 golden)",LOGIC,
                                                               TWIN_TICK.replace("+ s.v","+ 2 * s.v"))}
            self.assertEqual(v2["native/pulse/pulse.twin.lua"],(ROOT/"tests/livepatch/twins/pulse_v2.twin.lua").read_text())
            write(p,native_module.generate(p,"pulse",params,None,LOGIC,TWIN_TICK))
            again={rel:new for rel,_,new in native_module.generate(p,"pulse",[native_module.parse_param("period:int=10:1")])}
            self.assertIn('s.v.pulse = s.v.pulse + s.v["cfg.amount"]',again["native/pulse/pulse.twin.lua"])  # kept
            with self.assertRaises(native_module.GenError):
                native_module.generate(p,"pulse",params,None,None,"-- LOGIC-TICK-END")

    def test_regeneration_keeps_logic_and_rules_entry(self):
        with tempfile.TemporaryDirectory() as tmp:
            p=project(tmp)
            write(p,native_module.generate(p,"pulse",[native_module.parse_param(x) for x in PARAMS],None,LOGIC))
            again=native_module.generate(p,"pulse",[native_module.parse_param("period:int=10:1")])
            cpp={rel:new for rel,_,new in again}["native/pulse/PulseModule.cpp"]
            self.assertIn('state.values["pulse"] = 0;',cpp)
            self.assertIn("default 10",cpp)
            self.assertNotIn("rules.json",[rel for rel,_,_ in again])   # already listed: no duplicate entry
            q=project(pathlib.Path(tmp)/"b",'{\n  "nativeModules": [],\n  "types": {}\n}\n')
            rules={rel:new for rel,_,new in native_module.generate(q,"a_b",[])}["rules.json"]
            self.assertIn('"nativeModules": [{"id": "a_b", "config": {}}]',rules)

    def test_refusals(self):
        with tempfile.TemporaryDirectory() as tmp:
            p=project(tmp)
            for bad in ["X:int=1","a:int=1.5","a:fixed=1e3","a:bool=yes","a:type=../x","a:bool=true:1","a:int=0:1"]:
                with self.assertRaises(native_module.GenError): native_module.parse_param(bad)
            for mid in ["Pulse","1x","a-b",""]:
                with self.assertRaises(native_module.GenError): native_module.generate(p,mid,[])
            with self.assertRaises(native_module.GenError):
                native_module.generate(p,"x",[native_module.parse_param("a:int=1")]*2)
            with self.assertRaises(native_module.GenError):
                native_module.generate(p,"x",[],None,{"TICK":"// LOGIC-TICK-END"})


class CarryOverTests(unittest.TestCase):
    def repo(self,tmp):
        p=project(tmp)
        r=p.parent
        for args in (["init","-q","-b","work"],["add","-A"],
                     ["-c","user.name=t","-c","user.email=t@t","commit","-q","-m","base"]):
            subprocess.run(["git",*args],cwd=r,check=True,capture_output=True)
        return p

    def accepted(self,store,bundle):
        s=store.create_session("a"*40,"b"*64)
        agent,device=s["agent_token"],s["device_token"]
        store.submit_feedback(device,"1"*32,1,7,42,0,"pulse faster",IMAGE,IMAGE)
        payload=base64.b64encode(pack_logic.build("native:pulse",config_text='{"period":5}')).decode()
        pid="2"*32
        store.propose_patch(agent,"1"*32,pid,"Logic","native:pulse",payload)
        store.report_patch(device,pid,"accepted","receipt")
        self.assertEqual(store.record_project_patch(agent,pid,bundle["files"],bundle["diff_base64"])["status"],"proposed")
        return agent,pid

    def test_generated_module_carries_over_through_the_store(self):
        with tempfile.TemporaryDirectory() as tmp:
            p=self.repo(tmp)
            changes=native_module.generate(p,"pulse",[native_module.parse_param(x) for x in PARAMS],None,LOGIC)
            bundle=native_module.bundle(changes)
            store=Store(pathlib.Path(tmp)/"bridge.sqlite")
            agent,pid=self.accepted(store,bundle)
            got=store.get_project_patch(agent,pid)
            self.assertEqual((got["files"],got["status"]),(bundle["files"],"proposed"))
            db=str(pathlib.Path(tmp)/"bridge.sqlite")
            # The bundle carries the module's Lua twin: without a parity command the build is not "carried".
            with self.assertRaisesRegex(carry_over.CarryError,"parity-cmd"):
                carry_over.carry(p,"9"*32,bundle,[sys.executable,"-c","pass"])
            subprocess.run(["git","checkout","-q","work"],cwd=p,check=True)
            subprocess.run(["git","branch","-q","-D","livepatch/"+"9"*32],cwd=p,check=True)
            subprocess.run(["git","reset","-q","--hard"],cwd=p,check=True)
            subprocess.run(["git","clean","-qfd"],cwd=p,check=True)
            parity='print("LUA TWIN PARITY "+__import__("json").dumps({"ok":True,"ticks":1200,"twinned":["pulse"],"firstDivergence":-1}))'
            rc=carry_over.main(["--project",str(p),"--patch-id",pid,"--store",db,
                                "--token",agent,"--build-cmd",f"{sys.executable} -c pass","--build-id","build-7",
                                "--parity-cmd",f"{sys.executable} -c '{parity}'"])
            self.assertEqual(rc,0)
            self.assertTrue((p/"native/pulse/PulseModule.cpp").is_file())
            item=store.history(agent,"1"*32)["patches"][0]["project_patch"]
            self.assertEqual((item["status"],item["build"]),("carried_over","build-7"))
            log=subprocess.run(["git","log","--format=%s","-1"],cwd=p,capture_output=True,text=True).stdout
            self.assertIn("LivePatch carry-over "+pid,log)
            branch=subprocess.run(["git","branch","--show-current"],cwd=p,capture_output=True,text=True).stdout.strip()
            self.assertEqual(branch,"livepatch/"+pid)

    def test_twin_parity_failure_stays_applied(self):
        with tempfile.TemporaryDirectory() as tmp:
            p=self.repo(tmp)
            bundle=native_module.bundle(native_module.generate(p,"pulse",[],None,LOGIC))
            fail='print("LUA TWIN PARITY "+__import__("json").dumps({"ok":False,"ticks":3,"twinned":["pulse"],"firstDivergence":3})); raise SystemExit(1)'
            r=carry_over.carry(p,"8"*32,bundle,[sys.executable,"-c","pass"],parity_cmd=[sys.executable,"-c",fail])
            self.assertEqual((r["status"],r["build"],r["parity"]["firstDivergence"]),("applied","",3))
            self.assertEqual(carry_over.parse_parity("x\nLUA TWIN PARITY {\"ok\":true}\n"),{"ok":True})
            self.assertIsNone(carry_over.parse_parity("LUA TWIN PARITY nope"))

    def test_failed_build_stays_applied_and_refusals(self):
        with tempfile.TemporaryDirectory() as tmp:
            p=self.repo(tmp)
            bundle=native_module.bundle(native_module.generate(p,"pulse",[],None,LOGIC))
            r=carry_over.carry(p,"3"*32,bundle,[sys.executable,"-c","raise SystemExit(4)"])
            self.assertEqual((r["status"],r["build_exit"],r["build"]),("applied",4,""))
        with tempfile.TemporaryDirectory() as tmp:
            p=self.repo(tmp)
            bundle=native_module.bundle(native_module.generate(p,"pulse",[],None,LOGIC))
            (p/"rules.json").write_text("{}\n")
            with self.assertRaises(carry_over.CarryError): carry_over.carry(p,"3"*32,bundle)   # dirty tree
            subprocess.run(["git","checkout","-q","--","."],cwd=p,check=True)
            lua=dict(bundle,files=[{"path":"scripts/game.lua","sha256":"0"*64,"bytes":1}])
            with self.assertRaises(carry_over.CarryError): carry_over.carry(p,"3"*32,lua)
            bad=dict(bundle,files=[dict(f,sha256="0"*64) for f in bundle["files"]])
            with self.assertRaises(carry_over.CarryError): carry_over.carry(p,"3"*32,bad)   # manifest mismatch
            with self.assertRaises(carry_over.CarryError): carry_over.carry(p,"zz",bundle)


    def test_project_relative_patch_paths_and_clean_index(self):
        for nested, autocrlf in ((False, "false"), (True, "false"), (False, "true"),
                                 (True, "true"), (True, "input")):
            with self.subTest(nested=nested, autocrlf=autocrlf), tempfile.TemporaryDirectory() as tmp:
                root = pathlib.Path(tmp)
                p = root / "game with spaces" if nested else root
                p.mkdir(exist_ok=True)
                (p / "rules.json").write_text("{}\n")
                if nested:
                    (root / "rules.json").write_text("outside\n")
                subprocess.run(["git", "init", "-q", "-b", "work"], cwd=root, check=True)
                subprocess.run(["git", "config", "core.autocrlf", autocrlf], cwd=root, check=True)
                subprocess.run(["git", "add", "."], cwd=root, check=True)
                subprocess.run(["git", "-c", "user.name=t", "-c", "user.email=t@t",
                                "commit", "-qm", "base"], cwd=root, check=True)
                bundle = native_module.bundle(native_module.generate(p, "pulse", [], None, LOGIC))
                extra = native_module.bundle([("extra.txt", None, "extra\n")])
                bad = dict(bundle, diff_base64=base64.b64encode(
                    base64.b64decode(bundle["diff_base64"]) +
                    base64.b64decode(extra["diff_base64"])).decode())
                with self.assertRaisesRegex(carry_over.CarryError, "diff paths"):
                    carry_over.carry(p, "4"*32, bad)
                self.assertFalse((p / "extra.txt").exists())
                if nested:
                    (root / "rules.json").write_text("staged outside\n")
                    subprocess.run(["git", "add", "rules.json"], cwd=root, check=True)
                    with self.assertRaisesRegex(carry_over.CarryError, "uncommitted"):
                        carry_over.carry(p, "4"*32, bundle)
                    subprocess.run(["git", "checkout", "HEAD", "--", "rules.json"], cwd=root, check=True)
                result = carry_over.carry(p, "4"*32, bundle)
                self.assertEqual(result["status"], "applied")
                self.assertTrue((p / "native/pulse/CMakeLists.txt").is_file())
                self.assertIn("add_subdirectory(pulse)", (p / "native/CMakeLists.txt").read_text())
                for entry in bundle["files"]:
                    name = (p / entry["path"]).relative_to(root).as_posix()
                    blob = subprocess.check_output(["git", "show", "HEAD:" + name], cwd=root)
                    self.assertEqual(hashlib.sha256(blob).hexdigest(), entry["sha256"])
                    self.assertEqual(len(blob), entry["bytes"])
                    expected = blob.replace(b"\n", b"\r\n") if autocrlf == "true" else blob
                    self.assertEqual((p / entry["path"]).read_bytes(), expected)
                if nested:
                    self.assertEqual((root / "rules.json").read_text(), "outside\n")
                    self.assertFalse((root / "native").exists())

    def test_manifest_verifies_exact_index_and_only_checkout_eol(self):
        blob = b"line 1\nline 2\n"
        entry = {"bytes": len(blob), "sha256": hashlib.sha256(blob).hexdigest()}
        self.assertTrue(carry_over.matches_manifest(entry, blob, blob))
        self.assertTrue(carry_over.matches_manifest(entry, blob, b"line 1\r\nline 2\r\n"))
        for bad in (None, b"line 1\r\nline 2\n", b"line 1 \r\nline 2\r\n",
                    b"line 1\nline 3\n", b"line 1\nline 2"):
            self.assertFalse(carry_over.matches_manifest(entry, blob, bad))
        self.assertFalse(carry_over.matches_manifest(entry, b"line 1\r\nline 2\r\n", blob))
        self.assertFalse(carry_over.matches_manifest(dict(entry, sha256="0"*64), blob, blob))

    def test_explicit_checkout_eol_attribute(self):
        with tempfile.TemporaryDirectory() as tmp:
            p = self.repo(tmp)
            root = p.parent
            subprocess.run(["git", "config", "core.autocrlf", "false"], cwd=root, check=True)
            (p / ".gitattributes").write_bytes(b"*.txt text eol=crlf\n")
            subprocess.run(["git", "add", "."], cwd=root, check=True)
            subprocess.run(["git", "-c", "user.name=t", "-c", "user.email=t@t",
                            "commit", "-qm", "attributes"], cwd=root, check=True)
            bundle = native_module.bundle([("new.txt", None, "hello\nworld\n")])
            result = carry_over.carry(p, "5"*32, bundle)
            self.assertEqual(result["status"], "applied")
            self.assertEqual((p / "new.txt").read_bytes(), b"hello\r\nworld\r\n")
            self.assertEqual(subprocess.check_output(["git", "show", "HEAD:game/new.txt"], cwd=root),
                             b"hello\nworld\n")


if __name__=="__main__":
    unittest.main()
