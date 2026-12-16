import assert from 'node:assert/strict';
import test from 'node:test';
import {initial,paint,changeMode,importSpec,templateCurve,pairedSamples,withStage,clearMeasurements,parseGrid,sameGrid,compareSamples} from '../src/panels/difficulty.ts';

test('Reverse drag fills skipped levels and clamps to the chart without mutating the draft',()=>{
  const base=initial();
  const next=paint(base,[11,1],[6,.2]);
  assert.deepEqual(next.curve.slice(-5),[[6,.2],[7,.4],[8,.6],[9,.8],[10,1]]);
  assert.deepEqual(paint(base,[1,-.2],[1,-.2]).curve[0],[1,0]);
  assert.deepEqual(base,initial());
});

test('Range edits keep endpoints ordered and midpoint conversion keeps measured presets',()=>{
  const s={presets:[{id:'one',losses:1,matches:5}],rules:[[.1,.3],[.2,.45]]};
  assert.deepEqual(paint(s,[1,.1],[2,1]).rules,[[.1,.3],[.45,.45]]);
  const curve=changeMode(s,[{level:1,target:[.1,.3]}]);
  assert.deepEqual(curve.curve,[[1,.2]]);
  assert.equal(curve.presets,s.presets);
});

test('Importing a calibration preserves side counts, curve and step bounds',()=>{
  const samples=[{id:'easy',matches:2,losses:1,starts:[{matches:1,losses:0},{matches:1,losses:1}]}];
  const draft=importSpec({samples},{...initial(),maxStep:3});
  assert.equal(draft.maxStep,0);
  assert.deepEqual(draft.presets,samples);
  assert.deepEqual(draft.curve,initial().curve);
});

test('Templates resample 1..1024 levels, preserving steps, endpoints and policy',()=>{
  const values=[10,10,10,20,20,30,30,40,40,50,50];
  const s={rules:[[.1,.2]],presets:[],policy:{mode:'power'}};
  assert.deepEqual(templateCurve(s,values,1).curve,[[1,.1]]);
  const next=templateCurve(s,values,1024,true);
  assert.deepEqual(next.curve.at(-1),[1024,.5]);
  assert.deepEqual(next.curve.slice(1,3),[[307,.1],[308,.2]]);
  assert.ok(!next.rules&&next.policy===s.policy);
  assert.equal(templateCurve(s,Array(11).fill(50),100).curve.length,2);
  assert.equal(changeMode(next,[{target:[.1,.1]}]).policy,s.policy);
});

test('Common seeds, paired losses and ordered cohorts',()=>{
  const {samples,dropped}=pairedSamples(['easy','normal','hard'],[
    [['loss','win'],['loss','loss'],['win','win']],
    [['win','win'],['timeout','win'],['loss','loss']],
    [['win','win'],['win','win'],['draw','win']]]);
  assert.equal(dropped,2);
  assert.deepEqual(samples.map(v=>v.losses),[1,2,0]);
  assert.deepEqual(samples[0].starts,[{losses:1,matches:1},{losses:0,matches:1}]);
  const stage=(from,profile)=>({from,profile,presets:samples});
  const base=withStage(initial(),stage(1,'novice'));
  const middle=withStage(withStage(base,stage(9,'expert')),stage(5,'average'));
  assert.deepEqual(middle.cohorts.map(s=>s.from),[5,9]);
  assert.equal(withStage(middle,stage(5,'casual')).cohorts[0].profile,'casual');
  assert.throws(()=>withStage(initial(),stage(5,'average')));
  assert.ok(!importSpec({samples},middle).cohorts);
  assert.deepEqual(clearMeasurements(middle),initial());
});

test('Hero level stays with its own cohort and is removed when its samples are replaced',()=>{
  const presets=[{id:'a',losses:1,matches:5},{id:'b',losses:3,matches:5}];
  const base=withStage(initial(),{from:1,profile:'average',heroLevel:2,presets});
  const stages=withStage(base,{from:4,profile:'average',heroLevel:3,presets});
  assert.equal(stages.heroLevel,2);
  assert.equal(stages.cohorts[0].heroLevel,3);
  assert.equal(changeMode(stages,[{target:[.5,.5]}]).cohorts[0].heroLevel,3);
  assert.equal(withStage(stages,{from:1,profile:'average',presets}).heroLevel,undefined);
  assert.equal(importSpec({samples:presets},stages).heroLevel,undefined);
  assert.deepEqual(clearMeasurements(stages),initial());
});

test('Search validates grids and never mixes new parameter choices with old measurements',()=>{
  const text={hpPercent:'80, 120',thinkTicks:'5, 10'};
  const {size,tuning}=parseGrid(text);
  assert.equal(size,4);
  assert.ok(sameGrid(tuning,{thinkTicks:[5,10],hpPercent:[80,120]}));
  for(const hpPercent of ['','1','10,10','120,','10,3000','45.5,50']) assert.equal(parseGrid({hpPercent}),undefined);
  assert.equal(parseGrid({...text,waveCountPercent:'11,12,13,14,15,16,17,18,19'}),undefined);
  const presets=[{id:'variant1',matches:2,losses:1},{id:'variant2',matches:2,losses:2}];
  const grid={hpPercent:[80,120]};
  const s=withStage(initial(),{from:1,profile:'average',presets},grid);
  const stage={from:3,profile:'expert',presets};
  assert.throws(()=>withStage(s,stage,{hpPercent:[80,110]}));
  const other=withStage(s,stage,grid);
  assert.equal(withStage(other,{...stage,from:1},{hpPercent:[90,110]}).cohorts,undefined);
  assert.equal(clearMeasurements(other).tuning,undefined);
});
test('Comparison drops a whole seed if either build times out',()=>{
  const {samples,dropped}=compareSamples(['a','b'],[
    [['loss','win'],['loss','loss'],['win','win'],['win','loss']],
    [['loss','loss'],['loss','loss'],['win','timeout'],['win','win']]],3);
  assert.equal(dropped,1);
  assert.deepEqual(samples.map(p=>p.losses),[1,2]);
  assert.deepEqual(samples[0].comparison,{heroLevel:3,losses:0,matches:2});
});
