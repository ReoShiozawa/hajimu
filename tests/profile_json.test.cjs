'use strict';
const assert=require('node:assert/strict'),fs=require('node:fs'),path=require('node:path'),os=require('node:os');
const {spawnSync}=require('node:child_process');
const root=path.resolve(__dirname,'..'),binary=process.env.HAJIMU_BIN||path.join(root,'nihongo');
const dir=fs.mkdtempSync(path.join(os.tmpdir(),'hajimu-profile-'));
function run(...args){const r=spawnSync(binary,args,{encoding:'utf8',timeout:10000});assert.ifError(r.error);return r;}
function profile(r){
    const records=r.stderr.split('\n').filter(s=>s.startsWith('HAJIMU_PROFILE '));
    assert.equal(records.length,1,r.stderr);
    const p=JSON.parse(records[0].slice('HAJIMU_PROFILE '.length));
    assert.equal(p.schema_version,1);assert.equal(p.exit_code,r.status);
    for(const key of ['read_ms','parse_ms','execute_ms','cleanup_ms','wall_total_ms','cpu_total_ms'])
        assert(Number.isFinite(p[key])&&p[key]>=0,key);
    if(process.platform!=='win32') assert(p.process_peak_rss_bytes>0);
    else assert(p.process_peak_rss_bytes===null||p.process_peak_rss_bytes>0);
    assert(p.wall_total_ms+0.01>=p.read_ms+p.parse_ms+p.execute_ms+p.cleanup_ms,p);
    return p;
}
try{
    const file=path.join(dir,'example.haj'),compiled=path.join(dir,'example.hjp');
    fs.writeFileSync(file,`function sum(a,b):
    return a+b
end
sleep(0.06)
var x=0
for i from 1 to 100:
    x=sum(x,i)
end
print(x)
`);
    assert.equal(run('build',file,compiled).status,0);
    for(const script of [file,compiled]){
        const r=run('--profile-json','--profile-ast',script);
        assert.equal(r.status,0,r.stderr);assert.equal(r.stdout.trim(),'5050');
        const p=profile(r);
        // CPU clockだけではsleepが実行時間に反映されない。
        assert(p.execute_ms>=50,p.execute_ms);
        assert(p.gc.environments_tracked>=100);
        assert(p.gc.peak_live_environments>=1);
        assert.equal(p.gc.live_after_cleanup,0);
        assert(Array.isArray(p.ast_top)&&p.ast_top.some(x=>x.count>=100));
        for(const node of p.ast_top) assert(node.inclusive_cpu_ms>=0&&node.max_cpu_ms>=0&&node.count>0);
        const aggregate=profile(run('--profile-json',script));assert.equal(aggregate.ast_top,null);
    }
    const malformed=path.join(dir,'bad.haj');fs.writeFileSync(malformed,'var x=\n');
    const bad=run('--profile-json',malformed);assert.notEqual(bad.status,0);
    assert.equal(profile(bad).execute_ms,0);
    const absent=run('--profile-json',path.join(dir,'absent'));assert.notEqual(absent.status,0);
    profile(absent);
    console.log('Profile JSON: wall sleep, CPU/RSS, GC lifecycle, AST, bytecode, read/parse failure passed');
}finally{fs.rmSync(dir,{recursive:true,force:true});}
