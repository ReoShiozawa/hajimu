// ロード試験済みの成果物を登録する。既定は読み取り専用で、署名は別工程。
const fs = require('node:fs');
const path = require('node:path');
const crypto = require('node:crypto');
const assert = require('node:assert/strict');
const root = path.resolve(__dirname, '..');
const indexPath = path.join(root, 'registry/index.json');
const registry = JSON.parse(fs.readFileSync(indexPath));
const {platforms:targets,targets:supported}=require('./package-targets.cjs');
const output = path.join(root,'registry/binaries');
const sha = data => crypto.createHash('sha256').update(data).digest('hex');
// 別OS向けの成果物を誤って登録しない。実ロードは各OSのCIで別途確認する。
function checkMachine(bytes, os, name) {
  if (os === 'windows-x64') {
    assert.equal(bytes.readUInt16LE(0), 0x5a4d, name);
    const offset = bytes.readUInt32LE(0x3c);
    assert.equal(bytes.readUInt32LE(offset), 0x4550, name);
    assert.equal(bytes.readUInt16LE(offset+4), 0x8664, name);
    assert(bytes.readUInt16LE(offset+22) & 0x2000, name);
  } else if (os === 'linux-x64') {
    assert.equal(bytes.readUInt32BE(0), 0x7f454c46, name);
    assert.equal(bytes[4], 2, name);
    assert.equal(bytes.readUInt16LE(16), 3, name);
    assert.equal(bytes.readUInt16LE(18), 62, name);
  } else {
    assert.equal(bytes.readUInt32LE(0), 0xfeedfacf, name);
    assert.equal(bytes.readUInt32LE(4), 0x0100000c, name);
  }
}
const register = process.argv[2] === '--register';
const target = process.argv[3];
if (register) {
  assert(targets.includes(target), '対象OS・CPUを指定してください');
  const stage = path.join(root,'build/packages',target);
  const pending = [];
  for (const [name,pkg] of Object.entries(registry.packages)) {
    if (!supported(pkg).includes(target)) continue;
    assert(/^[a-zA-Z0-9_-]+$/.test(name));
    const receipt = JSON.parse(fs.readFileSync(path.join(stage,name+'.json')));
    assert.deepEqual(receipt,{commit:pkg.commit,version:pkg.version,target},name);
    const data = fs.readFileSync(path.join(stage,name+'.hjp'));
    checkMachine(data,target,name);
    assert(data.length && !data.includes(root), name+' に開発環境のパスが残っています');
    pkg[target] = sha(data);
    pending.push([path.join(output,pkg[target]+'.hjp'),data]);
  }
  fs.mkdirSync(output,{recursive:true});
  for (const [file,data] of pending) {
    if (fs.existsSync(file)) assert.equal(sha(fs.readFileSync(file)),sha(data));
    else fs.writeFileSync(file,data,{flag:'wx'});
  }
  fs.writeFileSync(indexPath,JSON.stringify(registry,null,2)+'\n');
  console.log('登録後に差分を確認し scripts/sign-registry.sh で署名してください。');
}
for (const platform of targets) {
  let count = 0, required = 0;
  for (const [name,pkg] of Object.entries(registry.packages)) {
    if (!supported(pkg).includes(platform)) continue;
    required++;
    const digest = pkg[platform];
    if (!digest) continue;
    assert(/^[a-f0-9]{64}$/.test(digest),name);
    const data = fs.readFileSync(path.join(output,digest+'.hjp'));
    checkMachine(data,platform,name);
    assert.equal(sha(data),digest,name);
    count++;
  }
  console.log(platform,count+'/'+required);
  if (process.argv.includes('--strict') && count !== required)
    process.exitCode = 1;
}
