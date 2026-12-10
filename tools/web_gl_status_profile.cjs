#!/usr/bin/env node
// Diagnostic only. Run against an already served Release Web client.
// Requires the same Playwright installation as other browser acceptance scripts.

function installWebGLStatusProfile(scope=globalThis) {
    const proto=scope.WebGL2RenderingContext?.prototype;
    if (!proto) return;
    if (scope.__aiverseGLStatusProfile) return;
    const counters=Object.create(null), milestones=Object.create(null);
    const now=()=>scope.performance.now();
    const snapshot=()=>({elapsedMs:now(),queries:Object.fromEntries(Object.entries(counters).map(([k,v])=>[k,{...v}]))});
    function wrap(name,keyFor) {
        const original=proto[name];
        if(typeof original!=="function") throw new Error("Missing WebGL2 method "+name);
        const descriptor=Object.getOwnPropertyDescriptor(proto,name);
        Object.defineProperty(proto,name,{configurable:true,writable:true,enumerable:descriptor?.enumerable??false,value:function(...args){
            const key=keyFor(args);
            const c=counters[key]??(counters[key]={calls:0,totalMs:0,maxMs:0,throws:0});
            c.calls++;
            const start=now();
            try { return Reflect.apply(original,this,args); }
            catch(err) { c.throws++; throw err; }
            finally { const elapsed=now()-start; c.totalMs+=elapsed;c.maxMs=Math.max(c.maxMs,elapsed); }
        }});
    }
    wrap("getError",()=>"getError");
    wrap("getProgramParameter",args=>args[1]===0x8b82?"getProgramParameter.LINK_STATUS":args[1]===0x91b1?"getProgramParameter.COMPLETION_STATUS_KHR":"getProgramParameter."+String(args[1]));
    for(const level of ["log","info","debug","warn","error"]){
        const original=scope.console[level];
        if(typeof original!=="function")continue;
        scope.console[level]=function(...args){
            const line=args.filter(a=>typeof a==="string").join(" ");
            for(const marker of ["map assets ready","first map frame"]){
                if(!milestones[marker]&&line.includes("[loading]")&&line.includes(marker))milestones[marker]=snapshot();
            }
            return Reflect.apply(original,this,args);
        };
    }
    scope.__aiverseGLStatusProfile={milestones,snapshot};
}

const ENGINES=["chromium","firefox","webkit"];
function launchOptions(engine) {
    const options={headless:process.env.AIVERSE_PROFILE_HEADED!=="1"};
    if(engine==="chromium"&&process.env.AIVERSE_PROFILE_SWIFTSHADER==="1")
        options.args=["--use-gl=angle","--use-angle=swiftshader","--enable-unsafe-swiftshader","--ignore-gpu-blocklist"];
    return options;
}
// Chromium may cancel a redundant preload after another request has
// delivered the same package. Never exempt a missing or failed transfer.
function classifyRequestFailures(failures,completed,hasFrame){
    const ignored=[],unresolved=[];
    for(const f of failures){
        const duplicate=hasFrame&&f.method==="GET"&&f.errorText==="net::ERR_ABORTED"&&
            /\/index\.data(?:\?|$)/.test(f.url)&&
            completed.some(r=>r.url===f.url&&r.method==="GET"&&r.status===200&&r.completeBody);
        (duplicate?ignored:unresolved).push(f);
    }
    return {ignored,unresolved};
}
async function profilePage(browser,url,timeout) {
    const context=await browser.newContext({viewport:{width:1280,height:760}});
    try {
        const page=await context.newPage();
        const errors=[],requestFailures=[],httpErrors=[],completedRequests=[],finishedTasks=[];
        page.on("requestfinished",request=>{
            finishedTasks.push((async()=>{
                try{
                    const response=await request.response();
                    if(!response)return;
                    const size=await request.sizes();
                    const expected=Number(response.headers()["content-length"]??0);
                    completedRequests.push({url:request.url(),method:request.method(),status:response.status(),
                        bodyBytes:size.responseBodySize,expectedBytes:expected,
                        completeBody:expected>0&&size.responseBodySize===expected});
                }catch(error){errors.push("request completion evidence: "+String(error));}
            })());
        });
        page.on("pageerror",error=>errors.push(String(error)));
        page.on("console",message=>{if(message.type()==="error")errors.push(message.text());});
        page.on("requestfailed",request=>requestFailures.push({
            url:request.url(),method:request.method(),errorText:request.failure()?.errorText??"unknown"
        }));
        page.on("response",response=>{
            if(response.status()>=400)httpErrors.push({url:response.url(),status:response.status()});
        });
        await page.addInitScript(installWebGLStatusProfile);
        let failure=null;
        try {
            await page.goto(url,{waitUntil:"commit",timeout});
            await page.waitForFunction(()=>!!globalThis.__aiverseGLStatusProfile?.milestones["first map frame"],null,{timeout});
        } catch(error) { failure=String(error); }
        let data=null;
        try {
            data=await page.evaluate(()=>{
                const p=globalThis.__aiverseGLStatusProfile;
                return p?{milestones:p.milestones,final:p.snapshot()}:null;
            });
        } catch(error) {failure=failure??String(error);}
        // Collect completed package evidence after the milestone snapshot; do
        // not extend the measured startup interval or suppress real errors.
        await Promise.all(finishedTasks);
        const {ignored,unresolved}=classifyRequestFailures(requestFailures,completedRequests,
            !!data?.milestones["map assets ready"]&&!!data?.milestones["first map frame"]);
        if(!failure&&errors.length)failure=errors.join("\n");
        if(!failure&&httpErrors.length)failure="HTTP errors: "+JSON.stringify(httpErrors);
        if(!failure&&unresolved.length)failure="request failures: "+JSON.stringify(unresolved);
        if(!failure&&(!data?.milestones["map assets ready"]||!data?.milestones["first map frame"]||
            !data.milestones["first map frame"].queries.getError?.calls))
            failure="missing loading milestone or getError observations";
        return {url,browserVersion:browser.version(),failure,errors,requestFailures:unresolved,
            redundantRequestCancellations:ignored,completedRequests,httpErrors,profile:data};
    } finally {await context.close();}
}
async function main() {
    const [url,engine="chromium",timeoutArg="180000"]=process.argv.slice(2);
    const timeout=Number(timeoutArg);
    if(!url||!ENGINES.includes(engine)||!Number.isFinite(timeout)||timeout<=0)
        throw new Error("Usage: node tools/web_gl_status_profile.cjs URL [chromium|firefox|webkit] [timeout-ms]");
    const browser=await require("playwright")[engine].launch(launchOptions(engine));
    try {
        const result=await profilePage(browser,url,timeout);
        console.log(JSON.stringify({engine,...result},null,2));
        if(result.failure)process.exitCode=1;
    }finally{await browser.close();}
}
module.exports={installWebGLStatusProfile,profilePage,launchOptions,ENGINES,classifyRequestFailures};
if(require.main===module)main().catch(error=>{console.error(error);process.exitCode=1;});
