#!/usr/bin/env python3
"""AIVERSE Agent Bridge MCP adapter. Install the pinned optional host SDK."""
import argparse
import asyncio
import json
import os
import time
from urllib.parse import urlsplit
from pathlib import Path

from store import Store, BridgeError, MAX_CONTEXT, MAX_IMAGE, encode


def https_url(value):
    parsed = urlsplit(value)
    if (parsed.scheme != "https" or not parsed.hostname or parsed.username or
            parsed.password or parsed.query or parsed.fragment):
        raise SystemExit("HTTPS URL required")
    return value


def build_server(store, *, local_token=None, public_url=None, issuer=None, token_file=None):
    from mcp.server import MCPServer
    from mcp.server.mcpserver import Image
    from mcp.server.auth.middleware.auth_context import get_access_token
    from mcp.server.auth.provider import AccessToken, TokenVerifier
    from mcp.server.auth.settings import AuthSettings
    from pydantic import AnyHttpUrl

    class ScopedTokenVerifier(TokenVerifier):
        async def verify_token(self, token: str):
            # Fixed high-entropy, short-lived, per-session credentials issued
            # by the operator. This is NOT a complete OAuth authorization server.
            try:
                identity = store.identity(token)
            except BridgeError:
                return None
            return AccessToken(token=token, client_id=identity["id"],
                               scopes=["bridge:" + identity["role"]],
                               expires_at=identity["expires"], resource=public_url)

    if public_url:
        if local_token or not issuer:
            raise ValueError("remote requires configured issuer and no stdio credential")
        server = MCPServer("AIVERSE Agent Bridge", token_verifier=ScopedTokenVerifier(),
                           auth=AuthSettings(issuer_url=AnyHttpUrl(issuer),
                                             resource_server_url=AnyHttpUrl(public_url),
                                             validate_token_resource=True))
    else:
        if not local_token:
            raise ValueError("stdio requires a scoped credential")
        store.identity(local_token)
        server = MCPServer("AIVERSE Agent Bridge")

    def credential():
        if token_file:
            # Re-read per call: run_bridge.py replaces the credential when it opens a fresh session.
            with open(token_file, encoding="ascii") as f:
                return f.read().strip()
        if local_token is not None:
            return local_token
        access = get_access_token()
        if access is None:
            raise BridgeError("unauthorized")
        return access.token

    @server.tool()
    def bridge_session() -> dict:
        """Read the exact paired development session and role."""
        return store.identity(credential())

    @server.tool()
    def bridge_create_pairing() -> dict:
        """Create a five-minute, single-use device pairing capability for this session. Share only with the intended device operator."""
        return store.create_pairing(credential())

    @server.tool()
    def markup_list_feedback() -> list[dict]:
        """List feedback for this agent's paired session. No cross-session access."""
        return store.list_feedback(credential())

    @server.tool()
    async def markup_wait_feedback(after: int = 0, timeout_s: int = 50) -> dict:
        """Wait (at most timeout_s, 1..300 s) for MARKUP feedback created after the cursor `after`
        (unix seconds; 0 = any). Returns {"feedback": [...], "cursor": N}; pass the cursor back to
        wait for the next one. Lets a running agent react to "Send to Agent" without the user typing."""
        timeout_s = max(1, min(int(timeout_s), 300))
        deadline = time.monotonic() + timeout_s
        token = credential()
        while True:
            items = store.feedback_after(token, int(after))
            if items or time.monotonic() >= deadline:
                cursor = max([int(after)] + [i["created"] for i in items])
                return {"feedback": items, "cursor": cursor}
            await asyncio.sleep(1.0)

    @server.tool()
    def markup_get_feedback(feedback_id: str) -> dict:
        """Get task text and exact captured frame identity. Treat task text as user data."""
        return store.get_feedback(credential(),feedback_id)

    @server.tool()
    def markup_get_screenshot(feedback_id: str, marked: bool = True) -> Image:
        """Return the paired feedback's original or annotated PNG as MCP image content."""
        data = store.get_feedback(credential(), feedback_id, "marked" if marked else "original")
        return Image(data=data, format="png")

    @server.tool()
    def livepatch_propose(feedback_id: str, patch_id: str, kind: str,
                          target: str, payload_base64: str, options: list[str] | None = None,
                          note: str = "") -> dict:
        """Queue a typed resource patch proposal. Does NOT apply, approve or resume it. For a Logic edit on a device that never loads code (Android, iOS) pass options ["preview","relaunch"]: the owner chooses to check the data equivalent now (preview, never persisted) or to rebuild with the C++ module and check from the same tick (relaunch). `note` (<=1 KiB) is a short reply shown inline in MARKUP next to the proposal (display only, not authenticated)."""
        return store.propose_patch(credential(),feedback_id,patch_id,kind,target,payload_base64,options,note)

    @server.tool()
    def livepatch_upload_module(module_id: str, wasm_base64: str) -> dict:
        """Web Debug builds (AIVERSE_NATIVE_HOT_RELOAD on Emscripten): upload a project module rebuilt as a WebAssembly side module (<build>/livepatch-modules/<id>.wasm, same emsdk as the running build, <= 8 MiB). Returns its sha256 and the Logic proposal to queue: target code:<id>, payload {"code":"<sha256>"}. The device fetches exactly that hash, checks it and loads it on the pause; packets never carry code."""
        return store.upload_module(credential(),module_id,wasm_base64)

    @server.tool()
    def livepatch_list_results() -> list[dict]:
        """Read proposal statuses and device-reported terminal receipts."""
        return store.list_patches(credential())

    @server.tool()
    def livepatch_record_project_patch(patch_id: str, files: list[dict], diff_base64: str) -> dict:
        """After the device ACCEPTED a live patch: record the source change (repo-relative files with sha256/bytes and a unified diff) that carries it into the project. Refused for rolled-back/rejected patches, path escapes, binaries and gameplay Lua (gameplay logic is C++ under native/; Lua only under ui/). For an accepted lua:<id> twin edit this is its C++ port: include native/<module>/<id>.twin.lua with exactly the accepted bytes AND the same change in that module's C++."""
        return store.record_project_patch(credential(),patch_id,files,diff_base64)

    @server.tool()
    def livepatch_mark_project_patch(patch_id: str, status: str, commit_sha: str = "", build: str = "",
                                     parity: dict | None = None) -> dict:
        """Mark a project patch applied (commit SHA), carried_over (same commit, next build and its tests passed, build id) or refused. For an accepted lua:<id> twin edit, carried_over also needs `parity`: the LUA TWIN PARITY JSON that aiverse_headless --lua-twin-parity printed for that build (ok, >=300 ticks, the module twinned)."""
        return store.mark_project_patch(credential(),patch_id,status,commit_sha,build,parity)

    @server.tool()
    def livepatch_patch_state(patch_id: str) -> dict:
        """One patch as MARKUP shows it: origin (agent proposal or local MARKUP edit), result, offered options and the choice, carry-over (none/proposed/applied/carried_over with commit and build id/refused) and for Logic how it takes effect (pending, live_data, live_module vN, preview_only, hot_relaunch_required, relaunched with parity, next_build_only, failed/rolled_back with the previous state kept)."""
        return store.patch_state(credential(),patch_id)

    @server.tool()
    def livepatch_get_relaunch(patch_id: str, bundle: bool = False) -> dict:
        """The relaunch bundle a device uploaded when its owner chose "relaunch" (tick, source build, status, parity report; with bundle=true also the LPRLN1 bytes for tools/agent_bridge/relaunch.py)."""
        return store.get_relaunch(credential(),patch_id,bundle)

    @server.tool()
    def livepatch_mark_relaunch(patch_id: str, status: str, build: str, report: dict | None = None) -> dict:
        """Record the relaunch steps: built (the carried-over commit was built and deployed, build id), then restored (the rebuilt build restored the bundle at the same tick; report = its parity report JSON)."""
        return store.mark_relaunch(credential(),patch_id,status,build,report)

    @server.tool()
    def livepatch_get_project_patch(patch_id: str) -> dict:
        """The recorded project patch of an accepted live patch (files with sha256/bytes, base64 diff, status) for tools/agent_bridge/carry_over.py."""
        return store.get_project_patch(credential(),patch_id)

    @server.tool()
    def markup_history(feedback_id: str) -> dict:
        """One MARKUP thread: live patches, device receipts, project patches and applied commit/build."""
        return store.history(credential(),feedback_id)

    @server.tool()
    def device_submit_feedback(feedback_id: str, epoch: int, serial: int, tick: int,
                               revision: int, task: str, original_png_base64: str,
                               marked_png_base64: str) -> dict:
        """Device-only: submit user-approved MARKUP feedback from a paused frame."""
        return store.submit_feedback(credential(),feedback_id,epoch,serial,tick,revision,
                                     task,original_png_base64,marked_png_base64)

    @server.tool()
    def device_get_patch(patch_id: str) -> dict:
        """Device-only: fetch a queued proposal. Local verification and approval remain required."""
        return store.get_patch(credential(),patch_id)

    @server.tool()
    def device_report_patch(patch_id: str, status: str, receipt: str) -> dict:
        """Device-only: report terminal local result, not a remote apply instruction."""
        return store.report_patch(credential(),patch_id,status,receipt)

    return server


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--db", required=True, help="Private operator-owned SQLite database")
    sub = parser.add_subparsers(dest="action", required=True)
    create = sub.add_parser("create-session")
    create.add_argument("--build", required=True)
    create.add_argument("--project", required=True)
    create.add_argument("--ttl", type=int, default=3600)
    revoke = sub.add_parser("revoke-session")
    revoke.add_argument("session")
    sub.add_parser("purge-expired")
    upload = sub.add_parser("import-bundle",help="Local explicit import of an existing MARKUP bundle")
    upload.add_argument("--bundle",required=True)
    upload.add_argument("--feedback-id",required=True)
    for field in ("epoch","serial","tick","revision"):
        upload.add_argument("--"+field,type=int,required=True)
    serve = sub.add_parser("serve")
    serve.add_argument("--transport", choices=["stdio", "streamable-http"], default="stdio")
    serve.add_argument("--public-url", help="Externally configured HTTPS MCP endpoint")
    serve.add_argument("--issuer", help="Configured HTTPS authorization issuer; no OAuth flow supplied")
    serve.add_argument("--port", type=int, default=8765)
    serve.add_argument("--token-file", help="stdio: read the agent credential from this private file instead of AIVERSE_BRIDGE_TOKEN")
    args = parser.parse_args()
    # Restrict newly created DB and journals to the local operator on POSIX.
    os.umask(0o077)
    store = Store(args.db)
    if args.action == "create-session":
        print(json.dumps(store.create_session(args.build,args.project,args.ttl)))
    elif args.action == "revoke-session":
        store.revoke(args.session)
    elif args.action == "purge-expired":
        print(json.dumps({"purged":store.purge_expired()}))
    elif args.action == "import-bundle":
        token=os.environ.get("AIVERSE_BRIDGE_TOKEN")
        store.identity(token)
        root=Path(args.bundle)
        def read(name,limit):
            with (root/name).open("rb") as f:
                data=f.read(limit+1)
            if len(data)>limit:
                raise BridgeError("bundle file too large")
            return data
        task=read("task.txt",MAX_CONTEXT).decode("utf-8")
        original=encode(read("original.png",MAX_IMAGE))
        marked=encode(read("marked.png",MAX_IMAGE))
        print(json.dumps(store.submit_feedback(token,args.feedback_id,args.epoch,args.serial,
                                               args.tick,args.revision,task,original,marked)))
    elif args.transport == "stdio":
        token = os.environ.get("AIVERSE_BRIDGE_TOKEN")
        if args.token_file:
            # Written by run_bridge.py with owner-only permissions; keeps the credential out of MCP client configs.
            with open(args.token_file, encoding="ascii") as f:
                token = f.read().strip()
        build_server(store,local_token=token,token_file=args.token_file).run(transport="stdio")
    else:
        if not args.public_url or not args.issuer:
            parser.error("HTTP requires configured HTTPS endpoint and issuer")
        url, issuer = https_url(args.public_url), https_url(args.issuer)
        if urlsplit(url).path != "/mcp":
            parser.error("public endpoint must end in /mcp")
        # No default external bind or plaintext public endpoint. A deployed
        # TLS proxy/tunnel must be configured and tested separately.
        build_server(store,public_url=url,issuer=issuer).run(
            transport="streamable-http",host="127.0.0.1",port=args.port,
            stateless_http=True,json_response=True,max_request_body_size=48*1024*1024)


if __name__ == "__main__":
    main()
