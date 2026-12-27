'use strict';
const {spawn,spawnSync} = require('node:child_process');
const fs = require('node:fs');
const path = require('node:path');
const net = require('node:net');
const crypto = require('node:crypto');
const os = require('node:os');
const {once} = require('node:events');
const {setTimeout:wait} = require('node:timers/promises');
const assert = require('node:assert/strict');
const root=path.join(__dirname,'..');
const exe=path.resolve(process.env.HAJIMU_BIN || path.join(root,'nihongo'));
const cwd=fs.mkdtempSync(path.join(os.tmpdir(),'local-notes-'));
const token=crypto.randomBytes(32).toString('hex');
const headers={Authorization:'Bearer '+token,Connection:'close'};
function rss(pid) {
  const sample=spawnSync('ps',['-o','rss=','-p',String(pid)],{encoding:'utf8'});
  assert.equal(sample.status,0);
  const kib=Number(sample.stdout.trim());
  assert.ok(kib>0);
  return kib/1024;
}

async function exercise(pass) {
  const listener=net.createServer().listen(0,'127.0.0.1');
  await once(listener,'listening');
  const port=listener.address().port;
  await new Promise(resolve=>listener.close(resolve));
  const base='http://127.0.0.1:'+port;
  const server=spawn(exe,['notes.jp',String(port)],{cwd,env:{...process.env,HAJIMU_NOTES_TOKEN:token}});
  const stopped=once(server,'close');
  let log='';
  for (const stream of [server.stderr,server.stdout]) stream.on('data',b=>{log=(log+b).slice(-3000);});
  const get=(url,options)=>fetch(base+url,{...options,signal:AbortSignal.timeout(4000)});
  try {
    for (let attempt=0;;attempt++) {
      if (attempt>100 || server.exitCode!==null || server.signalCode) throw Error('startup: '+log);
      const probe=await get('/health').catch(()=>null);
      if (probe) { assert.equal(await probe.text(),'ready'); break; }
      await wait(50);
    }
    assert.equal((await get('/notes')).status,401);
    assert.equal((await get('/notes',{method:'POST',body:'unauthorized'})).status,401);
    if (!pass) {
      assert.equal((await get('/notes',{headers,method:'POST',body:''})).status,400);
      const saved=await get('/notes',{headers,method:'POST',body:"O'Reilly <日本語>"});
      assert.equal(saved.status,201,await saved.text());
    }
    const latest=await get('/notes',{headers});
    assert.equal(latest.status,200);
    assert.match(await latest.text(),/Reilly &lt;日本語&gt;/);
    const soak=process.argv.includes('--soak');
    const count=soak ? 1000 : 10;
    const samples=[];
    for (let i=0;i<count;i++) {
      const page=await get('/notes',{headers});
      assert.equal(page.status,200);
      assert.match(await page.text(),/Reilly/);
      if (soak && (i+1)%100===0) samples.push(rss(server.pid));
    }
    if (soak) {
      console.log('RSS MiB per 100 requests:',samples.map(x=>x.toFixed(1)).join(', '));
      assert.ok(Math.max(...samples)-samples[0] < 24,'Web RSS increased by 24 MiB after warm-up');
    }
  } catch (e) {
    console.error(log);
    throw e;
  } finally {
    server.kill('SIGINT');
    const timer=setTimeout(()=>server.kill('SIGKILL'),5000);
    const [code,signal]=await stopped;
    clearTimeout(timer);
    assert.equal(code,0,log+' '+signal);
  }
}
(async()=>{
  for (const file of ['notes.jp','hajimu.json'])
    fs.copyFileSync(path.join(root,'examples/local_notes',file),path.join(cwd,file));
  for (const args of [['pkg','install'],['pkg','audit']]) {
    const r=spawnSync(exe,args,{cwd,encoding:'utf8',timeout:60000});
    assert.equal(r.status,0,r.stderr);
  }
  // 公開前のローカルビルドでも同じ動作を検査する。導入済みの公式バイナリは変更しない。
  if (process.env.HAJIMU_TEST_WEB) {
    const program=path.join(cwd,'notes.jp');
    const file=path.resolve(process.env.HAJIMU_TEST_WEB).split(path.sep).join('/');
    fs.writeFileSync(program,fs.readFileSync(program,'utf8').replace('"hajimu_web"',JSON.stringify(file)));
  }
  await exercise(0);
  await exercise(1);
  console.log('Local notes: auth, SQLite, template, shutdown and restart passed');
})().catch(error=>{console.error(error);process.exitCode=1;}).finally(()=>fs.rmSync(cwd,{recursive:true,force:true}));
