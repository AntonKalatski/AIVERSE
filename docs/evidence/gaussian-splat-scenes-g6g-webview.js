(()=>{
const sleep=ms=>new Promise(r=>setTimeout(r,ms));
let stage="start",id=600000,history=[];
const report=s=>window.testStatus=s+" "+history.join(" ");
const wait=async (name,f,n=120)=>{stage=name;report(name);for(let i=0;i<n;++i){const r=f();if(r)return r;await sleep(100)}throw Error("timeout")};
const query=s=>document.querySelector(s), card=()=>query('.insp-comp[aria-label="Gaussian scan"]');
const field=k=>card()?.querySelector('[data-property-key="'+k+'"] input');
const value=k=>k==='visible'?field(k)?.checked:Number(field(k)?.value);
const check=(v,m)=>{if(!v)throw Error(m)};
const call=(method,params={})=>new Promise((resolve,reject)=>{
 const n=++id,orig=window.__aiverseReceive;
 window.__aiverseReceive=msg=>{if(msg.id!==n)return orig(msg);window.__aiverseReceive=orig;msg.error?reject(Error(msg.error)):resolve(msg.result)};
 window.webkit.messageHandlers.aiverse.postMessage({id:n,method:'studio.'+method,params});
});
const read=async()=>Object.fromEntries((await call('inspect',{entityId:"entity:0"})).components.find(c=>c.id==="SplatScene").properties.map(p=>[p.key,p.value]));
const refresh=()=>window.__aiverseReceive({event:"document.changed",payload:{}});
const expected={offsetX:1.125,offsetY:0.25,offsetZ:3,yaw:90,pitch:-15,roll:8,scale:2,lodBias:0.5,visible:false};
const run=async()=>{
 await wait("ready",()=>window.__aiverseReceive && query('.hier__row[data-id="entity:0"]'),350);
 query('.tour__close')?.click();
 await wait("tour closed",()=>!query(".tour"));
 query('.hier__row[data-id="entity:0"]').click();
 await wait("card",card);
 if(card().classList.contains('is-collapsed'))card().querySelector('button').click();
 await wait("loaded",()=>field("visible")&&!field("visible").disabled);card().scrollIntoView({block:"center"});await sleep(600);
 check(field("path").disabled&&field("path").value==="scans/garden.aspl","path");
 let log=[];
 const receive=window.__aiverseReceive;window.__aiverseReceive=m=>{if(m.error)history.push("error:"+m.error.slice(0,90));return receive(m)};
 const initial=await read();
 const reopen=initial.offsetY===0.25;
 if(!reopen) {
  check(initial.visible===true,"visible default");
  for(const [k,v] of Object.entries(expected)){
   const el=await wait("edit "+k,()=>field(k)&&!field(k).disabled&&field(k));
   if(k==="visible")el.click();
   else {
    el.focus();
    Object.getOwnPropertyDescriptor(HTMLInputElement.prototype,"value").set.call(el,String(v));
    el.dispatchEvent(new Event('input',{bubbles:true}));await sleep(60);
    const active=document.activeElement===el;
        if(active)el.blur();else el.dispatchEvent(new FocusEvent('focusout',{bubbles:true}));
   }
   for(let i=0;i<40;++i){await sleep(120);if((await read())[k]===v)break}
   const actual=(await read())[k]; check(actual===v,k+" native mismatch "+actual+" screen "+value(k));
   history.push(k+"="+v);
   await wait("render "+k,()=>field(k)&&!field(k).disabled&&value(k)===v);
  }
  for(const [op,want] of [["undo",true],["redo",false]]){
   await call(op);refresh();await sleep(350);
   if(!card())query('.hier__row[data-id="entity:0"]').click();
   await wait(op,()=>field("visible")&&value("visible")===want);
   check((await read()).visible===want,op);
   history.push(op);
  }
  await call("save");history.push("save");
 }else history.push("reopen");
 const final=await read();
 for(const [k,v] of Object.entries(expected))check(final[k]===v&&value(k)===v,k+" final");
 check(final.path===initial.path,"path changed");
 card().scrollIntoView({block:'center'});await sleep(450);
 const r=card().getBoundingClientRect();window.testRect=[Math.floor(r.x),Math.floor(r.y),Math.ceil(r.width),Math.ceil(r.height)];
 check(card().contains(document.elementFromPoint(r.x+80,r.y+95)),"obscured Inspector");report("PASS "+JSON.stringify(expected));
};
run().catch(e=>{report("FAIL "+stage+" "+e.message+" cards "+[...document.querySelectorAll(".insp-comp")].map(x=>x.ariaLabel).join("|")+" rows "+document.querySelectorAll(".hier__row").length+" panels "+[...document.querySelectorAll('[role=tabpanel]')].map(e=>e.dataset.panel).join(","))});
})();
