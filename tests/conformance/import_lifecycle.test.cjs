'use strict';
const assert=require('node:assert/strict'),fs=require('node:fs'),path=require('node:path'),os=require('node:os');
const {spawnSync}=require('node:child_process');
const root=path.resolve(__dirname,'../..'),dir=fs.mkdtempSync(path.join(os.tmpdir(),'hajimu-import-state-'));
const binary=process.env.HAJIMU_BIN||path.join(root,'nihongo');
const file=(name,text)=>{const full=path.join(dir,name);fs.writeFileSync(full,text);return full;};
function cli(...args){
    const r=spawnSync(binary,args,{cwd:dir,encoding:'utf8',timeout:5000});
    assert.ifError(r.error);return r;
}
function run(source){const main=file('main.haj',source);const r=cli(main);assert.equal(r.status,0,r.stderr);return r.stdout.trim().split('\n');}
function module(sourceName,outputName,txt){const src=file(sourceName,txt);const r=cli('build',src,path.join(dir,outputName));assert.equal(r.status,0,r.stderr);}
try{
    file('a.haj','import "b.haj" as B\n');
    file('b.haj','import "a.haj" as A\n');
    assert.deepEqual(run(`try:
    import "a.haj" as A
catch e:
    print(e["message"])
end
print("after")
`).map(s=>s.includes('循環インポート: a.haj → b.haj → a.haj')?'cycle':s),['cycle','after']);
    module('ac.haj','a.hjp','import "b.hjp" as B\n');
    module('bc.haj','b.hjp','import "a.hjp" as A\n');
    assert.deepEqual(run(`try:
    import "a.hjp" as A
catch e:
    print(e["message"])
end
print("after")
`).map(s=>s.includes('循環インポート: a.hjp → b.hjp → a.hjp')?'cycle':s),['cycle','after']);

    file('entrychild.haj','import "main.haj" as Root\n');
    assert.deepEqual(run(`try:
    import "entrychild.haj" as D
catch e:
    print(e["message"])
end
print("done")
`).map(s=>s.includes('循環インポート: main.haj → entrychild.haj → main.haj')?'cycle':s),['cycle','done']);

    file('good.haj','print("initialized")\nfunction answer():\n    return 42\nend\n');
    assert.deepEqual(run(`import "good.haj" as First
import "./good.haj" as Second
print(First.answer())
print(Second.answer())
import "good.haj" as First
print(First.answer())
`),['initialized','42','42','42']);

    // 失敗したパース・例外はキャッシュしない。同じ実行環境で修復後に再試行。
    file('retry.haj','var invalid=\n');
    assert.deepEqual(run(`try:
    import "retry.haj" as M
catch e:
    print("rejected")
end
write_file("retry.haj","var answer=7\\n")
import "retry.haj" as M
print(M["answer"])
`),['rejected','7']);
    file('retry.haj','throw "halt"\n');
    assert.deepEqual(run(`try:
    import "retry.haj" as M
catch e:
    print(e)
end
write_file("retry.haj","var answer=8\\n")
import "retry.haj" as M
print(M["answer"])
`),['halt','8']);

    // 直接importの成功印はスコープごとに保持し、別の関数のローカル宣言を消さない。
    file('local.haj','var item=9\n');
    assert.deepEqual(run(`function one():
    import "local.haj"
    return item
end
function two():
    import "local.haj"
    return item
end
print(one())
print(two())
`),['9','9']);
    module('cached.haj','cached.hjp','print("bytecode-init")\nvar item=15\n');
    assert.deepEqual(run('import "cached.hjp" as A\nimport "./cached.hjp" as B\nprint(A.item)\nprint(B.item)\n'),['bytecode-init','15','15']);
    console.log('Source/bytecode import: cycle diagnostics, retry, namespace reuse, direct scope and dedup passed');
}finally{fs.rmSync(dir,{recursive:true,force:true});}
