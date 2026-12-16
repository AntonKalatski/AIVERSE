// Serve just the four replay files on loopback. Run with Node and Playwright.
// --serve exposes the same page for a separately allocated mobile browser.
import { createRequire } from 'node:module';
import { createServer } from 'node:http';
import { readFile, mkdir } from 'node:fs/promises';
import { join } from 'node:path';
import assert from 'node:assert/strict';
const root = process.argv[2];
// On an allocated device only, use a dedicated forwarded Chrome DevTools
// port and reverse the loopback HTTP port. Never navigate an existing tab.
const android = process.argv[4] === '--android';
const serve = process.argv[3] === '--serve';
const files = new Map([
  ['/', ['index.html','text/html; charset=utf-8']],
  ['/season.json', ['season.json','application/json']],
  ...['vert','frag'].map(ext=>['/es300-terrain-t0-nogrid.'+ext,['es300-terrain-t0-nogrid.'+ext,'text/plain']]),
]);
const server = createServer(async (req,res)=>{
  const item=files.get(new URL(req.url,'http://localhost').pathname);
  if (!item) {res.writeHead(404).end();return;}
  try {
    const data=await readFile(join(root,item[0]));
    res.writeHead(200,{'Content-Type':item[1], 'Cache-Control':'public, max-age=600', 'Content-Length':data.length});
    res.end(data);
  } catch {res.writeHead(500).end();}
});
await new Promise(resolve=>server.listen(android?Number(process.argv[6]):serve?Number(process.argv[4]||8176):0,'127.0.0.1',resolve));
const url='http://127.0.0.1:'+server.address().port+'/';
if (serve) console.log(url);
else {
  let browser, page;
  try {
    const {chromium}=createRequire(import.meta.url)('playwright');
    browser=android ? await chromium.connectOverCDP('http://127.0.0.1:'+Number(process.argv[5]))
      : await chromium.launch({executablePath:process.env.SEASON_CHROMIUM,headless:true,args:['--enable-webgl','--enable-unsafe-swiftshader']});
    page=android ? await browser.contexts()[0].newPage() : await browser.newPage({viewport:{width:1024,height:820}});
    await mkdir(process.argv[3],{recursive:true});
    console.log('Chromium',browser.version(),'loopback');
    for (const visit of ['cold','repeat']) {
      await page.goto(url+'?verify');
      await page.waitForFunction(()=>window.seasonResult);
      const result=await page.evaluate(()=>{
        const gl=document.querySelector('canvas').getContext('webgl2');
        const dbg=gl?.getExtension('WEBGL_debug_renderer_info');
        const resources=performance.getEntriesByType('resource').filter(x=>!x.name.includes('favicon'));
        return {...window.seasonResult, android:/Android/.test(navigator.userAgent), renderer:dbg&&gl.getParameter(dbg.UNMASKED_RENDERER_WEBGL),
          bytes:performance.getEntriesByType('navigation')[0].transferSize+resources.reduce((n,x)=>n+x.transferSize,0),
          dataTransfers:resources.map(x=>x.transferSize)};
      });
      console.log(visit,JSON.stringify(result));
      assert.equal(result.pass,true);
      assert.equal(result.dataTransfers.length,3);
      if(android) {
        assert.ok(result.android && result.renderer && !/swiftshader|llvmpipe|software/i.test(result.renderer),
          'Require Android hardware WebGL2');
      }
      if(visit==='cold') assert.ok(result.dataTransfers.every(n=>n>0));
      if(visit==='repeat') assert.ok(result.dataTransfers.every(n=>n===0));
    }
    for (const [index,name] of ['bare','snow','frozen','thaw','flood','receded'].entries()) {
      await page.evaluate(i=>window.showSeason(i),index);
      await page.locator('canvas').screenshot({path:join(process.argv[3],name+'.png')});
    }
    if(!android) await page.setViewportSize({width:390,height:844});
    await page.goto(url+'?lang=ru&verify');
    await page.waitForFunction(()=>window.seasonResult);
    assert.ok(await page.evaluate(()=>window.seasonResult.pass && document.body.scrollWidth <= innerWidth));
    await page.goto(url+'?lang=ru');
    await page.waitForFunction(()=>document.querySelector('#phase').textContent==='Снег');
    await page.locator('main').screenshot({path:join(process.argv[3],'demo-ru.png')});
    await page.goto(url);
    await page.waitForFunction(()=>document.querySelector('#phase').textContent==='Ice');
    await page.locator('main').screenshot({path:join(process.argv[3],'demo-en.png')});
    console.log('PASS WebGL2 seasonal replay, cached revisit and automatic RU/EN demo');
  } finally {await page?.close();await browser?.close();server.close();}
}
