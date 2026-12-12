import base64
import hashlib
import json
import pathlib
import sys
import tempfile
import unittest

sys.path.insert(0,str(pathlib.Path(__file__).resolve().parents[2]/"tools"/"agent_bridge"))
from store import Store, BridgeError, project_path
import lua_policy

IMAGE=base64.b64encode(b"\x89PNG\r\n\x1a\n\x00\x00\x00\x0dIHDR"+
                       (1).to_bytes(4,"big")*2+b"\x08\x06\x00\x00\x00"+b"\x00"*4).decode()
PAYLOAD=base64.b64encode(b"candidate").decode()
DIFF=base64.b64encode(b"--- a/native/income/Income.cpp\n+++ b/native/income/Income.cpp\n").decode()


def entry(path, data=b"x"):
    return {"path":path,"sha256":hashlib.sha256(data).hexdigest(),"bytes":len(data)}


class CarryOverTests(unittest.TestCase):
    def setUp(self):
        self.tmp=tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.store=Store(pathlib.Path(self.tmp.name)/"bridge.sqlite")
        s=self.store.create_session("a"*40,"b"*64)
        self.agent,self.device=s["agent_token"],s["device_token"]
        self.fb="1"*32
        self.store.submit_feedback(self.device,self.fb,1,7,42,0,"make income faster",IMAGE,IMAGE)

    def patch(self, pid, status):
        self.store.propose_patch(self.agent,self.fb,pid,"PresentationSettings","prisma-graph:3",PAYLOAD)
        if status: self.store.report_patch(self.device,pid,status,"receipt")

    def test_accepted_patch_carries_over(self):
        pid="2"*32
        self.patch(pid,"accepted")
        files=[entry("native/income/Income.cpp"),entry("native/income/CMakeLists.txt"),entry("ui/hud.lua")]
        self.assertEqual(self.store.record_project_patch(self.agent,pid,files,DIFF)["status"],"proposed")
        self.assertEqual(self.store.record_project_patch(self.agent,pid,list(reversed(files)),DIFF)["status"],"proposed")
        with self.assertRaises(BridgeError): self.store.record_project_patch(self.agent,pid,files[:1],DIFF)
        with self.assertRaises(BridgeError): self.store.record_project_patch(self.device,pid,files,DIFF)
        with self.assertRaises(BridgeError): self.store.mark_project_patch(self.agent,pid,"carried_over","c"*40,"build-1")
        with self.assertRaises(BridgeError): self.store.mark_project_patch(self.agent,pid,"applied","short")
        self.assertEqual(self.store.mark_project_patch(self.agent,pid,"applied","c"*40)["status"],"applied")
        with self.assertRaises(BridgeError): self.store.mark_project_patch(self.agent,pid,"carried_over","d"*40,"build-1")
        with self.assertRaises(BridgeError): self.store.mark_project_patch(self.agent,pid,"carried_over","c"*40,"../x")
        self.assertEqual(self.store.mark_project_patch(self.agent,pid,"carried_over","c"*40,"build-1")["status"],"carried_over")
        with self.assertRaises(BridgeError): self.store.mark_project_patch(self.agent,pid,"refused")
        thread=self.store.history(self.agent,self.fb)
        item=thread["patches"][0]
        self.assertEqual((item["status"],item["project_patch"]["status"],item["project_patch"]["build"]),
                         ("accepted","carried_over","build-1"))
        self.assertEqual([f["path"] for f in item["project_patch"]["files"]],sorted(f["path"] for f in files))

    def test_rollback_and_pending_leave_no_project_patch(self):
        for pid,status in (("3"*32,"rolled_back"),("4"*32,"rejected"),("5"*32,"failed"),("6"*32,None)):
            self.patch(pid,status)
            with self.assertRaises(BridgeError):
                self.store.record_project_patch(self.agent,pid,[entry("native/m/M.cpp")],DIFF)
        self.assertTrue(all("project_patch" not in p for p in self.store.history(self.agent,self.fb)["patches"]))

    def test_policy_and_paths(self):
        pid="7"*32
        self.patch(pid,"accepted")
        for bad in ("scripts/game.lua","maps/../x.json","/abs/x.cpp","C:/x.cpp","a\\b.cpp","native/m/mod.dylib","./x"):
            with self.assertRaises(BridgeError,msg=bad):
                self.store.record_project_patch(self.agent,pid,[entry(bad)],DIFF)
        with self.assertRaises(BridgeError):
            self.store.record_project_patch(self.agent,pid,[entry("rules.json"),entry("rules.json")],DIFF)
        self.assertTrue(project_path("maps/arena.json") and not project_path(""))

    def test_lua_twin_travels_only_with_its_cpp(self):
        # LivePatch Stage 39: native/<module>/<id>.twin.lua is carried with that module's C++ change, never alone.
        pid="8"*32
        self.patch(pid,"accepted")
        for bad in ([entry("native/pulse/pulse.twin.lua")],
                    [entry("native/pulse/pulse.twin.lua"),entry("native/other/Other.cpp")],
                    [entry("native/pulse.twin.lua"),entry("native/sub/Pulse.cpp")],
                    [entry("scripts/pulse.twin.lua"),entry("native/pulse/Pulse.cpp")]):
            with self.assertRaises(BridgeError,msg=str(bad)):
                self.store.record_project_patch(self.agent,pid,bad,DIFF)
        ok=[entry("native/pulse/Pulse.cpp"),entry("native/pulse/pulse.twin.lua")]
        self.assertEqual(self.store.record_project_patch(self.agent,pid,ok,DIFF)["status"],"proposed")
        pid2="9"*32
        self.patch(pid2,"accepted")
        root=[entry("native/Income.cpp"),entry("native/income.twin.lua")]   # single module at the native/ root
        self.assertEqual(self.store.record_project_patch(self.agent,pid2,root,DIFF)["status"],"proposed")

    def test_lua_policy_twin_note(self):
        root=pathlib.Path(self.tmp.name)/"twins"
        (root/"native"/"pulse").mkdir(parents=True)
        (root/"native"/"pulse"/"pulse.twin.lua").write_text("function tick(s) end\n")
        (root/"rules.json").write_text("{}")
        self.assertEqual([(f["level"],f["rule"]) for f in lua_policy.audit(root)],[("note","lua-twin")])
        self.assertEqual(lua_policy.main([str(root)]),0)
        (root/"rules.json").write_text(json.dumps({"scripts":["native/pulse/pulse.twin.lua"]}))
        self.assertIn(("error","gameplay-lua"),[(f["level"],f["rule"]) for f in lua_policy.audit(root)])

    def test_lua_policy_audit(self):
        root=pathlib.Path(self.tmp.name)/"project"
        (root/"maps").mkdir(parents=True)
        (root/"ui").mkdir()
        (root/"scripts"/"view").mkdir(parents=True)
        (root/"rules.json").write_text(json.dumps({"scripts":["scripts/game.lua"],"viewScripts":["scripts/view/hud.lua","ui/menu.lua"]}))
        (root/"maps"/"a.json").write_text(json.dumps({"scripts":["scripts/map.lua"]}))
        for f in ("scripts/game.lua","scripts/map.lua","scripts/view/hud.lua","ui/menu.lua","ui/extra.lua","scripts/stray.lua"):
            (root/f).write_text("-- x\n")
        found={(f["rule"],f.get("script",f["file"])) for f in lua_policy.audit(root)}
        self.assertEqual(found,{("gameplay-lua","scripts/game.lua"),("gameplay-lua","scripts/map.lua"),
                                ("presentation-lua","scripts/view/hud.lua"),("unclassified-lua","scripts/stray.lua")})
        self.assertEqual(lua_policy.main([str(root)]),1)
        (root/"rules.json").write_text(json.dumps({"viewScripts":["ui/menu.lua"]}))
        (root/"maps"/"a.json").write_text("{}")
        for f in ("scripts/game.lua","scripts/map.lua","scripts/view/hud.lua","scripts/stray.lua"):
            (root/f).unlink()
        self.assertEqual(lua_policy.audit(root),[])
        self.assertEqual(lua_policy.main([str(root)]),0)

    def test_lua_policy_repository_projects(self):
        repo=pathlib.Path(__file__).resolve().parents[2]
        lab=lua_policy.audit(repo/"tests"/"checksums"/"games"/"lua_lab")
        self.assertEqual([f["rule"] for f in lab],["exempt-project"])
        self.assertEqual(lua_policy.main([str(repo/"tests"/"checksums"/"games"/"lua_lab")]),0)
        # gameplay ported to C++ native modules (2026-12-05): no simulation Lua left
        ported=[repo/"examples"/"genres"/"rts"/g for g in ("idle","city-builder","tower-defense","colony","survival",
                                                           "survivors","moba","action-rpg")]
        ported+=[repo/"demos"/d for d in ("order-upgrade","campaign-encounter","selection-targeting")]
        for project in ported:
            errors=[f for f in lua_policy.audit(project) if f["level"]=="error"]
            self.assertEqual(errors,[],project.name)
            self.assertTrue((project/"native"/"CMakeLists.txt").is_file(),project.name)


if __name__=="__main__":
    unittest.main()
