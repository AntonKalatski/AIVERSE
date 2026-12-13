#!/usr/bin/env python3
"""Registration scanning must recognize formatted C++ without exempting tools."""
import importlib.util
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
spec = importlib.util.spec_from_file_location("skill_audit", ROOT / "tools/skills/audit.py")
audit = importlib.util.module_from_spec(spec)
spec.loader.exec_module(audit)


class RegistrationTests(unittest.TestCase):
    def test_multiline_and_existing_registration_forms(self):
        source = '''
        ws.registerOp({
            "building_list_styles",
            "List styles"
        });
        ws.registerOp ( {
            "building_generate",
            "Generate a building"
        });
        ws.registerOp({"map_get", "Legacy compact registration"});
        add("material_set", callback);
        addForest(
            "forest_create", callback);
        addLinked ("graph_read", callback);
        registerNativeSimulationCheck(ws, {
            "sim_check", callback
        });
        unregisterOp({"not_a_registration", "No"});
        const char* text = "unregistered_tool";
        '''
        self.assertEqual(set(audit.REG.findall(source)), {
            "building_list_styles", "building_generate", "map_get",
            "material_set", "forest_create", "graph_read", "sim_check",
        })

    def test_only_direct_range_registrations_count(self):
        source = """
        for (auto name : {"modeling_undo", "modeling_redo"})
            add(name, "Edit history", callback);
        for (auto op : {"rig_get", "animation_get"}) { add(op, callback); }
        for (auto name : {"unused_tool"}) add(other, callback);
        for (auto name : {"logged_tool"}) log(name, callback);
        // for (auto name : {"old_tool"}) add(name, callback);
        """
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder)
            (root / "apps").mkdir()
            (root / "apps/Ops.cpp").write_text(source, encoding="utf-8")
            self.assertEqual(audit.mcp_tools(root), {
                "modeling_undo", "modeling_redo", "rig_get", "animation_get",
            })

    def test_registered_tools_are_discovered(self):
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder)
            apps = root / "apps" / "editor" / "core"
            apps.mkdir(parents=True)
            (apps / "Operations.cpp").write_text(
                'ws.registerOp({\n    "building_generate",\n    "Generate"\n});\n',
                encoding="utf-8")
            self.assertEqual(audit.mcp_tools(root), {"building_generate"})


if __name__ == "__main__":
    unittest.main()
