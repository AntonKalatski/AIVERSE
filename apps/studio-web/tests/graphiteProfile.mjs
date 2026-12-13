// Run with node --experimental-strip-types --expose-gc tests/graphiteProfile.mjs
import assert from 'node:assert/strict';
import {graphBranch,graphGeometry} from '../src/graphs/graphGeometry.ts';
import {folderUnion} from '../src/assetTree.ts';

const files=Array.from({length:10000},(_,i)=>({path:'models/'+(i%100)+'/'+i+'.glb',bytes:12}));
const nodes=Array.from({length:1000},(_,i)=>({
  id:String(i),x:i*150,y:0,inputs:[{id:'a',type:'number'}],outputs:[{id:'b',type:'number'}]
}));
const links=nodes.slice(1).map(({id},i)=>({id,from:String(i),to:id,output:'b',input:'a'}));
function measure(name,run){
  for(let i=0;i<5;i++)run();
  global.gc();
  const start=process.memoryUsage().heapUsed;
  const samples=[];
  let peak=start;
  for(let i=0;i<50;i++){
    const t=performance.now();
    run();
    samples.push(performance.now()-t);
    peak=Math.max(peak,process.memoryUsage().heapUsed);
  }
  samples.sort((a,b)=>a-b);
  console.log(name,'median ms',samples[24].toFixed(2),'p95 ms',samples[47].toFixed(2),
    'peak sampled heap growth MiB',((peak-start)/1048576).toFixed(2));
}
measure('1000 nodes and 999 wires',()=>{
  const geometry=graphGeometry({nodes,links},[{id:'500',x:10,y:15}]);
  assert.equal(geometry.portsByNode.size,1000);
  assert.equal(graphBranch(geometry.wires,['500']).wires.size,999);
});
measure('10000 files in 100 folders',()=>{
  const selected=folderUnion(files,['models/1','models/2','models/3'],'');
  assert.equal(selected.length,300);
});
