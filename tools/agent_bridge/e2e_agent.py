#!/usr/bin/env python3
"""Scripted reference agent for the Agent Bridge end-to-end check (and a minimal wake command).

It is an ordinary MCP client: it launches server.py over stdio from the bridge's mcp.json, exactly as
an AI agent would, and uses only the agent tools:

  markup_wait_feedback / markup_list_feedback -> markup_get_feedback -> markup_get_screenshot
  -> livepatch_propose (Material: brighter base colour of the first advertised material target;
     or any --kind/--target/--payload-file, e.g. a UI file for Kind Ui or a packed Logic/Object patch)
  -> livepatch_list_results (until the device reports a terminal receipt, with --wait-receipt).

It never applies, accepts or approves anything; the device owner previews and accepts on the device.
Use it as `run_bridge.py start --wake "python3 tools/agent_bridge/e2e_agent.py"` or run it by hand.
Prints only ids, statuses and the chosen target; no task text, images or credentials.
"""
import argparse
import asyncio
import base64
import json
import os
import re
import secrets
import sys
import time
from pathlib import Path

MATERIAL_LINE = re.compile(r"^(material:\d+:\d+:\d+) (\{.*\})\s*$", re.M)


def default_home():
    env = os.environ.get("AIVERSE_BRIDGE_HOME")
    return Path(env).expanduser() if env else Path.home() / ".aiverse" / "agent-bridge"


def tool_json(result):
    if getattr(result, "isError", False):
        text = " ".join(getattr(c, "text", "") for c in result.content)
        raise RuntimeError("tool error: " + text[:300])
    sc = getattr(result, "structuredContent", None)
    if sc is None:
        sc = getattr(result, "structured_content", None)   # newer MCP SDK field name
    if sc is not None:
        return sc.get("result", sc) if isinstance(sc, dict) and set(sc) == {"result"} else sc
    texts = [json.loads(c.text) for c in result.content if getattr(c, "type", "") == "text"]
    if len(texts) == 1:
        return texts[0]
    return texts or None   # a list result may arrive as one text item per element


def material_patch(task, factor):
    """First Material candidate with plain PBR scalars -> brighter base colour (same publication/version)."""
    for target, raw in MATERIAL_LINE.findall(task):
        try:
            cur = json.loads(raw)
        except ValueError:
            continue
        if not {"publication", "version", "baseColor", "roughness", "metallic"} <= set(cur):
            continue
        color = [min(1.0, max(0.05, float(c)) * factor) for c in cur["baseColor"]]
        payload = {"publication": cur["publication"], "version": cur["version"], "baseColor": color,
                   "roughness": float(cur["roughness"]), "metallic": float(cur["metallic"])}
        return target, payload, cur
    return None, None, None


