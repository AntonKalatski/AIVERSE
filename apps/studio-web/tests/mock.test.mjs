import test from 'node:test';
import assert from 'node:assert/strict';
import { mockInvoke } from '../src/mock.ts';

test('typed mock snapshots remain valid for browser demo', async () => {
  const result = await mockInvoke('studio.snapshot', {});
  assert.equal(result.project.name, 'AIVERSE Demo');
  assert.ok(Array.isArray(result.scene.entities));
  assert.ok(result.history && typeof result.history.canUndo === 'boolean');
});
test('mock Shader Graph endpoints return method-specific result shapes', async () => {
  assert.deepEqual(await mockInvoke('studio.shaderGraphs', {}), {graphs: []});
  assert.deepEqual(await mockInvoke('studio.shaderGraphCatalog', {}), {nodes: []});
  await assert.rejects(mockInvoke('studio.shaderGraphGet', {name: 'test'}), /native project/);
});
test('mock assets, materials and lighting use separate typed envelopes', async () => {
  assert.deepEqual(await mockInvoke('studio.assets', {}), {files: [], folders: [], root: 'content'});
  assert.deepEqual(await mockInvoke('studio.materials', {}), {library: {}});
  assert.deepEqual(await mockInvoke('studio.lighting', {}), {lighting: null, lights: []});
});
test('mock viewport acknowledges layout, not a synthetic GPU frame', async () => {
  assert.deepEqual(await mockInvoke('studio.viewportRect', {
    id:'scene', x:0, y:0, width:320, height:180, dpr:2, visible:true
  }), {ok: true});
});
test('native-only editing rejects in DEMO mode', async () => {
  await assert.rejects(mockInvoke('studio.materialCreate', {name:'steel',preset:'metal'}), /native AIVERSE host/);
  await assert.rejects(mockInvoke('studio.lightAdd', {}), /native AIVERSE host/);
  await assert.rejects(mockInvoke('studio.save', {}), /native AIVERSE host/);
});

test('entity authoring never writes through the browser demo', async () => {
  assert.deepEqual(await mockInvoke('studio.entityCatalog', {}), {types: [], mapEntities: false});
  await assert.rejects(mockInvoke('studio.entityCreate', {type:'unit',x:0,z:0,owner:0}), /native project/);
  await assert.rejects(mockInvoke('studio.entityDelete', {entityId:'entity:0'}), /native project/);
  await assert.rejects(mockInvoke('studio.entityDuplicate', {entityId:'entity:0'}), /native project/);
});

test('document mutation requires a native project', async () => {
  assert.equal((await mockInvoke('studio.project', {})).canCreateMap, false);
  await assert.rejects(mockInvoke('studio.newMap', {name:'Map',width:32,height:24}), /native project/);
  await assert.rejects(mockInvoke('studio.openMap', {file:'maps/map.json'}), /native project/);
  await assert.rejects(mockInvoke('studio.saveAs', {}), /native project/);
});

test('browser demo never simulates native gameplay', async () => {
  assert.equal((await mockInvoke('studio.gameEntities',{offset:0,limit:50,query:''})).active,false);
  await assert.rejects(mockInvoke('studio.gameInspect',{epoch:'0',ref:'1'}),/native gameplay/);
  assert.equal((await mockInvoke('studio.gameState',{})).active,false);
  assert.equal((await mockInvoke('studio.gameState',{})).canStep,false);
  await assert.rejects(mockInvoke('studio.gameControl',{action:'step'}),/native AIVERSE/);
  await assert.rejects(mockInvoke('studio.gameStart',{entry:'map'}),/native AIVERSE/);
  await assert.rejects(mockInvoke('studio.gameStop',{}),/native AIVERSE/);
});

test('demo inspector groups entity fields into components and reorder keeps entities', async () => {
  const { mockInvoke } = await import('../src/mock.ts');
  const inspector = await mockInvoke('studio.inspect', { entityId: 'player' });
  assert.equal(inspector.id, 'player');
  assert.ok(inspector.components.some(component => component.id === 'Transform'));
  const before = (await mockInvoke('studio.snapshot', {})).scene.entities.map(e => e.id);
  const moved = await mockInvoke('studio.entityMove', { entityId: 'player', targetId: 'root', placement: 'before' });
  const after = moved.scene.entities.map(e => e.id);
  assert.equal(after[0], 'player');
  assert.deepEqual([...after].sort(), [...before].sort());
  assert.equal(moved.inspector?.id, 'player');
});

