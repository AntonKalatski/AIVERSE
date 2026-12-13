import test from 'node:test';
import assert from 'node:assert/strict';
import {LIGHTING_KEYS, SUN_VSM_MODES, LIGHT_EDITABLE_KEYS, lightingProperties, lightColor, lightProperties} from '../src/panels/lightingSchema.ts';
import {parseFieldDraft} from '../src/propertyLogic.ts';

test('lighting schema exposes exactly the native allowlisted keys',()=>{
  assert.deepEqual(lightingProperties({lighting:null,lights:[]}).map(x=>x.key),[...LIGHTING_KEYS]);
});
test('lighting defaults are safe, bounded numeric properties',()=>{
  const data=lightingProperties({lighting:null,lights:[]});
  assert.equal(data[0].value,.5);
  assert.equal(data[0].min,0);
  assert.equal(data[0].max,1);
  assert.equal(parseFieldDraft(data[0],'1.01').ok,false);
  assert.equal(parseFieldDraft(data[0],'0.75').ok,true);
});
test('VSM authoring modes and budget are bounded',()=>{
  assert.deepEqual(SUN_VSM_MODES,['off','auto','combined','split']);
  const field=lightingProperties({lighting:{sunVsmMode:'combined',sunVsmPageJobs:16},lights:[]}).find(x=>x.key==='sunVsmPageJobs');
  assert.equal(field.value,16);
  assert.equal(parseFieldDraft(field,'2.5').ok,false);
  assert.equal(parseFieldDraft(field,'33').ok,false);
  assert.deepEqual(parseFieldDraft(field,'0'),{ok:true,value:0});
});
test('project lighting values override defaults without mutating source',()=>{
  const source={lighting:{storm:.6},lights:[]};
  const result=lightingProperties(source);
  assert.equal(result.find(x=>x.key==='storm').value,.6);
  assert.equal(result.find(x=>x.key==='clouds').value,0);
  assert.deepEqual(source,{lighting:{storm:.6},lights:[]});
});
test('light properties match the native API key allowlist',()=>{
  assert.deepEqual(lightProperties({type:"spot",pattern:"beacon",sweep:25}).map(x=>x.key),[...LIGHT_EDITABLE_KEYS]);
});
test('enum options reject unsupported modes',()=>{
  const fields=lightProperties({type:'spot',bake:'mixed'});
  const type=fields.find(f=>f.key==='type');
  assert.deepEqual(parseFieldDraft(type,'point'),{ok:true,value:'point'});
  assert.equal(parseFieldDraft(type,'area').ok,false);
  const bake=fields.find(f=>f.key==='bake');
  assert.deepEqual(parseFieldDraft(bake,'baked'),{ok:true,value:'baked'});
  assert.equal(parseFieldDraft(bake,'unknown').ok,false);
});
test('numeric fields reject invalid values',()=>{
  const fields=lightProperties({intensity:2});
  const intensity=fields.find(f=>f.key==='intensity');
  assert.equal(parseFieldDraft(intensity,'-1').ok,false);
  assert.deepEqual(parseFieldDraft(intensity,'0'),{ok:true,value:0});
  const radius=fields.find(f=>f.key==='radius');
  assert.equal(parseFieldDraft(radius,'0').ok,false);
});

test('legacy angle selects spot fields and pattern frequency follows the renderer',()=>{
  const point=lightProperties({});
  assert.ok(!point.some(field=>['angle','rate','sweepSpeed'].includes(field.key)));
  const spot=lightProperties({angle:60,pattern:'strobe'});
  assert.equal(spot.find(field=>field.key==='type').value,'spot');
  assert.equal(spot.find(field=>field.key==='rate').value,1.5);
  assert.ok(!spot.some(field=>field.key==='sweepSpeed'));
  const fields=lightProperties({type:'spot',sweep:30,pattern:'beacon'});
  assert.equal(fields.find(field=>field.key==='sweepSpeed').value,25);
  assert.equal(fields.find(field=>field.key==='rate').value,.5);
});

test('point and legacy spot light defaults match the renderer, including boolean halos',()=>{
  const halo=light=>lightProperties(light).find(field=>field.key==='halo').value;
  assert.deepEqual(lightColor({}),[1,.62,.32]);
  assert.deepEqual(lightColor({angle:30}),[.95,.97,1]);
  assert.deepEqual(lightColor({color:[0,.4,1]}),[0,.4,1]);
  assert.equal(halo({}),.8);
  assert.equal(halo({type:'spot',radius:10,halo:true}),.5);
  assert.equal(halo({halo:false}),0);
  assert.equal(halo({halo:1.25}),1.25);
});

test('hybrid AO edits carry only changed fields, or an explicit reset', async () => {
  const {hybridAoEdit} = await import('../src/panels/hybridAoPatch.ts');
  const radius = {radius: 3};
  const outgoing = hybridAoEdit(radius);
  radius.radius = 5;
  assert.deepEqual(outgoing, {hybridAo: {radius: 3}});
  assert.deepEqual(hybridAoEdit({certified: false}), {hybridAo: {certified: false}});
  assert.deepEqual(hybridAoEdit({strength: 0}), {hybridAo: {strength: 0}});
  assert.deepEqual(hybridAoEdit(null), {hybridAo: null});
});
