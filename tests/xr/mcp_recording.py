"""Exercise a built standalone XR MCP on synthetic data without devices."""

import argparse
import json
from pathlib import Path
import subprocess
import tempfile


def run(binary, project):
    (project / "game.json").write_text('{"name":"Lab","module":"game","rules":"rules.json"}')
    (project / "rules.json").write_text('{"types":{"unit":{"health":{"max":100}}}}')
    floor = dict(id=7, kind=0, pose=[0, -1, 0, 0, 0, 0, 1], extent=[2, 2])
    frames = [dict(t=0, tracking=1), dict(t=1, tracking=2, planes=[floor]),
              dict(t=3, tracking=2, planes=[floor])]
    # Playback orders by timestamp. The summary must use the same timeline.
    source = json.dumps(dict(format='aiverse-ar-recording', version=1, frames=frames[::-1]))
    data = project / "floor.json"
    data.write_text(source)
    (project / "invalid.json").write_text('{"format":"foreign"}')
    calls = []

    def queue(method, **params):
        calls.append(dict(jsonrpc="2.0", method=method, id=len(calls)+1, params=params))

    def tool(op, **arguments):
        queue("tools/call", name=op, arguments=arguments)

    queue("initialize", protocolVersion="2024-11-05", capabilities={},
          clientInfo={"name": "xr-mcp-recording", "version": "1"})
    queue("tools/list")
    tool("xr_bindings")
    tool("xr_ar_recording_info", path=data.name)
    ray = dict(path=data.name, origin=[0, 0, 0], direction=[0, -2, 0])
    tool("xr_ar_recording_hit", time=0.25, **ray)
    tool("xr_ar_recording_hit", time=1.5, **ray)
    tool("xr_ar_recording_info", path="invalid.json")
    tool("xr_ar_recording_info", path="../outside.json")
    tool("xr_ar_recording_hit", path=data.name, origin=[0, 0, 0], direction=[0, 0, 0])
    tool("xr_ar_recording_hit", **ray)  # Omitted time uses the last available frame.
    invalid = [dict(time=-1), dict(time="2"), dict(time=None), dict(origin=[0, "0", 0]),
               dict(direction=[False, -1, 0]), dict(origin={"x": 0, "y": 0, "z": 0})]
    for patch in invalid:
        tool("xr_ar_recording_hit", **dict(ray, **patch))
    (project.parent / "outside.json").write_text(source)
    requests = [json.dumps(msg) for msg in calls]
    requests.insert(1, '{"jsonrpc":"2.0","method":"notifications/initialized","params":{}}')
    result = subprocess.run([binary, "--engine", Path(__file__).resolve().parents[2],
                             "--no-editor", "--port", "0", "--game", project],
                            input="\n".join(requests)+"\n", capture_output=True, text=True,
                            cwd=project.parent, timeout=30)
    assert result.returncode == 0, result.returncode
    replies = {item["id"]: item["result"] for item in map(json.loads, result.stdout.splitlines())}
    assert {"xr_bindings", "xr_ar_recording_info", "xr_ar_recording_hit"} <= {
        op["name"] for op in replies[2]["tools"]}

    def value(index):
        assert not replies[index].get("isError"), index
        return json.loads(replies[index]["content"][0]["text"])

    assert {ctx["name"] for ctx in value(3)["asset"]["contexts"]} == {
        "XR.Locomotion", "XR.Interaction", "XR.UI"}
    info = value(4)
    assert (info["frames"], info["seconds"], info["trackedSeconds"]) == (3, 3, 2)
    assert info["planes"] == [dict(id=7, kind="floor", maxArea=4)]
    assert value(5)["hits"] == []
    assert value(6)["hits"] == [dict(plane=7, distance=1, kind="floor", point=[0, -1, 0])]
    assert value(10)["hits"] == value(6)["hits"]
    for index in (7, 8, 9, *range(11, 11 + len(invalid))):
        assert replies[index].get("isError"), index
    assert data.read_text() == source
    print("PASS standalone MCP XR bindings, recording, timed ray hits and invalid input rejection")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("binary", type=Path)
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix="xr-mcp-") as work:
        root = Path(work) / "Lab"
        root.mkdir()
        run(args.binary.resolve(), root)
