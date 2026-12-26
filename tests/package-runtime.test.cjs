// OSに変更を加えず、パッケージマネージャーに渡す引数と失敗時の復旧を検証する。
const assert=require('node:assert/strict');
const fs=require('node:fs');
const path=require('node:path');
const {spawnSync}=require('node:child_process');
const root=path.resolve(__dirname,'..');
const bin=path.resolve(process.argv[2]||'./nihongo');
const cwd=fs.mkdtempSync(path.join(require('node:os').tmpdir(),'hajimu-runtime-'));
const env={...process.env, PATH:cwd+path.delimiter+process.env.PATH,
  HAJIMU_REGISTRY:path.join(root,'registry/index.json'),
  HAJIMU_REGISTRY_PUBLIC_KEY:path.join(root,'registry/public-key.pem'),
  GIT_TERMINAL_PROMPT:'0'};
const log=path.join(cwd,'invocation');
function run(args,ok=true){
  const r=spawnSync(bin,['pkg',...args],{cwd,env,encoding:'utf8',timeout:60000});
  assert.ifError(r.error);
  assert.equal(r.status,ok?0:1,r.stdout+r.stderr);
  return r.stdout.trim();
}
try {
  const mac=process.platform==='darwin';
  const command=mac?'brew':'apt-get';
  const expected=mac?'install cairo':'install libcairo2 fonts-noto-cjk';
  fs.writeFileSync(path.join(cwd,command),'#!/bin/sh\nprintf "%s" "$*" > invocation\nexit "$TEST_STATUS"\n',{mode:0o700});
  env.TEST_STATUS='0';
  assert.equal(run(['runtime','hajimu_pdf']),command+' '+expected);
  assert.equal(run(['実行環境','hajimu_pdf']),command+' '+expected);
  run(['runtime','unknown','--install'],false);
  run(['add','local/path','--with-runtime'],false);
  run(['install','--with-runtime'],false);
  run(['runtime','hajimu_pdf','--install','--install'],false);
  run(['runtime','hajimu_ml','--install']);
  assert.ok(!fs.existsSync(log));
  if(mac || /^VERSION_ID="24\.04"$/m.test(fs.readFileSync('/etc/os-release','utf8'))){
    run(['runtime','hajimu_pdf','--install']);
    assert.equal(fs.readFileSync(log,'utf8'),expected);
    if(process.argv.includes('--integration')){
      fs.unlinkSync(log);
      run(['init']);
      run(['add','hajimu_pdf']);
      assert.ok(!fs.existsSync(log));
      env.TEST_STATUS='17';
      run(['add','--with-runtime','hajimu_pdf'],false);
      assert.equal(fs.readFileSync(log,'utf8'),expected);
      run(['audit']);
      env.TEST_STATUS='0';
      run(['runtime','hajimu_pdf','--install']);
      run(['追加','hajimu_pdf','--with-runtime']);
    }
  }
  console.log('PASS: package runtime');
} finally {fs.rmSync(cwd,{recursive:true,force:true});}
