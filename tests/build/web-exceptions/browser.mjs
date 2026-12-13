// Real client, not the standalone ABI probe. Require a positive map frame
// and actual GL submissions after a caught invalid-map error.
import { chromium } from "playwright";
import fs from "node:fs";
import path from "node:path";
import http from "node:http";
const [dir,outDir,mode,indexArg]=process.argv.slice(2);
const index=Number(indexArg);
if(!dir||!outDir||!["off","wasm"].includes(mode)||!Number.isInteger(index)||index<1)
    throw new Error("Usage: browser.mjs BUILD OUT off|wasm BROKEN_MAP_INDEX");
const root=fs.realpathSync(dir);
fs.mkdirSync(outDir,{recursive:true});
const types={".html":"text/html",".js":"text/javascript",".wasm":"application/wasm",".data":"application/octet-stream"};
const server=http.createServer((req,res)=>{
    try{
        const file=fs.realpathSync(path.resolve(root,decodeURIComponent(new URL(req.url,"http://localhost").pathname).replace(/^\/+/, "")));
        if(!file.startsWith(root+path.sep)||!fs.statSync(file).isFile()){res.writeHead(404);res.end();return;}
        res.writeHead(200,{"Content-Type":types[path.extname(file)]??"application/octet-stream","Cache-Control":"no-store"});
        fs.createReadStream(file).on("error",()=>res.destroy()).pipe(res);
    }catch{res.writeHead(404);res.end();}
});
await new Promise((resolve,reject)=>{server.once("error",reject);server.listen(0,"127.0.0.1",resolve);});
let browser;
async function scenario(map,broken){
    const context=await browser.newContext({viewport:{width:1280,height:760}});
    const page=await context.newPage();
    const log=[],errors=[];
    const label=broken?"broken-map":"valid-map";
    let marker=false;
    const rejected=/\[match\] map rejected: maps\/exception-contract-broken\.json: JSON error at/;
    const firstFrame=/\[loading\].*first map frame/;
    page.on("console",m=>{
        const msg=m.text();log.push("["+m.type()+"] "+msg);
        if((broken?rejected:firstFrame).test(msg))marker=true;
        if(m.type()==="error")errors.push(msg);
        if(broken&&firstFrame.test(msg))errors.push("invalid map rendered as a match");
    });
    page.on("pageerror",e=>errors.push(String(e)));
    // Chromium can report a fetch whose body the page has already read as net::ERR_ABORTED: seen on
    // index.data while the game went on to load the map from it. A real load failure still fails the
    // scenario (no map milestone, no draw calls); every other request error stays fatal.
    page.on("requestfailed",r=>{
        const reason=r.failure()?.errorText??"";
        if(reason==="net::ERR_ABORTED"){log.push("[requestfailed ignored] "+r.url()+" "+reason);return;}
        errors.push("request failed: "+r.url()+" "+reason);
    });
    await page.addInitScript(()=>{
        globalThis.__exceptionDraws=0;
        const proto=globalThis.WebGL2RenderingContext?.prototype;
        if(!proto)return;
        for(const name of ["drawArrays","drawElements","drawArraysInstanced","drawElementsInstanced"]){
            const original=proto[name];
            if(typeof original!=="function")continue;
            proto[name]=function(...args){
                const result=Reflect.apply(original,this,args);
                globalThis.__exceptionDraws++;
                return result;
            };
        }
    });
    try{
        await page.goto("http://127.0.0.1:"+server.address().port+"/index.html?map="+map+"&spectate",{waitUntil:"commit",timeout:180000});
        const deadline=Date.now()+180000;
        while(!marker){
            if(errors.length)throw new Error(errors.join("\n"));
            if(Date.now()>deadline)throw new Error("missing "+label+" engine milestone");
            await page.waitForTimeout(200);
        }
        // The rejected-map log alone is insufficient: require new draw calls
        // after the message (also verifies the runtime loop did not abort).
        const before=await page.evaluate(()=>globalThis.__exceptionDraws);
        await page.waitForFunction(n=>globalThis.__exceptionDraws>n,before,{timeout:60000});
        const after=await page.evaluate(()=>globalThis.__exceptionDraws);
        await page.screenshot({path:path.join(outDir,label+".png"),timeout:120000});
        if(errors.length)throw new Error(errors.join("\n"));
        console.log("PASS "+mode+" "+label+" draws "+before+" -> "+after);
    }finally{
        fs.writeFileSync(path.join(outDir,label+".log"),log.join("\n")+"\n"+errors.join("\n")+"\n");
        await context.close();
    }
}
try{
    browser=await chromium.launch({args:["--use-gl=angle","--use-angle=swiftshader","--enable-unsafe-swiftshader","--ignore-gpu-blocklist"]});
    await scenario(0,false);
    // OFF intentionally retains historical no-catch behavior. Do not require
    // it to recover from a C++ throw or call an intentional abort a pass.
    if(mode==="wasm")await scenario(index,true);
}finally{
    if(browser)await browser.close();
    await new Promise(resolve=>server.close(resolve));
}
