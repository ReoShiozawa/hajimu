'use strict';
const assert=require('node:assert/strict');
const os=require('node:os'),path=require('node:path'),fs=require('node:fs');
const {spawnSync}=require('node:child_process');
const root=path.resolve(__dirname,'../..'),dir=fs.mkdtempSync(path.join(os.tmpdir(),'hajimu-cancel-'));
const binary=process.env.HAJIMU_BIN || path.join(root,'nihongo');
const source=`
function spin():
    while true:
        var n=1
    end
end
function legitimate_null():
    return null
end
function answer():
    return 42
end
function fail():
    throw "worker failure"
end
function recover(x):
    return x
end
function plus(x):
    return x+1
end
print(json_encode(pool_create(1)))
var long_job=async_run(spin)
sleep(0.03)
print(json_encode(pool_create(2)))
print(json_encode(await_task_result(long_job,0)))
var queued=async_run(answer)
print(json_encode(task_cancel(queued)))
print(json_encode(await_task_result(queued,1)))
var next_job=async_run(answer)
var chained=then_do(next_job,plus)
print(json_encode(task_cancel(long_job)))
print(json_encode(await_task_result(long_job,2)))
print(json_encode(await_task_result(long_job,0)))
print(json_encode(await_task_result(next_job,2)))
print(json_encode(await_task_result(chained,2)))
var n=async_run(legitimate_null)
print(json_encode(await_task_result(n,2)))
var f=async_run(fail)
var recovery=catch_do(f,recover)
print(json_encode(await_task_result(f,2)))
print(json_encode(await_task_result(recovery,2)))
var failure=async_run(fail)
var not_run=then_do(failure,plus)
print(json_encode(await_task_result(not_run,2)))
print(json_encode(await_task_result(failure,2)))
print(json_encode(await_task_result(1e40,0)))
print(json_encode(race([-1,1e40])))
var forgotten=async_run(spin)
`;
const status=(status,value=null,error=null)=>({status,value,error});
const expected=[
    true,false,status('timeout'),true,status('cancelled',null,'キャンセルされました'),
    true,status('cancelled',null,'キャンセルされました'),status('unknown'),
    status('completed',42),status('completed',43),status('completed'),
    status('failed',null,'worker failure'),status('completed','worker failure'),
    status('failed',null,'worker failure'),status('failed',null,'worker failure'),
    status('argument',null,'無効なタスクID'),null
];
try{
 const file=path.join(dir,'main.haj');fs.writeFileSync(file,source);
 const b=path.join(dir,'main.hjp');const build=spawnSync(binary,['build',file,b],{encoding:'utf8',timeout:4000});assert.equal(build.status,0,build.stderr);
 for(const fname of [file,b]){
   for(let i=0;i<10;i++){
     const r=spawnSync(binary,[fname],{encoding:'utf8',timeout:5000});
     assert.ifError(r.error);assert.equal(r.status,0,r.stderr);
     assert.deepEqual(r.stdout.trim().split('\n').map(JSON.parse),expected);
   }
 }
 console.log('Async lifecycle: 20 actual CLI/bytecode cycles, cancel/timeout/null/error/chain/shutdown passed');
}finally{fs.rmSync(dir,{recursive:true,force:true});}
