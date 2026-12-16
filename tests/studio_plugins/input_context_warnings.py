"""Exercise the actual HTML5 Input panel through an isolated native Studio and MCP."""
import argparse
import base64
from contextlib import ExitStack
import errno
import hashlib
import json
import os
from pathlib import Path
import shutil
import socket
import subprocess
import tempfile
import time

# Test-only widget automation. No hardware input is captured or simulated.
SCRIPT = """
export function activate(studio) {
  studio.ops.register('binding_probe', ({action}) => {
    document.querySelector('.tour__close')?.click();
    const context = [...document.querySelectorAll('.ptp__ctxhead input')].find(input => input.value === 'XR.UI')?.closest('.ptp__ctx');
    if (!context) return {};
    const hand = context.querySelectorAll('tbody tr')[1]?.querySelector('td:nth-child(4) select');
    if (hand && (action === 'left' || action === 'right')) {
      hand.value = action === 'left' ? '0' : '1';
      hand.dispatchEvent(new Event('change', {bubbles:true}));
    }
    const toolbar = [...document.querySelectorAll('.ptp__edhead button')];
    const button = text => toolbar.find(b => b.textContent.trim() === text);
    if (action === 'revert') button('Revert')?.click();
    if (action === 'save') button('Save')?.click();
    if (action === 'global') button('Check conflicts')?.click();
    if (action === 'scroll') context.scrollIntoView({block:'start'});
    const warning = context.querySelector('[data-binding-warning="XR.UI"]');
    const controls = [...context.querySelectorAll('tbody tr:first-child select')].map(e => e.getBoundingClientRect());
    const readable = controls.length === 4 && controls.every((box, i) => box.width > 68 &&
      controls.slice(0, i).every(b => b.right <= box.left || b.left >= box.right || b.bottom <= box.top || b.top >= box.bottom));
    return {hand:hand?.value, readable, active:context.querySelector('input[type=checkbox]')?.checked,
      warning:warning?.textContent ?? '', saved:button('Save')?.disabled,
      global:document.querySelector('[aria-label="Control conflicts"]')?.textContent ?? ''};
  });
}
"""


def stop(proc):
    if proc.poll() is None:
        proc.terminate()
        try:
            proc.wait(timeout=8)
        except subprocess.TimeoutExpired:
            proc.kill()
            proc.wait()


def until(test, name):
    deadline = time.monotonic() + 75
    while time.monotonic() < deadline:
        if test():
            print("Verified " + name, flush=True)
            return
        time.sleep(0.25)
    raise RuntimeError("Timed out waiting for " + name)


