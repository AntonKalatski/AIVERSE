import test from 'node:test';
import assert from 'node:assert/strict';
import { packSizeText, webGraphicsMode, webGraphicsSummary } from '../src/panels/buildWebGraphicsLogic.ts';

test('web graphics mode defaults to auto; unknown values are auto', () => {
  assert.equal(webGraphicsMode(undefined), 'auto');
  assert.equal(webGraphicsMode({mode:'webgpu'}), 'webgpu');
  assert.equal(webGraphicsMode({mode:'webgl2'}), 'webgl2');
  assert.equal(webGraphicsMode({mode:'vulkan'}), 'auto');
});

test('badge says what players get from the next web build', () => {
  assert.deepEqual(webGraphicsSummary({mode:'auto', pack:true}), {label:'WebGPU + WebGL2', tone:'success'});
  assert.deepEqual(webGraphicsSummary({mode:'auto', pack:false}), {label:'WebGL2', tone:'neutral'});
  assert.deepEqual(webGraphicsSummary({mode:'webgpu', pack:false}), {label:'No WGSL pack', tone:'warning'});
  assert.deepEqual(webGraphicsSummary({mode:'webgl2', pack:true}), {label:'WebGL2', tone:'neutral'});
  assert.equal(packSizeText(1836379), '1.8 MB');
  assert.equal(packSizeText(580452), '567 KB');
  assert.equal(packSizeText(0), '');
});
