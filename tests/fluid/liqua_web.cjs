// Run from the repository with Playwright available and LIQUA_DEMO pointing at the built directory.
const {chromium}=require('playwright');
const fs=require('node:fs');
const http=require('node:http');
const path=require('node:path');
const assert=require('node:assert/strict');
const root=process.env.LIQUA_DEMO;
const types={'index.html':'text/html','index.js':'text/javascript','index.wasm':'application/wasm'};
const server=http.createServer((req,res)=>{
    const file=new URL(req.url,'http://localhost').pathname.slice(1)||'index.html';
    if (!Object.hasOwn(types,file)) { res.writeHead(204);res.end();return; }
    res.setHeader('Content-Type',types[file]);
    res.setHeader('Cache-Control',file==='index.html'?'no-cache':'max-age=300');
    res.end(fs.readFileSync(path.join(root,file)));
});
(async()=>{
    await new Promise(resolve=>server.listen(0,'127.0.0.1',resolve));
    const browser=await chromium.launch({channel:'chrome'});
    try {
        const page=await browser.newPage({locale:'en-US',viewport:{width:1080,height:840}});
        const url='http://127.0.0.1:'+server.address().port+'/';
        const errors=[];
        page.on('pageerror',e=>errors.push(e.message));
        page.on('console',m=>{
            if(m.type()==='error')errors.push(m.text());
            if(m.text().startsWith('LIQUA'))console.log(m.text());
        });
        async function frame(name) {
            await page.waitForSelector('body[data-result]',{timeout:120000});
            assert.equal(await page.getAttribute('body','data-result'),'ready');
            const canvas=page.locator('canvas');
            const data=await canvas.evaluate(c=>{
                const ctx=c.getContext('webgl2');
                if(ctx.getError()!==ctx.NO_ERROR)throw new Error('WebGL error');
                return c.toDataURL();
            });
            const png=Buffer.from(data.split(',')[1],'base64');
            assert.ok(png.length>12000);
            fs.writeFileSync(path.join(root,name+'.png'),png);
            console.log(name,png.length,'PNG bytes',Math.round(await page.evaluate(()=>performance.now())),'ms');
            return png;
        }
        await page.goto(url);
        const first=await frame('mesh');
        await page.goto(url+'?surface=mesh&tick=36&bend=18');
        assert.ok(first.equals(await frame('repeat')));
        async function apply() {
            await Promise.all([page.waitForNavigation(),page.locator('#apply').click()]);
        }
        await page.locator('#bend').fill('0');
        await apply();
        assert.ok(!first.equals(await frame('straight')));
        await page.locator('#bend').fill('18');
        await page.locator('#surface').selectOption('splats');
        await apply();
        assert.ok(!first.equals(await frame('splats')));
        await page.locator('#tick').fill('90');
        await page.locator('#surface').selectOption('mesh');
        await apply();
        assert.ok(!first.equals(await frame('spread')));
        await Promise.all([page.waitForNavigation(),page.locator('#reset').click()]);
        assert.ok(first.equals(await frame('reset')));
        assert.deepEqual(errors,[]);
        console.log('LIQUA WebGL2 cold/repeat/refraction/splats/tick/reset PASS');
    } finally {await browser.close();}
})().catch(e=>{console.error(e);process.exitCode=1;}).finally(()=>server.close());
