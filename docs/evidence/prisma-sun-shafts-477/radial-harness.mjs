import { chromium } from 'playwright'; import fs from 'node:fs';
const bodies=JSON.parse(fs.readFileSync('./bodies.json','utf8'));
const b=await chromium.launch({args:['--use-gl=angle','--use-angle=swiftshader','--enable-unsafe-swiftshader','--ignore-gpu-blocklist']});
const p=await b.newPage(); await p.goto('file://./page.html');
// fallback source at radius 1.35 NDC, up-left (texture uv, y up): far off screen
const r=await p.evaluate(([bo])=>window.run(bo,[0.5-0.5*1.35*0.6,0.5+0.5*1.35*0.8],32,0.8),[bodies]);
for(const k of ['old','new']) fs.writeFileSync(`./${k}.png`,Buffer.from(r[k].split(',')[1],'base64'));
await b.close(); console.log('ok');
