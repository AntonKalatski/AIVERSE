"""Send a batch of workspace operations to a fresh native MCP process."""
import json
from pathlib import Path
import subprocess

root=Path(__file__).resolve().parents[2]

def run(binary, project, edits, *, timeout=60):
    requests=[{"id":1,"method":"initialize","params":{"protocolVersion":"2024-11-05","capabilities":{},"clientInfo":{"name":"workspace-mcp-test","version":"1"}}},
              {"method":"notifications/initialized","params":{}}]
    for i,(name,args) in enumerate([("open_game",{"game":str(project)}),*edits],2):
        requests.append({"id":i,"method":"tools/call","params":{"name":name,"arguments":args}})
    proc=subprocess.run([binary,"--no-editor","--port","0","--engine",str(root)],
        input="".join(json.dumps({"jsonrpc":"2.0",**r})+"\n" for r in requests),
        text=True,encoding="utf-8",capture_output=True,timeout=timeout,check=True)
    by_id={row["id"]:row for line in proc.stdout.splitlines() if line.startswith("{") and "id" in (row:=json.loads(line))}
    def payload(i):
        result=by_id[i].get("result",{})
        if "error" in by_id[i] or result.get("isError"):return {"failure":by_id[i]}
        # A result with png_base64 arrives as an image block plus the rest as text (tools/mcp/main.cpp toContent).
        content=result["content"]
        out=json.loads(next(c["text"] for c in content if c.get("type")=="text"))
        image=next((c for c in content if c.get("type")=="image"),None)
        if image is not None:out["png_base64"]=image["data"]
        return out
    opened=payload(2)
    assert "failure" not in opened,opened
    return [payload(i) for i in range(3,len(edits)+3)]
