// テストではパッケージ管理コマンドやghが呼ばれないようにPATHを空にする。
const assert=require('node:assert/strict');
const path=require('node:path');
const {spawnSync}=require('node:child_process');
function run(script,args,ok=true){
  const r=spawnSync(process.execPath,[path.join(__dirname,script+'.cjs'),...args],
    {env:{...process.env,PATH:''},encoding:'utf8',timeout:15000});
  assert.equal(r.error,undefined);
  assert.equal(r.status,ok?0:1,r.stderr);
  return r.stdout.trim();
}
const runtime='package-runtimes';
run(runtime,['--check']);
for(const target of ['darwin','linux','win32']){
  const flag='--platform='+target;
  const cmd=run(runtime,[flag,'--all']);
  assert.match(cmd,/^(brew install|apt-get install|pacman -S)/);
  assert.match(cmd,/cairo/);
  assert.match(cmd,/ffmpeg/);
  assert.equal(run(runtime,[flag,'hajimu_pdf','hajimu_pdf']),run(runtime,[flag,'hajimu_pdf']));
  if(target!==process.platform) run(runtime,[flag,'hajimu_pdf','--install'],false);
}
run(runtime,['invalid'],false);
assert.equal(run(runtime,['--platform=linux','hajimu_nn','hajimu_linalg']),'apt-get install libopenblas0');
assert.match(run(runtime,['--platform=win32','hajimu_datetime']),/mingw-w64-ucrt-x86_64-icu/);
run(runtime,['--install'],false);
run('package-release',['hajimu_ml','--invalid'],false);
run('package-release',['unknown'],false);
const packages=require('../registry/index.json').packages;
const {targets}=require('./package-targets.cjs');
assert.equal(targets({}).length,3);
assert.throws(()=>targets({targets:[]}));
assert.throws(()=>targets({targets:['unknown']}));
assert.throws(()=>targets({targets:['macos-arm64'],'linux-x64':'unexpected'}));
for(const name of Object.keys(packages)){
  const result=run('package-release',[name]);
  assert.ok(result.endsWith(packages[name].commit+' '+targets(packages[name]).length),name);
}
console.log('PASS: dependencies, release dry runs:',Object.keys(packages).length);
