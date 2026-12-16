import test from 'node:test';
import assert from 'node:assert/strict';
import {previewRequest, shotRequest, summarizePreview} from '../src/destructionPreview.ts';

const runtime = {enabled:false,pieces:6,grid:12,maxLevel:2,minSize:0.25,bondPerFace:4};
test('chunk shot keeps the id and clamps the amount',()=>{
  assert.deepEqual(shotRequest({kind:'chunk',chunk:'wall',amount:0,at:[0,0,0],radius:1}), {chunk:'wall',amount:1});
  assert.equal(shotRequest({kind:'chunk',chunk:'w',amount:1e12,at:[0,0,0],radius:1}).amount, 1<<30);
});
test('area shot clamps the radius to the SHATTER range',()=>{
  const s = shotRequest({kind:'area',chunk:'',amount:50,at:[1,NaN,3],radius:500});
  assert.deepEqual(s, {at:[1,0,3],radius:128,amount:50});
  assert.equal(shotRequest({kind:'area',chunk:'',amount:5,at:[0,0,0],radius:0}).radius, 1/256);
});
test('runtime fracture is sent only when enabled, within limits',()=>{
  assert.equal(previewRequest('a',[],60,runtime,'gameplay').runtimeFracture, undefined);
  const r = previewRequest('a',[],5000,{...runtime,enabled:true,pieces:99,grid:1},'cosmetic');
  assert.equal(r.ticks, 2000);
  assert.equal(r.debris, 'cosmetic');
  assert.deepEqual(r.runtimeFracture, {pieces:32,grid:2,maxLevel:2,minSize:0.25,bondPerFace:4});
});
test('summary counts chunk states',()=>{
  const s = summarizePreview({chunks:[{id:'a',state:'standing',health:5},{id:'b',state:'broken',health:0},{id:'c',state:'fallen'},null],
    splitPieces:3,debrisBodies:2,restingBodies:1,checksum:'42'});
  assert.equal(s.standing, 1); assert.equal(s.broken, 1); assert.equal(s.fallen, 1); assert.equal(s.dormant, 0);
  assert.equal(s.splitPieces, 3); assert.equal(s.checksum, '42'); assert.equal(s.chunks.length, 3);
  assert.equal(summarizePreview({}).chunks.length, 0);
});
