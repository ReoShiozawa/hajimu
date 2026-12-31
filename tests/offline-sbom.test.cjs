'use strict';
const assert=require('node:assert/strict'),fs=require('node:fs'),path=require('node:path'),os=require('node:os'),crypto=require('node:crypto');
const {spawnSync}=require('node:child_process');
const tool=path.resolve(__dirname,'../scripts/offline-sbom.cjs');
const dir=fs.mkdtempSync(path.join(os.tmpdir(),'hajimu-offline-sbom-'));
const h=bytes=>crypto.createHash('sha256').update(bytes).digest('hex');
const manifest=(name,deps,entry='main.haj')=>({schema_version:2,name,version:'1.0.0',entry,dependencies:Object.fromEntries(deps.map(v=>[v,{version:'1.0.0'}])),license:'MIT'});
const macho=cpu=>{const b=Buffer.alloc(32);b.writeUInt32LE(0xfeedfacf,0);b.writeUInt32LE(cpu,4);b.writeUInt32LE(6,12);return b;};
const pinned=macho(0x0100000c);
const lock={schema_version:1,packages:{
    beta:{version:'1.0.0',source:'https://secret:password@github.com/example/private',commit:'2'.repeat(40),distribution:'source'},
    alpha:{version:'1.0.0',source:'example/alpha',commit:'1'.repeat(40),distribution:'dist','macos-arm64':h(pinned)}
}};
function write(rel,content){const full=path.join(dir,rel);fs.mkdirSync(path.dirname(full),{recursive:true});fs.writeFileSync(full,Buffer.isBuffer(content)?content:typeof content==='string'?content:JSON.stringify(content));}
function run(...args){return spawnSync(process.execPath,[tool,dir,'--target','macos-arm64',...args],{encoding:'utf8',timeout:5000});}
function good(...args){const r=run(...args);assert.equal(r.status,0,r.stderr);return r.stdout;}
function rejected(re,...args){const r=run(...args);assert.notEqual(r.status,0);assert.equal(r.stdout,'');if(re)assert.match(r.stderr,re);}
try{
 write('hajimu.json',manifest('demo',['alpha']));
 write('hajimu.lock',lock);
 const only=JSON.parse(good('--lock-only'));assert.equal(only.components.length,2);
 assert(only.metadata.properties.some(p=>p.name==='hajimu:dependency_graph'&&p.value==='root_only'));
 rejected(/ENOENT/);
 write('hajimu_packages/alpha/hajimu.json',manifest('alpha',['beta'],'hajimu-prebuilt.hjp'));
 write('hajimu_packages/alpha/hajimu-prebuilt.hjp',pinned);
 write('hajimu_packages/beta/hajimu.json',manifest('beta',[]));
 write('hajimu_packages/beta/main.haj','print(1)\n');
 const first=good(),bom=JSON.parse(first);
 assert.equal(first,good());assert.equal(bom.bomFormat,'CycloneDX');assert.equal(bom.specVersion,'1.5');
 assert.deepEqual(bom.components.map(c=>c.name),['alpha','beta']);
 assert(!first.includes('secret:password')&&!first.includes(dir));
 assert.deepEqual(bom.components[0].hashes,[{alg:'SHA-256',content:h(pinned)}]);
 assert(bom.components[1].properties.some(x=>x.value==='measured_only'));
 assert.deepEqual(bom.dependencies[1].dependsOn,[bom.components[1]['bom-ref']]);
 rejected(/hashなし: beta/,'--require-pinned-binary');
 write('hajimu_packages/alpha/hajimu-prebuilt.hjp',Buffer.from([0]));
 rejected(/固定バイナリ不一致/);
 write('hajimu_packages/alpha/hajimu-prebuilt.hjp',pinned);
 write('hajimu_packages/beta/hajimu.json',manifest('beta',['alpha']));
 rejected(/依存循環/);
 write('hajimu_packages/beta/hajimu.json',manifest('beta',['missing']));
 rejected(/lockに無い依存/);
 write('hajimu_packages/beta/hajimu.json',manifest('beta',[],'../alpha/hajimu-prebuilt.hjp'));
 rejected(/経路逸脱/);
 write('hajimu_packages/beta/hajimu.json',manifest('beta',[]));
 if(process.platform!=='win32'){
     const target=path.join(dir,'hajimu_packages/beta/main.haj');
     fs.unlinkSync(target);
     fs.symlinkSync(path.join(dir,'hajimu.json'),target);
     rejected(/symlink/);
     fs.unlinkSync(target);
     write('hajimu_packages/beta/main.haj','print(1)');
 }
 const raw=JSON.stringify(lock);
 write('hajimu.lock',raw.replace('"version":"1.0.0"','"version":"1.0.0","ver\\u0073ion":"1.0.0"'));
 rejected(/重複キー/);
 write('hajimu.lock',raw);
 const allPinned=JSON.parse(raw);
 allPinned.packages.beta['macos-arm64']=h(macho(0x01000007));
 write('hajimu.lock',allPinned);
 write('hajimu_packages/beta/hajimu.json',manifest('beta',[],'hajimu-prebuilt.hjp'));
 write('hajimu_packages/beta/hajimu-prebuilt.hjp',macho(0x01000007));
 rejected(/target\/種類不一致/,'--require-pinned-binary');
 allPinned.packages.beta['macos-arm64']=h(macho(0x0100000c));
 write('hajimu.lock',allPinned);
 write('hajimu_packages/beta/hajimu-prebuilt.hjp',macho(0x0100000c));
 assert.equal(JSON.parse(good('--require-pinned-binary')).components.length,2);
 // ELF/PE構造は実OS起動ではなく、合成ヘッダーの識別のみ。
 const elf=Buffer.alloc(64);elf.writeUInt32BE(0x7f454c46);elf[4]=2;elf[5]=1;elf.writeUInt16LE(3,16);elf.writeUInt16LE(62,18);
 const pe=Buffer.alloc(256);pe.write('MZ');pe.writeUInt32LE(128,60);pe.writeUInt32LE(0x4550,128);pe.writeUInt16LE(0x8664,132);pe.writeUInt16LE(0x2000,150);
 for(const [target,binary] of [['linux-x64',elf],['windows-x64',pe]]){
    for(const n of ['alpha','beta']){
        allPinned.packages[n][target]=h(binary);
        write('hajimu_packages/'+n+'/hajimu-prebuilt.hjp',binary);
    }
    write('hajimu.lock',allPinned);
    const verified=JSON.parse(good('--target',target,'--require-pinned-binary'));
    assert(verified.components.every(c=>c.properties.some(p=>p.name==='hajimu:entry_compatibility'&&p.value.startsWith('target_header_match_'))));
 }
 console.log('Offline SBOM: deterministic graph, pinned digest, measured scope, lock-only, redaction, corrupt/unsafe refusal passed');
}finally{fs.rmSync(dir,{recursive:true,force:true});}
