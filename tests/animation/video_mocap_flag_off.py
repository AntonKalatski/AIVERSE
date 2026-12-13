"""MIMIC video mocap: with AIVERSE_VIDEO_MOCAP=OFF (the default until 4.2.0) the MCP server registers no mocap_* tools.

Usage: video_mocap_flag_off.py <aiversemcp-binary> <engine-root>"""
import json, subprocess, sys
binary, root = sys.argv[1:]
lines = ['{"jsonrpc":"2.0","id":1,"method":"initialize","params":{"protocolVersion":"2024-11-05","capabilities":{},"clientInfo":{"name":"t","version":"1"}}}',
         '{"jsonrpc":"2.0","method":"notifications/initialized","params":{}}', '{"jsonrpc":"2.0","id":2,"method":"tools/list","params":{}}']
out = subprocess.run([binary, '--engine', root, '--no-editor', '--port', '0'], input='\n'.join(lines) + '\n', text=True, capture_output=True, timeout=60).stdout
tools = [t['name'] for l in out.splitlines() for r in [json.loads(l)] if r.get('id') == 2 for t in r['result']['tools']]
assert tools and not [t for t in tools if t.startswith("mocap_")], 'flag OFF must not register mocap_* tools'
print(f'flag OFF: {len(tools)} tools, no mocap_* operations')
