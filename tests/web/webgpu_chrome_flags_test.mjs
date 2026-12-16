// Chromium flags of the WebGPU browser tools (tools/webgpu/chrome_flags.mjs): Windows gets ANGLE on D3D11 and
// FXC (ANGLE on Vulkan gives no WebGPU adapter there), other systems keep ANGLE on Vulkan; --chrome extras append.
import assert from 'node:assert/strict';
import { chromeFlags } from '../../tools/webgpu/chrome_flags.mjs';

const win = chromeFlags('win32');
assert.ok(win.includes('--use-angle=d3d11') && win.includes('--disable-dawn-features=use_dxc'), win.join(' '));
assert.ok(!win.includes('--use-angle=vulkan'), win.join(' '));
for (const p of ['linux', 'darwin']) {
    const f = chromeFlags(p);
    assert.ok(f.includes('--use-angle=vulkan') && !f.includes('--use-angle=d3d11'), `${p}: ${f.join(' ')}`);
}
const extra = chromeFlags('linux', 'disable-gpu-watchdog,,use-angle=swiftshader');
assert.deepEqual(extra.slice(-2), ['--disable-gpu-watchdog', '--use-angle=swiftshader']);
assert.ok(chromeFlags('linux', true).every(f => f.startsWith('--')));   // a bare --chrome adds nothing
console.log('webgpu chrome flags: ok');
