'use strict';
const assert = require('node:assert/strict');
const {execFileSync} = require('node:child_process');
const fs = require('node:fs');
const path = require('node:path');
const os = require('node:os');
const crypto = require('node:crypto');
const root = fs.mkdtempSync(path.join(os.tmpdir(),'hajimu-publish-'));
const source = path.join(root,'sample');
const output = path.join(root,'dist');
const customer = path.join(root,'project');
const exe = path.resolve(process.env.HAJIMU_BIN || path.join(__dirname,'../nihongo'));
const env = {...process.env, HAJIMU_BIN:exe, HAJIMU_REGISTRY:path.join(root,'index.json')};
delete env.HAJIMU_REGISTRY_PUBLIC_KEY;
function run(cwd,cmd,...args) {
  return execFileSync(cmd,args,{cwd,env,stdio:'pipe',encoding:'utf8',timeout:30000}).trim();
}
const git = (...args)=>run(source,'git',...args);
const publish = (...args)=>run(source,process.execPath,path.join(__dirname,'../tools/publish.cjs'),'example/sample',...args);
const use = (...args)=>run(customer,exe,...args);
try {
  fs.mkdirSync(source);
  fs.mkdirSync(customer);
  const manifest = {schema_version:2,name:'sample',version:'1.0.0',entry:'main.jp',
    description:'加算の例',license:'MIT',dependencies:{}};
  for (const [file,text] of Object.entries({'README.md':'# sample','LICENSE':'Test fixture',
    'main.jp':'関数 加算(a, b):\n    返す a + b\n終わり\n','hajimu.json':JSON.stringify(manifest)}))
    fs.writeFileSync(path.join(source,file),text);
  git('init','-q');
  git('config','user.name','Test');
  git('config','user.email','test@example.invalid');
  git('add','.');
  git('commit','-qm','initial');
  publish();
  assert.ok(!fs.existsSync(output));
  publish('--out',output);
  assert.throws(()=>publish('--out',output));
  const request = JSON.parse(fs.readFileSync(path.join(output,'registry-request.json')));
  assert.equal(request.commit,git('rev-parse','HEAD'));
  assert.equal(request.sha256,crypto.createHash('sha256').update(fs.readFileSync(path.join(output,request.archive))).digest('hex'));
  assert.match(run(output,'unzip','-p',request.archive,'sample/main.jp'),/加算/);
  fs.writeFileSync(path.join(source,'.env'),'not for distribution');
  assert.throws(()=>publish());
  git('add','-f','.env');
  git('commit','-qm','not for release');
  assert.throws(()=>publish());
  // 上流のHEADが進んでも申請時点のコミットだけを新規に導入する。
  fs.writeFileSync(env.HAJIMU_REGISTRY,JSON.stringify({schema_version:1,packages:{
    sample:{version:request.version,description:request.description,source,commit:request.commit}}}));
  use('pkg','init');
  use('pkg','add','sample');
  use('pkg','audit');
  assert.equal(JSON.parse(fs.readFileSync(path.join(customer,'hajimu.lock'))).packages.sample.commit,request.commit);
  assert.ok(!fs.existsSync(path.join(customer,'hajimu_packages/sample/.env')));
  fs.writeFileSync(path.join(customer,'use.jp'),'取り込む "sample" として M\n表示(M.加算(19,23))\n');
  assert.equal(use('use.jp'),'42');
  console.log('Author archive, registry request and pinned consumer: OK');
} finally { fs.rmSync(root,{recursive:true,force:true}); }
