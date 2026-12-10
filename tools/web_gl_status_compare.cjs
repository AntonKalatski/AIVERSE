#!/usr/bin/env node
// Compare linked Web clients with identical browser/viewport/map parameters.
// Each trial has a fresh context. Alternate order to reduce systematic warm-up bias.
const {profilePage,launchOptions,ENGINES}=require("./web_gl_status_profile.cjs");
const fs=require("node:fs");
const http=require("node:http");
const path=require("node:path");

const MIME={".html":"text/html",".js":"text/javascript",".wasm":"application/wasm",".data":"application/octet-stream"};
async function serve(directory){
    const root=fs.realpathSync(directory);
    if(!fs.existsSync(path.join(root,"index.html")))throw new Error("Missing index.html in "+root);
    const server=http.createServer((req,res)=>{
        try{
            const relative=decodeURIComponent(new URL(req.url,"http://localhost").pathname).replace(/^\/+/, "");
            const file=fs.realpathSync(path.resolve(root,relative));
            const stat=fs.statSync(file);
            if(!file.startsWith(root+path.sep)||!stat.isFile()){
                res.writeHead(404);res.end();return;
            }
            // Explicit body framing avoids relying on chunked transfer for large
            // Emscripten packages. Both builds use the identical HTTP server.
            res.writeHead(200,{"Content-Type":MIME[path.extname(file)]??"application/octet-stream",
                "Content-Length":stat.size,"Cache-Control":"no-store"});
            if(req.method==="HEAD"){res.end();return;}
            const stream=fs.createReadStream(file);
            stream.on("error",error=>{console.error("serve read error",relative,String(error));res.destroy(error);});
            res.on("close",()=>stream.destroy());
            stream.pipe(res);
        }catch(error){
            console.error("serve error",req.url,String(error));
            if(!res.headersSent){res.writeHead(404);res.end();}else res.destroy(error);
        }
    });
    await new Promise((resolve,reject)=>{server.once("error",reject);server.listen(0,"127.0.0.1",resolve);});
    return {url:"http://127.0.0.1:"+server.address().port+"/index.html?map=0&spectate",
        close:()=>new Promise(resolve=>server.close(resolve))};
}
function median(values){
    const v=[...values].sort((a,b)=>a-b);
    if(!v.length)throw new Error("no measurements");
    const i=Math.floor(v.length/2);
    return v.length%2?v[i]:(v[i-1]+v[i])/2;
}
function summarizeComparison(samples){
    const groups={baseline:[],candidate:[]};
    for(const sample of samples){
        if(!groups[sample.variant])throw new Error("unknown variant");
        if(sample.failure)continue;
        const frame=sample.profile?.milestones?.["first map frame"];
        const ready=sample.profile?.milestones?.["map assets ready"];
        if(!frame||!ready||!frame.queries.getError?.calls)throw new Error("missing observations");
        groups[sample.variant].push({frame,ready});
    }
    const result={counts:{baseline:groups.baseline.length,candidate:groups.candidate.length},metrics:{}};
    if(!groups.baseline.length||!groups.candidate.length)return result;
    for(const phase of ["ready","frame"]){
        const keys=new Set();
        for(const group of Object.values(groups))
            for(const trial of group)
                for(const key of Object.keys(trial[phase].queries))keys.add(key);
        function metric(name,read){
            const baseline=median(groups.baseline.map(read)),candidate=median(groups.candidate.map(read));
            result.metrics[phase+"."+name]={baseline,candidate,delta:candidate-baseline};
        }
        metric("elapsedMs",trial=>trial[phase].elapsedMs);
        for(const key of [...keys].sort())
            for(const field of ["calls","totalMs","maxMs","throws"])
                metric(key+"."+field,trial=>trial[phase].queries[key]?.[field]??0);
    }
    return result;
}
// Only isolated browser transport failures may trigger a replacement pair.
// Do not retry application exceptions, HTTP failures, absent observations
// without a transport error, or unrecognized failures.
function retryableTransport(sample){
    const failures=sample.requestFailures??[];
    return !!sample.failure&&!(sample.errors??[]).length&&!(sample.httpErrors??[]).length&&failures.length>0&&
        failures.every(f=>f.method==="GET"&&/\/index\.(?:data|wasm|js)(?:\?|$)/.test(f.url)&&
            /^(?:net::ERR_ABORTED|net::ERR_CONNECTION_RESET|net::ERR_CONNECTION_CLOSED|net::ERR_CONTENT_LENGTH_MISMATCH|NS_BINDING_ABORTED)$/.test(f.errorText));
}
async function runPairs(repeat,runTrial,report=()=>{}){
    const samples=[],attempts=[];
    for(let i=0;i<repeat;++i){
        const order=i%2?["candidate","baseline"]:["baseline","candidate"];
        for(let attempt=1;attempt<=2;++attempt){
            const pair=[];
            for(const variant of order){
                const result=await runTrial(variant);
                const sample={variant,trial:i+1,attempt,...result};
                pair.push(sample);attempts.push(sample);report(sample);
            }
            const failures=pair.filter(s=>s.failure);
            if(attempt===1&&failures.length&&failures.every(retryableTransport)){
                // Discard both measurements from this pair, not just one side.
                // Keep all attempts in evidence; allow only one replacement.
                continue;
            }
            samples.push(...pair);break;
        }
    }
    return {samples,attempts};
}
async function main(){
    const [baselineDir,candidateDir,engine="chromium",repeatArg="3",timeoutArg="180000"]=process.argv.slice(2);
    const repeat=Number(repeatArg),timeout=Number(timeoutArg);
    if(!baselineDir||!candidateDir||!ENGINES.includes(engine)||!Number.isInteger(repeat)||repeat<1||repeat>20||!Number.isFinite(timeout)||timeout<=0)
        throw new Error("Usage: node tools/web_gl_status_compare.cjs BASELINE_DIR CANDIDATE_DIR [browser] [repeats] [timeout-ms]");
    const servers={};
    let browser;
    try{
        servers.baseline=await serve(baselineDir);
        servers.candidate=await serve(candidateDir);
        browser=await require("playwright")[engine].launch(launchOptions(engine));
        const {samples,attempts}=await runPairs(repeat,
            variant=>profilePage(browser,servers[variant].url,timeout),
            s=>console.error("trial "+s.trial+" attempt "+s.attempt+" "+s.variant+": "+(s.failure??"PASS")));
        const summary=summarizeComparison(samples);
        console.log(JSON.stringify({engine,browserVersion:browser.version(),repeats:repeat,
            note:"Instrumented startup; shared browser process and software/driver caches. No speed threshold.",
            samples,attempts,transportRetries:(attempts.length-samples.length)/2,summary},null,2));
        if(samples.some(s=>s.failure)||summary.counts.baseline!==repeat||summary.counts.candidate!==repeat)process.exitCode=1;
    }finally{
        if(browser)await browser.close();
        await Promise.all(Object.values(servers).map(s=>s.close()));
    }
}
module.exports={median,summarizeComparison,retryableTransport,runPairs};
if(require.main===module)main().catch(error=>{console.error(error);process.exitCode=1;});
