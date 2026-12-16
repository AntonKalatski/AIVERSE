// Run from the Studio frontend with Playwright available to Node. Exercise the
// actual React form and bridge envelope. The native host is tested separately.
import assert from 'node:assert/strict';
import { createRequire } from 'node:module';
import { resolve } from 'node:path';
const require = createRequire(import.meta.url);
const { chromium } = require('playwright');
const { build } = require(resolve('node_modules/esbuild'));
const { outputFiles } = await build({
  bundle: true, write: false, outfile:'season.js', jsx: 'automatic', format: 'iife',
  stdin: { loader: 'tsx', resolveDir: process.cwd(), contents: `
    import {createRoot} from 'react-dom/client';
    import Inspector from './src/panels/TerrainSeasonInspector';
    const value = {fields:['snow','ice'], cover:{level:'physis'}, water:{floodMax:1}};
    createRoot(document.querySelector('main')).render(
      <Inspector value={value} project="FrozenLake" onChanged={()=>window.refreshed++}/>);
  ` },
});
const browser = await chromium.launch({executablePath:process.env.SEASON_CHROMIUM,headless:true});
try {
  const page = await browser.newPage({viewport:{width:320,height:680}});
  await page.setContent('<main></main>');
  await page.evaluate(()=>{
    window.writes=[];
    window.refreshed=0;
    window.__aiverseLinux={postMessage({id,method,params}){
      window.writes.push({method,params});
      window.__aiverseReceive({id,result:{result:window.writes.length===1 ? {error:'Stale project'} : {ok:true}}});
    }};
  });
  await page.addScriptTag({content:outputFiles[0].text});
  await page.getByLabel('Snow field').selectOption('snow');
  await page.getByLabel('Ice field').selectOption('ice');
  await page.getByLabel('Snow source').selectOption('amount');
  await page.getByLabel('Ice source').selectOption('physis');
  await page.getByLabel('Snow lift (m)').fill('0.25');
  const rise=page.getByLabel('Max water rise (m)');
  const apply=page.getByRole('button',{name:'Apply seasonal cover'});
  await rise.fill('11');
  await apply.click();
  assert.equal(await page.evaluate(()=>window.writes.length),0);
  await rise.fill('0.45');
  await apply.click();
  await page.getByRole('alert').waitFor();
  assert.equal(await page.evaluate(()=>window.refreshed),0);
  await apply.click();
  await page.getByRole('status').waitFor();
  assert.equal(await page.evaluate(()=>window.refreshed),1);
  const write={method:'studio.op',params:{op:'terrain_season_set',expectedProject:'FrozenLake',
    params:{snowField:'snow',iceField:'ice',snowMode:'amount',iceMode:'physis',snowLift:.25,floodMax:.45}}};
  assert.deepEqual(await page.evaluate(()=>window.writes),[write,write]);
  console.log('PASS Terrain form validation, guarded submit, error handling and refresh');
} finally { await browser.close(); }
