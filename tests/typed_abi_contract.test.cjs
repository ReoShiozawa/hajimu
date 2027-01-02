'use strict';
// Verify loader's descriptor checks; this is not an authenticity/signature or sandbox test.
const fs=require('node:fs'),os=require('node:os'),path=require('node:path'),assert=require('node:assert/strict');
const {spawnSync}=require('node:child_process');
const d=fs.mkdtempSync(path.join(os.tmpdir(),'hajimu-typed-abi-'));
const root=path.resolve(__dirname,'..'),bin=process.env.HAJIMU_BIN||path.join(root,'nihongo');
const base=['HAJIMU_ABI_VERSION','sizeof(HajimuAbiInfo)','sizeof(Value)','sizeof(HajimuPluginInfo)','sizeof(HajimuRuntime)','offsetof(Value,string.byte_length)','0'];
const tests=[
 ['valid',base],['version',['999',...base.slice(1)]],
 ...['short-abi','short-value','short-plugin','short-runtime','string-offset','unknown-feature'].map((name,i)=>{
   const b=base.slice();b[i+1]=i===5?'UINT64_C(0x8000000000000000)':'1';return [name,b]
 })
];
function check(name,args,expected,extra=[]){
 const p=path.join(d,name+'.hjp'),c=path.join(d,name+'.c'),script=path.join(d,name+'.jp');
 const marker=path.join(d,name+'.initialized');
 fs.writeFileSync(c,`#include "hajimu_plugin.h"
static HajimuAbiInfo abi={${args.join(',')}};
HAJIMU_PLUGIN_EXPORT const HajimuAbiInfo* hajimu_plugin_abi(void){return &abi;}
static Value ping(int argc,Value* argv){(void)argc;(void)argv;return hajimu_number(42);}
HAJIMU_PLUGIN_EXPORT HajimuPluginInfo* hajimu_plugin_init(void){
 FILE* f=fopen("${marker.replace(/\\/g,'\\\\')}","wb");if(f)fclose(f);
 static HajimuPluginFunc funcs[]={{"ping",ping,0,0}};
 static HajimuPluginInfo info={"fixture","1.0.0","test","test",funcs,1};return &info;
}`);
 const build=spawnSync('cc',['-shared','-fPIC','-I'+path.join(root,'include'),...extra,c,'-o',p],{encoding:'utf8'});
 assert.equal(build.status,0,build.stderr);
 fs.writeFileSync(script,`import ${JSON.stringify(p)} as P\nprint(P.ping())\n`);
 const r=spawnSync(bin,[script],{encoding:'utf8',env:{...process.env,HAJIMU_ALLOW_LEGACY_ABI:''},timeout:5000});
 if(expected){assert.equal(r.status,0,r.stderr);assert.equal(r.stdout.trim(),'42');assert(fs.existsSync(marker))}
 else{assert.notEqual(r.status,0,name);assert(!fs.existsSync(marker),name+' initialized before check')}
}
try{
 tests.forEach(([name,args])=>check(name,args,name==='valid'));
 if(process.platform==='darwin'&&process.arch==='arm64'){
    check('wrong-cpu',base,false,['-arch','x86_64']);console.log('Real x86_64 Mach-O plugin refused on arm64');
 }
 const wrong=path.join(d,'invalid.hjp'),script=path.join(d,'invalid.jp');
 fs.writeFileSync(wrong,Buffer.from('Not a binary'));
 fs.writeFileSync(script,`import ${JSON.stringify(wrong)} as P\nprint(P.ping())\n`);
 assert.notEqual(spawnSync(bin,[script],{encoding:'utf8'}).status,0);
 console.log('ABI descriptor fields and invalid binary refused before plugin init');
}finally{fs.rmSync(d,{recursive:true,force:true});}