test('project history in demo is explicitly unavailable and cannot mutate files', async () => {
  const h = await mockInvoke('studio.projectHistory', {});
  assert.equal(h.scope,'project');
  assert.deepEqual(h.steps,[]);
  assert.equal(h.canUndo,false);
  assert.equal(h.canRedo,false);
  assert.match(h.blockedReason,/native Studio/);
  await assert.rejects(mockInvoke('studio.projectHistoryStep',{direction:'undo',expectedVersion:h.version}),/native Studio/);
});

test('asset history demo is read-only',async()=>{
  const h=await mockInvoke('studio.assetHistory',{});
  assert.equal(h.scope,'assets');assert.equal(h.canUndo,false);
  await assert.rejects(mockInvoke('studio.assetHistoryStep',{direction:'undo',expectedVersion:h.version}),/native Studio/);
});

test('browser demo cannot browse or mutate native asset recovery storage',async()=>{
  await assert.rejects(mockInvoke('studio.assetTrashList',{expectedProject:'/project',offset:0,limit:50}),/native AIVERSE host/);
  await assert.rejects(mockInvoke('studio.assetTrashApply',{expectedProject:'/project',id:'bad',action:'purge',token:'bad',expectedVersion:'bad',confirmed:true}),/native AIVERSE host/);
});

test('agent scoped history mutations require a native session',async()=>{
  await assert.rejects(mockInvoke('studio.agentHistoryStep',{scope:'assets',historyId:'forged',expectedVersion:'stale',direction:'undo'}),/native Studio/);
  await assert.rejects(mockInvoke('studio.agentUndoAll',{expectedVersion:'stale'}),/native Studio/);
});

test('demo transforms expose nine axes, keeping Enabled on the entity', async () => {
  const snapshot = await mockInvoke('studio.snapshot', {});
  for (const {id} of snapshot.scene.entities) {
    const inspector = await mockInvoke('studio.inspect', {entityId:id});
    assert.equal(inspector.enabled,true);
    const transform = inspector.components.find(c=>c.id==='Transform');
    assert.equal(transform.note,undefined);
    assert.deepEqual(transform.properties.map(p=>p.key),
      ['x','y','z','rotationX','rotationY','rotationZ','scaleX','scaleY','scaleZ']);
    assert.deepEqual(transform.properties.slice(3).map(p=>p.value),[0,0,0,1,1,1]);
  }
});

test('demo inspector values survive selection and follow undo and redo',async()=>{
  const entityId='camera';
  const inspect=()=>mockInvoke('studio.inspect',{entityId});
  const read=(i,key)=>i.components.find(c=>c.id==='Transform').properties.find(p=>p.key===key).value;
  const edit=(key,value)=>mockInvoke('studio.setProperty',{entityId,key,value});
  const camera=await mockInvoke('studio.select',{id:entityId});
  assert.equal(read(camera.inspector,'y'),3);
  assert.equal(read(camera.inspector,'z'),-6);
  await edit('rotationY',45);
  await edit('scaleX',1.25);
  await mockInvoke('studio.select',{id:'root'});
  const other=await edit('enabled',false);
  assert.equal(other.inspector.enabled,true);
  assert.equal((await inspect()).enabled,false);
  await mockInvoke('studio.undo',{});
  assert.equal((await inspect()).enabled,true);
  await mockInvoke('studio.undo',{});
  assert.equal(read(await inspect(),'scaleX'),1);
  await mockInvoke('studio.redo',{});
  const back=await mockInvoke('studio.select',{id:entityId});
  assert.equal(read(back.inspector,'scaleX'),1.25);
  assert.equal(read(back.inspector,'rotationY'),45);
  assert.equal(back.properties.find(p=>p.key==='rotationY').value,45);
});