def check(args, root, stack):
    home = root / 'profile'
    project = root / 'Bindings'
    plugins = root / 'plugins'
    package = plugins / 'binding'
    links = root / 'links'
    for folder in (home, project / 'input', package):
        folder.mkdir(parents=True)
    (package / 'index.js').write_bytes(SCRIPT.encode())
    (package / 'plugin.json').write_text(json.dumps(dict(
        id=package.name, version='1.0.0', abi='aiverse-studio-plugin-1', trust='trusted',
        permissions=[], entry={'ui': 'index.js'}, files={'index.js': hashlib.sha256(SCRIPT.encode()).hexdigest()},
        contributes={'ops': [{'name': 'binding_probe', 'description': 'Check the Input panel'}]})))
    (project / 'game.json').write_text('{"name":"Bindings","module":"game","rules":"rules.json"}')
    (project / 'rules.json').write_text('{"types":{"unit":{"health":{"max":100}}}}')
    (project / 'Bindings.aiverse').write_text('{"name":"Bindings","manifest":"game.json","format":5}')
    actions = [dict(name=name, type='bool') for name in ('Select', 'Confirm')]
    mappings = [dict(id=i, action=a['name'], consume=False,
                     control=dict(device='xrButton', code='pinch', deviceIndex=0))
                for i, a in enumerate(actions, 1)]
    asset = dict(version=1, actions=actions, contexts=[dict(name='XR.UI', active=False, mappings=mappings)])
    path = project / 'input' / 'actions.json'
    path.write_text(json.dumps(asset))
    original = path.read_bytes()
    env = dict(os.environ, HOME=str(home), CFFIXED_USER_HOME=str(home), USERPROFILE=str(home),
               AIVERSE_AGENT_LINK_DIR=str(links), AIVERSE_STUDIO_PLUGIN_HOME=str(plugins), AIVERSE_NO_FOCUS='1')
    with socket.socket() as sock:
        sock.bind(('127.0.0.1', 0))
        port = str(sock.getsockname()[1])
    opts = dict(env=env, cwd=root, stderr=subprocess.DEVNULL)
    host = subprocess.Popen([args.studio.resolve(), '--no-focus', '--listen', port, '--project', project],
                            stdout=subprocess.DEVNULL, **opts)
    stack.callback(stop, host)
    until(lambda: (links / (port + '.token')).is_file(), 'Studio')
    mcp = subprocess.Popen([args.mcp.resolve(), '--no-editor', '--port', port,
                            '--engine', Path(__file__).resolve().parents[2]],
                           stdin=subprocess.PIPE, stdout=subprocess.PIPE, **opts)
    stack.callback(stop, mcp)
    seq = 0

    def request(method, **params):
        nonlocal seq
        seq += 1
        mcp.stdin.write((json.dumps(dict(jsonrpc="2.0", method=method, id=seq, params=params)) + "\n").encode())
        mcp.stdin.flush()
        msg = json.loads(mcp.stdout.readline())
        assert msg.get('id') == seq and 'result' in msg, method
        return msg['result']

    def call(name, **arguments):
        reply = request('tools/call', name=name, arguments=arguments)
        assert not reply.get('isError'), name
        return json.loads(reply['content'][0]['text'])

    request('initialize', protocolVersion='2024-11-05', capabilities={}, clientInfo={'name': 'input-check', 'version': '1'})
    request('tools/list')
    until(lambda: any(p['id'] == package.name and p.get('page', {}).get('state') == 'running'
                      for p in call('studio_plugin_runtime')['plugins']), 'test controls')
    call('editor_ui', panel='input')

    def probe(action='read'):
        return call('binding_probe', action=action)

    until(lambda: probe().get('hand') == '0', 'XR.UI left hand')
    until(lambda: 'Select' in probe().get('warning', ''), 'inactive XR warning')
    state = probe()
    assert 'Confirm' in state['warning'] and not state['active'] and state['saved']
    assert state['hand'] == '0' and path.read_bytes() == original
    if args.frame:
        probe('scroll')
        time.sleep(.6)
        capture = request('tools/call', name='view_screenshot', arguments={'window': 'all'})['content'][0]
        assert capture['type'] == 'image'
        args.frame.write_bytes(base64.b64decode(capture['data']))
    assert state['readable'], 'overlapping or clipped hand controls'
    probe('global')
    until(lambda: 'No shared controls in active contexts' in probe()['global'], 'active context report')
    assert probe()['warning']
    probe('right')
    until(lambda: probe()['hand'] == '1', 'right hand')
    time.sleep(.65)
    assert not probe()['warning'] and path.read_bytes() == original
    probe('revert')
    until(lambda: probe()['warning'] and probe()['hand'] == '0', 'reverted warning')
    probe('right')
    until(lambda: not probe()['saved'], 'save enabled')
    probe('save')
    until(lambda: path.read_bytes() != original and probe()['saved'], 'explicit save')
    saved = json.loads(path.read_text())['contexts'][0]
    assert not saved['active'] and saved['mappings'][1]['control']['deviceIndex'] == 1
    print('PASS native WebView: inactive XR.UI duplicate, active-only report, opposite hands, revert and explicit save')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--studio', type=Path, required=True)
    parser.add_argument('--mcp', type=Path, required=True)
    parser.add_argument('--frame', type=Path)
    folder = Path(tempfile.mkdtemp(prefix='xr-bindings-')).resolve()
    try:
        with ExitStack() as cleanup:
            check(parser.parse_args(), folder, cleanup)
    finally:
        # WebKit can flush its private profile just after the host exits.
        for attempt in range(10):
            try:
                shutil.rmtree(folder)
                break
            except OSError as error:
                if error.errno != errno.ENOTEMPTY or attempt == 9:
                    raise
                time.sleep(.2)
