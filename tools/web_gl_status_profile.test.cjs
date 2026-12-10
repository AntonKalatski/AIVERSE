// No browser or npm dependency required for this diagnostic contract.
const assert=require("node:assert/strict");
const {installWebGLStatusProfile,classifyRequestFailures}=require("./web_gl_status_profile.cjs");
const {median,summarizeComparison,retryableTransport,runPairs}=require("./web_gl_status_compare.cjs");
let time=0;
class FakeGL{
    getError(){time+=2;return 0;}
    getProgramParameter(_,p){time+=3;if(p===-1)throw new Error("probe");return p===0x8b82;}
}
const messages=[];
const scope={WebGL2RenderingContext:FakeGL,performance:{now:()=>time},
    console:{log(...args){messages.push(args);}}};
installWebGLStatusProfile(scope);
const original=FakeGL.prototype.getError;
installWebGLStatusProfile(scope);
assert.equal(FakeGL.prototype.getError,original);
const gl=new FakeGL();
assert.equal(gl.getError(),0);
assert.equal(gl.getProgramParameter(null,0x8b82),true);
assert.throws(()=>gl.getProgramParameter(null,-1),/probe/);
scope.console.log("[loading] map assets ready");
gl.getError();
scope.console.log("[loading] first map frame");
gl.getError();
const p=scope.__aiverseGLStatusProfile;
const ready=p.milestones["map assets ready"],frame=p.milestones["first map frame"];
assert.equal(ready.queries.getError.calls,1);
assert.equal(frame.queries.getError.calls,2);
assert.equal(frame.queries.getError.totalMs,4);
assert.equal(frame.queries["getProgramParameter.LINK_STATUS"].calls,1);
assert.equal(frame.queries["getProgramParameter.-1"].throws,1);
assert.equal(p.snapshot().queries.getError.calls,3);
assert.equal(messages.length,2);
assert.equal(median([9,1,3,7]),5);
const sample=(variant,calls,elapsedMs)=>({variant,failure:null,profile:{milestones:{
    "map assets ready":{elapsedMs,queries:{getError:{calls,totalMs:calls*2,maxMs:2,throws:0}}},
    "first map frame":{elapsedMs:elapsedMs+1,queries:{getError:{calls,totalMs:calls*2,maxMs:2,throws:0}}}
}}});
const summary=summarizeComparison([sample("baseline",10,20),sample("candidate",8,15),
    sample("baseline",12,22),sample("candidate",6,17),{variant:"candidate",failure:"failed"}]);
assert.deepEqual(summary.counts,{baseline:2,candidate:2});
assert.deepEqual(summary.metrics["frame.getError.calls"],{baseline:11,candidate:7,delta:-4});
assert.deepEqual(summary.metrics["ready.elapsedMs"],{baseline:21,candidate:16,delta:-5});
const transient={failure:"request failed",errors:[],httpErrors:[],
    requestFailures:[{url:"http://localhost/index.data",method:"GET",errorText:"net::ERR_ABORTED"}]};
assert.equal(retryableTransport(transient),true);
const aborted=transient.requestFailures;
const delivered=[{url:aborted[0].url,method:"GET",status:200,completeBody:true}];
assert.deepEqual(classifyRequestFailures(aborted,delivered,true),{ignored:aborted,unresolved:[]});
for(const [completed,frame] of [[[],true],[delivered,false],[[{...delivered[0],completeBody:false}],true],
    [[{...delivered[0],status:206}],true],[[{...delivered[0],url:"http://other/index.data"}],true]]){
    assert.deepEqual(classifyRequestFailures(aborted,completed,frame),{ignored:[],unresolved:aborted});
}
const reset=[{...aborted[0],errorText:"net::ERR_CONNECTION_RESET"}];
assert.deepEqual(classifyRequestFailures(reset,delivered,true),{ignored:[],unresolved:reset});
assert.equal(retryableTransport({...transient,errors:["runtime error"]}),false);
assert.equal(retryableTransport({...transient,httpErrors:[{status:404}]}),false);
assert.equal(retryableTransport({...transient,requestFailures:[{url:"http://localhost/index.data",method:"GET",errorText:"unknown"}]}),false);
(async()=>{
    let calls=0;
    const run=await runPairs(2,async variant=>{
        ++calls;
        return calls===1?transient:sample(variant,variant==="baseline"?10:8,20);
    });
    assert.equal(run.attempts.length,6);
    assert.equal(run.samples.length,4);
    assert.equal(run.attempts[0].failure,"request failed");
    assert.deepEqual(run.samples.map(s=>[s.trial,s.attempt,s.variant]),[
        [1,2,"baseline"],[1,2,"candidate"],[2,1,"candidate"],[2,1,"baseline"]]);
    assert.deepEqual(summarizeComparison(run.samples).counts,{baseline:2,candidate:2});
    const repeated=await runPairs(1,async()=>transient);
    assert.equal(repeated.attempts.length,4);
    assert.equal(repeated.samples.every(s=>s.failure),true);
    const runtime=await runPairs(1,async()=>({...transient,errors:["runtime error"]}));
    assert.equal(runtime.attempts.length,2);
    console.log("PASS WebGL status profile, A/B aggregation and transport replacement contracts");
})().catch(error=>{console.error(error);process.exitCode=1;});
