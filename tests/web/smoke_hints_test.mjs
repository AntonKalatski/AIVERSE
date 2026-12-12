// Known-failure hints of tools/web/smoke.mjs (issue #484): each sample console line gets the right fix,
// engine log lines are not errors.
import assert from 'node:assert/strict';
import { hintsFor, isError } from '../../tools/web/smoke.mjs';

const cases = [
    ['ReferenceError: HEAPF32 is not defined', /Heap view not exported/],
    ["TypeError: Cannot read properties of undefined (reading 'HEAPU8')", /Heap view not exported/],
    ['Uncaught ReferenceError: timeout_high is not defined', /3\.1\.x/],
    ['DataCloneError: SharedArrayBuffer transfer requires self.crossOriginIsolated', /cross-origin isolation/],
    ['TypeError: Module.ccall is not a function', /EXPORTED_RUNTIME_METHODS/],
    ["CompileError: WebAssembly.instantiate(): expected magic word", /application\/wasm/],
    ['shader link failed: ERROR: 0:12: undeclared identifier', /Shader compile or link/],
    ['WebGL2 is not supported', /No WebGL2 context/],
    ['WebGL: CONTEXT_LOST_WEBGL: loseContext: context lost', /context lost/],
    ['Aborted(Cannot enlarge memory arrays)', /ALLOW_MEMORY_GROWTH/],
];
for (const [line, want] of cases) {
    const hints = hintsFor(['[init] step 0 Scene', line]);
    assert.ok(hints.some(h => want.test(h.hint)), `${line} -> ${JSON.stringify(hints)}`);
}
assert.deepEqual(hintsFor(['[init] warm-up: 12 real frames, done at +3.10 s', '[walk] bodyCam on']), []);
for (const ok of ['[init] step 1 Exhibits: 1.1 ms', '[.WebGL-0x1]GL Driver Message (OpenGL, Performance, GL_CLOSE_PATH_NV, High): GPU stall due to ReadPixels',
                  'renderbench scene check: 0 errors', 'light cache: lightgrid-1.avgic (bake skipped)'])
    assert.equal(isError(ok), false, ok);
for (const bad of ['page error: ReferenceError: HEAPF32 is not defined', 'WebGL: INVALID_OPERATION: drawArrays', 'shader link failed'])
    assert.equal(isError(bad), true, bad);
console.log('web smoke hints passed');
