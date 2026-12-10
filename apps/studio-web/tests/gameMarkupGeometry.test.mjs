import test from 'node:test';
import assert from 'node:assert/strict';
import {gameMarkupPoint} from '../src/panels/gameMarkupGeometry.ts';
const box={left:10,top:20,width:800,height:600};
test('landscape letterbox is excluded and center is normalized',()=>{
  assert.equal(gameMarkupPoint(box,1600,800,410,40,false),null);
  assert.deepEqual(gameMarkupPoint(box,1600,800,410,320,false),[.5,.5]);
  assert.deepEqual(gameMarkupPoint(box,1600,800,10,120,false),[0,0]);
  assert.deepEqual(gameMarkupPoint(box,1600,800,810,520,false),[1,1]);
});
test('portrait side bars are excluded; pointer capture clamps outside image',()=>{
  assert.equal(gameMarkupPoint(box,400,800,100,320,false),null);
  assert.deepEqual(gameMarkupPoint(box,400,800,410,320,false),[.5,.5]);
  assert.deepEqual(gameMarkupPoint(box,400,800,-100,1000,true),[0,1]);
});
test('invalid geometry or coordinates fail closed',()=>{
  assert.equal(gameMarkupPoint({...box,width:0},1600,800,410,320,false),null);
  assert.equal(gameMarkupPoint({...box,top:NaN},1600,800,410,320,false),null);
  assert.equal(gameMarkupPoint(box,0,800,410,320,true),null);
  assert.equal(gameMarkupPoint(box,1600,800,Infinity,320,true),null);
});
