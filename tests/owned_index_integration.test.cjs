'use strict';
const fs=require('node:fs'),os=require('node:os'),path=require('node:path');
const assert=require('node:assert/strict');
const {spawnSync}=require('node:child_process');
const {pathToFileURL}=require('node:url');
const root=path.resolve(__dirname,'..');
const bin=process.env.HAJIMU_BIN||path.join(root,'nihongo');
const d=fs.mkdtempSync(path.join(os.tmpdir(),'hajimu-owned-index-'));
function run(...a){const r=spawnSync(bin,a,{encoding:'utf8',timeout:30000});assert.equal(r.status,0,r.stderr||r.error);return r.stdout;}
function native(source,expected,name){
    const file=path.join(d,name+'.jp'),bc=path.join(d,name+'.hjp');
    fs.writeFileSync(file,source);assert.equal(run(file).trim(),expected);
    run('build',file,bc);assert.equal(run(bc).trim(),expected);
}
const ordinary=fs.readFileSync(path.join(__dirname,'owned_index_transfer.jp'),'utf8');
const nativeSource=`
var parent_packet=[[1,2,3]]
P.keep(parent_packet[0])
parent_packet[0][2]=999
if P.check_retained()!=true then
    throw "retained plugin argument changed"
end
var count_accepted=0
for i from 1 to 4096:
    if B.inspect(parent_packet[0])==true then
        count_accepted+=1
    end
end
assert(count_accepted==4096,"borrowed plugin arguments")
assert(P.check_retained(),"retained after second plugin")
P.release()
function packet_in_task(input):
    return input[0]
end
var async_job=async_run(packet_in_task,[[7,8]])
var async_packet=await_task(async_job,3)
assert(async_packet[0]==7 and async_packet[1]==8,"async result")
print("plugin and async ownership passed")
`;
const fixture=`#include "hajimu_plugin.h"
static Value retained;
static Value keep(int argc,Value* argv){(void)argc; retained=argv[0];return hajimu_null();}
static Value read_saved(int argc,Value* argv){(void)argc;(void)argv;return hajimu_bool(retained.type==VALUE_ARRAY&&retained.array.length==3&&retained.array.elements[2].number==3);}
static Value release(int argc,Value* argv){(void)argc;(void)argv;free(retained.array.elements);retained=hajimu_null();return retained;}
static Value inspect(int argc,Value* argv){(void)argc;return hajimu_bool(argv[0].type==VALUE_ARRAY&&argv[0].array.length==3&&argv[0].array.elements[2].number==999);}
static HajimuPluginFunc funcs[]={{"keep",keep,1,1},{"check_retained",read_saved,0,0},{"release",release,0,0},{"inspect",inspect,1,1}};
HAJIMU_PLUGIN_ABI_EXPORT()
HAJIMU_PLUGIN_EXPORT bool hajimu_plugin_borrows_arguments(BuiltinFn fn){return fn==inspect;}
HAJIMU_PLUGIN_EXPORT HajimuPluginInfo* hajimu_plugin_init(void){static HajimuPluginInfo info={"fixture","1.0.0","test","test",funcs,4};return &info;}
`;
async function main(){
 native(ordinary,"owned index transfer passed","alias");
 // Go through actual plugin loader twice, not direct C argument emulation. Each loaded plugin has distinct lifetime.
 const c=path.join(d,'fixture.c');fs.writeFileSync(c,fixture);
 const plugins=['retaining','borrowing'].map(x=>path.join(d,x+'.hjp'));
 for(const p of plugins){
    const r=spawnSync('cc',['-shared','-fPIC','-I'+path.join(root,'include'),c,'-o',p],{encoding:'utf8'});
    assert.equal(r.status,0,r.stderr);
 }
 native(`import "${plugins[0]}" as P\nimport "${plugins[1]}" as B\n`+nativeSource,"plugin and async ownership passed","ownership");
 // A failed or cancelled evaluation cannot expose a borrowed environment.
 const fail=path.join(d,'failure.jp');
 fs.writeFileSync(fail,'var a=[[1],[2]]\nprint(a[1e40])\n');
 assert.notEqual(spawnSync(bin,[fail],{encoding:'utf8'}).status,0);
 const cancel=`
function repeated_index():
    var a=[range(0,1024)]
    while true:
        var item=a[0]
    end
end
var task=async_run(repeated_index)
sleep(0.05)
task_cancel(task)
sleep(0.2)
# Detached worker termination must not invalidate main-thread local reads.
var parent=[[100,200]]
assert(parent[0][1]==200,"cancellation affected main evaluation")
print("cancel path passed")
`;
 native(cancel,"cancel path passed","cancel");
 if(process.env.HAJIMU_WASM_JS){
    const js=path.resolve(process.env.HAJIMU_WASM_JS),lines=[],errs=[];
    const {default:create}=await import(pathToFileURL(js).href);
    const rt=await create({wasmBinary:fs.readFileSync(js.replace(/\.(m?js)$/,'.wasm')),print:s=>lines.push(s),printErr:s=>errs.push(s)});
    // WASM's plugin/OS tasks are intentionally excluded.
    assert.equal(rt.ccall('hajimu_run_source','number',['string'],[ordinary]),0,errs.join('\n'));
    assert.deepEqual(lines,['owned index transfer passed']);
    console.log('Owned index: WASM source');
 }
 console.log('Owned index: native + bytecode alias, scope, GC, exceptions, two plugin ownership modes, async success and cancel');
}
main().catch(e=>{console.error(e);process.exitCode=1}).finally(()=>fs.rmSync(d,{recursive:true,force:true}));
