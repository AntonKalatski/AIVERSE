import test from 'node:test';
import assert from 'node:assert/strict';
import {projectCells, readPulse, frameId, laneFrame, readSnapshot, bytes} from '../src/panels/pulse.ts';

test('PULSE keeps Y and yaw groups distinct, maps a peak to the matching full group', () => {
  const groups = [
    {cell:[-1,2,1], yawDeg:0, peakMs:11}, {cell:[-1,2,1], yawDeg:45, peakMs:18},
    {cell:[-1,-3,1], peakMs:21}, {cell:[1,2,1], peakMs:10}, {cell:null, peakMs:999},
  ];
  const all = projectCells(groups, null);
  assert.deepEqual(all.layers, [-3,2]);
  assert.deepEqual(all.xs, [-1,0,1]);
  assert.equal(all.cells.size,2);
  assert.equal(all.cells.get('-1,1').index,2);
  const slice = projectCells(groups,2);
  assert.equal(slice.cells.get('-1,1').index,1);
  assert.equal(slice.cells.has('0,1'),false);
  assert.deepEqual(projectCells([],null).xs,[]);
  assert.deepEqual(projectCells([{cell:[0,0,0]}, {cell:[1000000000,0,0]}],null).xs,[0,1000000000]);
});

test('PULSE checks the capture digest, operation and exact frame before linking to a result', () => {
  const sha='a'.repeat(64);
  const report={schema:1,view:'frame',snapshotOnly:true,captureSha256:sha,coverage:{},summary:{worstFrame:0},
    frame:{f:0,gpu:null},contrast:{}};
  assert.equal(readPulse('pulse_frame',report,sha,0).frame.gpu,null);
  assert.throws(()=>readPulse('pulse_frame',report,'b'.repeat(64),0),/changed/);
  assert.throws(()=>readPulse('pulse_frame',report,sha,1),/incompatible/);
  assert.throws(()=>readPulse('pulse_compare',report,sha),/incompatible/);
  assert.throws(()=>readPulse('pulse_frame',{...report, schema:2},sha,0),/incompatible/);
  assert.throws(()=>readPulse('pulse_frame',{...report, snapshotOnly:false},sha,0),/incompatible/);
  assert.throws(()=>readPulse('pulse_frame',{...report, summary:{worstFrame:2**53}},sha,0),/incompatible/);
  for (const bad of ['', ' ', '-1', '+1', '1.0', 'NaN', '1e3', '9007199254740992']) assert.equal(frameId(bad),undefined);
  assert.equal(frameId('0'),0);
  assert.equal(frameId('123'),123);
});

test('PULSE timeline and resource drill-downs use valid measured frame IDs, including zero', () => {
  const b={firstFrame:0,lastFrame:1,frames:2,worstFrame:0,ms:25,overBudget:1,
    gpuMs:null,gpuSamples:0,memorySamples:0,memoryMetric:'rssBytes',memoryBytes:null};
  const item={kind:'type_wait',id:'type.9',frames:1,overBudget:1,lostMs:8,peakMs:null,msSamples:0,
    worstFrame:0,confidence:'association'};
  const r={schema:1,view:'summary',snapshotOnly:true,captureSha256:'c'.repeat(64),coverage:{},summary:{worstFrame:0},
    hotspots:[],situations:[],worst:{f:0},contrast:{},memory:{rssBytes:{peakFrame:1,deltaBytes:null}},
    timeline:[b],resources:[item]};
  const read=overrides=>readPulse('pulse_summary',{...r,...overrides});
  assert.equal(read().timeline[0].worstFrame,0);
  assert.equal(read().resources[0].peakMs,null);
  assert.equal(read({timeline:undefined,resources:undefined,memory:undefined}).worst.f,0);
  assert.throws(()=>read({timeline:[{...b,worstFrame:2}]}),/incompatible/);
  assert.throws(()=>read({timeline:[b,b]}),/incompatible/);
  assert.throws(()=>read({resources:[{...item,worstFrame:2**53}]}),/incompatible/);
  assert.throws(()=>read({resources:[{...item,confidence:'cause'}]}),/incompatible/);
  assert.throws(()=>read({memory:{rssBytes:{peakFrame:-1}}}),/incompatible/);
  assert.equal(bytes(null,true),'—');
  assert.equal(bytes(0),'0 B');
  assert.equal(bytes(-1024,true),'-1.00 KiB');
  assert.equal(bytes(1048576,true),'+1.00 MiB');
});

test('PULSE survey accepts independent reports, links only matching lane recordings', () => {
  const lane={row:1,startX:0,endX:5,z:-6,frames:10,p95Ms:25,peakMs:25,worstFrame:0,
    overBudget:1,lostMs:8,captureSha256:'a'.repeat(64)};
  const r={schema:1,view:'survey',snapshotOnly:true,reportSha256:'b'.repeat(64),lanes:[lane],
    summary:{rows:1,frames:10,overBudget:1,fps:60}};
  const read=overrides=>readSnapshot('pulse_survey_report',{...r,...overrides});
  assert.equal(read().summary.frames,10);
  assert.equal(laneFrame(lane),undefined);
  assert.equal(laneFrame(lane,r.reportSha256),undefined);
  assert.equal(laneFrame(lane,'a'.repeat(63)+'b'),undefined);
  assert.equal(laneFrame(lane,lane.captureSha256),0);
  assert.throws(()=>read({lanes:[{...lane,captureSha256:'bad'}]}),/incompatible/);
  assert.throws(()=>read({lanes:[{...lane,frames:9}]}),/incompatible/);
  assert.throws(()=>read({snapshotOnly:false}),/incompatible/);
  assert.throws(()=>readSnapshot('pulse_experiment_report',r),/incompatible/);
});

test('PULSE experiments retain both ABBA pairs, null GPU coverage and control deltas', () => {
  const pairs=[{baseline:1,candidate:2,deltaP95Ms:-2,deltaGpuP95Ms:null},
    {baseline:4,candidate:3,deltaP95Ms:-3,deltaGpuP95Ms:null}];
  const control={aDeltaP95Ms:1,bDeltaP95Ms:0};
  const summary={order:'ABBA',setting:'shadows',a:'high',b:'off',confidence:'descriptive',sameObservedRoute:true,pairs,control};
  const runs=Array.from('ABBA',(variant,i)=>({variant,summary:{frames:60,p95Ms:[12,10,10,13][i],gpuSamples:0,gpuP95Ms:null}}));
  const read=overrides=>readSnapshot('pulse_experiment_report',{
    schema:1,view:'experiment',snapshotOnly:true,reportSha256:'f'.repeat(64),summary,runs,...overrides});
  assert.deepEqual(read().summary.pairs,pairs);
  assert.equal(read().summary.control.aDeltaP95Ms,1);
  assert.throws(()=>read({runs:[runs[0],runs[3],runs[1],runs[2]]}),/incompatible/);
  assert.throws(()=>read({summary:{...summary,sameObservedRoute:false}}),/incompatible/);
  assert.throws(()=>read({summary:{...summary,pairs:pairs.slice().reverse()}}),/incompatible/);
});