async def run(args):
    from mcp import ClientSession, StdioServerParameters
    from mcp.client.stdio import stdio_client
    home = Path(args.home).expanduser() if args.home else default_home()
    cfg = json.loads((home / "mcp.json").read_text())["mcpServers"]["aiverse-bridge"]
    params = StdioServerParameters(command=cfg["command"], args=cfg["args"])
    async with stdio_client(params) as (r, w):
        async with ClientSession(r, w) as mcp:
            await mcp.initialize()
            tools = {t.name for t in (await mcp.list_tools()).tools}
            print("agent: MCP tools", len(tools), "markup_wait_feedback" in tools, flush=True)
            fid = args.feedback or os.environ.get("AIVERSE_FEEDBACK_ID", "")
            if not fid:
                got = tool_json(await mcp.call_tool("markup_wait_feedback",
                                                    {"after": args.after, "timeout_s": args.wait}))
                if not got["feedback"]:
                    print("agent: no feedback within %d s" % args.wait, flush=True)
                    return 3
                fid = got["feedback"][-1]["id"]
            listed = tool_json(await mcp.call_tool("markup_list_feedback", {}))
            print("agent: markup_list_feedback ->", len(listed), "item(s); feedback", fid, flush=True)
            fb = tool_json(await mcp.call_tool("markup_get_feedback", {"feedback_id": fid}))
            shot = await mcp.call_tool("markup_get_screenshot", {"feedback_id": fid, "marked": True})
            images = [c for c in shot.content if getattr(c, "type", "") == "image"]
            png = base64.b64decode(images[0].data) if images else b""
            print("agent: markup_get_feedback tick=%s epoch=%s task=%d chars; marked screenshot %d bytes PNG=%s" %
                  (fb["tick"], fb["epoch"], len(fb["task"]), len(png), png[:4] == b"\x89PNG"), flush=True)
            if args.save_dir:
                d = Path(args.save_dir)
                d.mkdir(parents=True, exist_ok=True)
                (d / "agent-marked.png").write_bytes(png)
                targets = [t for t, _ in MATERIAL_LINE.findall(fb["task"])]
                (d / "agent-targets.json").write_text(json.dumps(targets))
            if args.kind:
                # Any typed patch prepared by a packer (pack_object.py, pack_logic.py, ...) or a UI file (Kind Ui).
                if args.save_dir:
                    (Path(args.save_dir) / "agent-task.txt").write_text(fb["task"])
                if args.target_from_task and args.target_from_task not in fb["task"]:
                    print("agent: %s not advertised in the task: nothing proposed" % args.target_from_task, flush=True)
                    return 4
                if args.module:
                    # Web Debug dynamic build (livepatch-web-code): upload the side module, propose its hash.
                    up = tool_json(await mcp.call_tool("livepatch_upload_module", {
                        "module_id": args.target[5:],
                        "wasm_base64": base64.b64encode(Path(args.module).read_bytes()).decode()}))
                    print("agent: livepatch_upload_module %s sha256 %s (%d bytes)" %
                          (args.target, up["sha256"][:16], up["bytes"]), flush=True)
                    raw = json.dumps(up["payload"]).encode()
                else:
                    raw = Path(args.payload_file).read_bytes()
                pid = secrets.token_hex(16)
                res = tool_json(await mcp.call_tool("livepatch_propose", {
                    "feedback_id": fid, "patch_id": pid, "kind": args.kind, "target": args.target,
                    "payload_base64": base64.b64encode(raw).decode(),
                    "note": args.note or ("%s patch of %s; preview it, then Accept or Rollback." % (args.kind, args.target))}))
                print("agent: livepatch_propose %s %s %s (%d bytes) => %s" %
                      (pid, args.kind, args.target, len(raw), res.get("status")), flush=True)
                return await wait_receipt(mcp, pid, args.wait_receipt)
            target, payload, cur = material_patch(fb["task"], args.factor)
            if not target:
                print("agent: no Material scalar target advertised in the task: nothing proposed", flush=True)
                return 4
            pid = secrets.token_hex(16)
            res = tool_json(await mcp.call_tool("livepatch_propose", {
                "feedback_id": fid, "patch_id": pid, "kind": "Material", "target": target,
                "payload_base64": base64.b64encode(json.dumps(payload).encode()).decode(),
                "note": "Brightened the base colour of %s by %.0f%%; preview it, then Accept or Rollback." %
                        (target, (args.factor - 1) * 100)}))
            print("agent: livepatch_propose %s Material %s baseColor %s -> %s => %s" %
                  (pid, target, [round(c, 3) for c in cur["baseColor"]], [round(c, 3) for c in payload["baseColor"]],
                   res.get("status")), flush=True)
            return await wait_receipt(mcp, pid, args.wait_receipt)


async def wait_receipt(mcp, pid, seconds):
    if not seconds:
        return 0
    deadline = time.monotonic() + seconds
    while time.monotonic() < deadline:
        results = tool_json(await mcp.call_tool("livepatch_list_results", {}))
        mine = [x for x in results if x["id"] == pid]
        if mine and mine[0]["status"] != "queued":
            print("agent: livepatch_list_results %s status=%s receipt=%r" %
                  (pid, mine[0]["status"], mine[0]["receipt"]), flush=True)
            return 0 if mine[0]["status"] == "accepted" else 5
        await asyncio.sleep(3)
    print("agent: no device receipt within %d s" % seconds, flush=True)
    return 6


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("--home")
    p.add_argument("--feedback", help="Feedback id (default: $AIVERSE_FEEDBACK_ID or wait for the next one)")
    p.add_argument("--wait", type=int, default=300, help="Seconds to wait for feedback")
    p.add_argument("--after", type=int, default=0, help="Only feedback created after this unix time (several edits on one pause: start each agent with the current time)")
    p.add_argument("--factor", type=float, default=1.6, help="Base colour multiplier")
    p.add_argument("--wait-receipt", type=int, default=0, help="Seconds to wait for the device receipt")
    p.add_argument("--kind", help="Propose this patch kind instead of the Material default (e.g. Ui, Logic, Object)")
    p.add_argument("--target", help="Target for --kind (e.g. ui:hud.rml, code:<id>, native:<id>, rules, world)")
    p.add_argument("--payload-file", help="Exact payload bytes for --kind (a packer's output or a UI file's text)")
    p.add_argument("--module", help="With --kind Logic --target code:<id>: a WebAssembly side module for a web Debug "
                                     "build; uploaded with livepatch_upload_module, the payload names its hash")
    p.add_argument("--target-from-task", help="Refuse unless the device advertised this text in the task")
    p.add_argument("--note", default="", help="Short reply shown in MARKUP next to the proposal")
    p.add_argument("--save-dir", help="Save the marked screenshot the agent received (evidence)")
    args = p.parse_args()
    if args.module and not (args.kind == "Logic" and (args.target or "").startswith("code:")):
        p.error("--module needs --kind Logic --target code:<id>")
    if args.kind and not (args.target and (args.payload_file or args.module)):
        p.error("--kind needs --target and --payload-file (or --module)")
    sys.exit(asyncio.run(run(args)))


if __name__ == "__main__":
    main()
