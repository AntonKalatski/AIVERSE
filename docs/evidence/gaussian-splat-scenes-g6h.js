(()=>{
const sleep=ms=>new Promise(r=>setTimeout(r,ms));
let stage="ready",id=600000,history=[];
const report=s=>window.testStatus=s+" "+history.join(" ");
const wait=async (name,f,n=350)=>{stage=name;report(name);for(let i=0;i<n;++i){const r=f();if(r)return r;await sleep(100)}throw Error("timeout")};
const query=s=>document.querySelector(s), panel=()=>query(".spl");
const check=(v,m)=>{if(!v)throw Error(m)};
const call=(method,params={})=>new Promise((resolve,reject)=>{
 const n=++id,orig=window.__aiverseReceive;
 window.__aiverseReceive=msg=>{if(msg.id!==n)return orig(msg);window.__aiverseReceive=orig;msg.error?reject(Error(msg.error)):resolve(msg.result)};
 window.webkit.messageHandlers.aiverse.postMessage({id:n,method:'studio.'+method,params});
});
const btn=t=>[...panel().querySelectorAll('button')].find(e=>e.textContent.includes(t));
const select=i=>panel().querySelectorAll('select')[i];
const change=(e,v)=>{
 Object.getOwnPropertyDescriptor(Object.getPrototypeOf(e),'value').set.call(e,String(v));
 e.dispatchEvent(new Event(e.tagName==='SELECT'?'change':'input',{bubbles:true}));
};
const preview=()=>query('.spl__view img')?.naturalWidth===480;
const run=async()=>{
 await wait("ready",()=>window.__aiverseReceive&&panel(),350);
 query('.tour__close')?.click();await wait("tour",()=>!query(".tour"));
 await wait("preview",preview);
 await wait("options",()=>select(2)?.value);
 const shot=async top=>{
  const el=top?select(0):btn("Place on");
  (top?el.parentElement:el.parentElement).scrollIntoView({block:top?"start":"end"});await sleep(400);
  const a=panel().getBoundingClientRect();
  const r=el.getBoundingClientRect();
  check(panel().contains(document.elementFromPoint(r.x+8,r.y+10)),"hidden");
  window.testRect=[Math.floor(a.x),Math.max(0,Math.floor(a.y)),Math.floor(a.width),Math.floor(Math.min(innerHeight,a.bottom)-Math.max(0,a.y))];
 };
 const path='scans/garden.aspl',copy='scans/garden.edited.aspl';
 const reopen=[...select(0).options].some(o=>o.value===copy);
 if(reopen){
  change(select(0),copy);
  await wait("reopened placement",()=>preview()&&select(1)?.options[1]?.text.includes('#2 (4.5, 5.5)'));
  change(select(1),select(1).options[1].value);
  await wait("map bake enabled",()=>!btn("Bake collision").disabled);
  await wait("saved lighting",()=>panel().innerText.includes("already has baked lighting"));await shot(true);report("PASS reopen");return;
 }
 check(select(0).value===path,"garden");
 const src=query('.spl__view img').src;
 change(query('[aria-label="Turn"]'),54);
 await wait("turn",()=>preview()&&query('.spl__view img').src!==src);
 history.push("turned");
 change(select(1),select(1).options[1].value);
 await wait("map bake",()=>!btn("Bake collision").disabled);
 btn("Bake collision").click();
 await wait("proxy",()=>panel().innerText.includes("map coordinates"));
 history.push("proxy");
 btn("Bake ambient").click();
 await wait("ambient",()=>panel().innerText.includes("already has baked lighting"));
 history.push("ambient");
 const scale=()=>[...panel().querySelectorAll("label")].find(e=>e.textContent.trim()==="Scale").querySelector("input");
 change(scale(),0);
 await wait("invalid scale",()=>btn("Save new").disabled&&panel().innerText.includes("positive scale"));
 change(scale(),0.75);
 await wait("convert",()=>!btn("Save new").disabled);
 btn("Save new").click();
 await wait("saved copy",()=>[...select(0).options].some(o=>o.value===copy));
 history.push("copy");
 change(select(0),copy);
 await wait("copy preview",()=>preview()&&select(1)?.options.length===1&&query('.spl__view img').alt.includes(copy));
 change(select(2),'scan');
 const coords=()=>panel().querySelectorAll('input.spl__num');
 change(coords()[1],4);change(coords()[2],5);
 await sleep(250);
 check(select(2).value==="scan"&&coords()[1].value==="4"&&coords()[2].value==="5","coords");
 btn("Place on").click();
 await wait("placed",()=>preview()&&select(1)?.options[1]?.text.includes('#2 (4.5, 5.5)'));
 history.push("placed",select(1).options[1].text);change(select(1),select(1).options[1].value);
 await call("save");history.push("save");
 await sleep(500);await shot(false);report("PASS Scans");
};
run().catch(e=>{report("FAIL "+stage+" "+e.message)});
})();
