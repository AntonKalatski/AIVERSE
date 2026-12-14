"""web_graphics (docs/webgpu.md, W7): report and change a project's web backend through the native MCP server."""
from pathlib import Path
import shutil
import sys
import tempfile

from workspace_stdio import root, run


def main(binary):
    with tempfile.TemporaryDirectory() as tmp:
        project = Path(tmp) / 'test-game'
        shutil.copytree(root / 'tests/checksums/games/triggerlab', project)
        _, initial, asked, bad, info = run(binary, project, [
            ('set_manifest', {'path': 'graphics', 'value': 'vulkan'}), ('web_graphics', {}), ('web_graphics', {'mode': 'webgpu'}), ('web_graphics', {'mode': 'metal'}),
            ('game_info', {}),
        ])
        assert initial['mode'] == 'auto' and not initial['webgpu'] and not initial['pack'], initial
        assert initial['packPath'] == 'webgpu/shaders.wgslpack', initial
        assert asked['mode'] == 'webgpu' and asked['webgpu'] and not asked['pack'], asked
        assert 'failure' in bad or 'error' in bad, bad
        graphics = info['manifest']['graphics']
        assert graphics == {'windows': 'vulkan', 'linux': 'vulkan', 'android': 'vulkan', 'web': 'webgpu'}, graphics
        (project / 'webgpu').mkdir()
        (project / 'webgpu' / 'shaders.wgslpack').write_text('AIVERSE-WGSL 2\n')
        packed, stale, auto, info = run(binary, project, [
            ('web_graphics', {}), ('web_graphics', {'mode': 'webgl2', 'expectedManifest': '{}'}),
            ('web_graphics', {'mode': 'auto'}), ('game_info', {}),
        ])
        assert packed['pack'] and packed['packBytes'] == 15 and packed['webgpu'], packed
        assert 'failure' in stale or 'error' in stale, stale
        assert auto['mode'] == 'auto' and auto['webgpu'] and 'WebGPU by default' in auto['summary'], auto
        assert 'web' not in info['manifest']['graphics'], info['manifest']['graphics']
        off = run(binary, project, [('web_graphics', {'mode': 'webgl2'})])[0]
        assert off['mode'] == 'webgl2' and not off['webgpu'] and off['pack'], off
    print('PASS: web_graphics MCP report, modes, per-platform graphics kept, pack detection, stale guard')


if __name__ == '__main__':
    main(sys.argv[1])
