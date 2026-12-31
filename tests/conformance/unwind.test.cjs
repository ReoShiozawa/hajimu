'use strict';
const fs=require('node:fs'), os=require('node:os'), path=require('node:path');
const assert=require('node:assert/strict');
const {spawnSync}=require('node:child_process');
const root=path.resolve(__dirname,'../..');
const binary=process.env.HAJIMU_BIN || path.join(root,'nihongo');
const dir=fs.mkdtempSync(path.join(os.tmpdir(),'hajimu-unwind-'));
const common=`
function fail():
    throw "singular"
end
function middle():
    return fail()
end
function untouched():
    print("must-not-run")
    return 1
end
`;
const wrap=(body)=>common+`try:
${body.split('\n').map(s=>'    '+s).join('\n')}
catch e:
    print(e)
end
print("done")
`;
const cases=[
  wrap('while true:\n    fail()\nend'),
  wrap('while fail():\n    untouched()\nend'),
  wrap('for i from fail() to untouched():\n    untouched()\nend'),
  wrap('for i from 1 to 1000000000000000:\n    fail()\nend'),
  wrap('var items = [1,2,3]\n各 x を items の中:\n    fail()\nend'),
  wrap('print(fail(), untouched())'),
  wrap('print(fail() + untouched())'),
  wrap('print(-fail())'),
  wrap('var x = [fail(),untouched()]'),
  wrap('var x = {"bad":fail(),"later":untouched()}'),
  wrap('print([1][fail()])'),
  wrap('if fail():\n    untouched()\nelse:\n    untouched()\nend'),
  wrap('middle()'),
  wrap('throw fail()'),
  wrap('print(fail() ?? untouched())')
];
const success=[
  ...cases.map(source=>[source,'singular\ndone']),
  [common+`try:
    try:
        fail()
    finally:
        print("cleanup")
    end
catch e:
    print(e)
end
print("done")
`,'cleanup\nsingular\ndone'],
  [common+`try:
    try:
        fail()
    finally:
        throw "override"
    end
catch e:
    print(e)
end
`,'override'],
  [common+`function returning():
    try:
        return 3
    finally:
        print("cleanup")
    end
end
print(returning())
`,'cleanup\n3'],
  [common+`function returning():
    try:
        return 3
    finally:
        throw "override"
    end
end
try:
    returning()
catch e:
    print(e)
end
`,'override'],
  [`var i=0
while true:
    try:
        break
    finally:
        i=i+1
    end
end
print(i)
`,'1'],
  [`var i=0
for j from 1 to 3:
    try:
        continue
    finally:
        i=i+1
    end
end
print(i)
`,'3'],
  [common+`var x=7
try:
    x=fail()
catch e:
    print(x)
end
`,'7'],
];
function launch(source,compiled=false){
    const file=path.join(dir,'case.haj'), bytecode=path.join(dir,'case.hjp');
    fs.writeFileSync(file,source);
    if(compiled){
        const b=spawnSync(binary,['build',file,bytecode],{encoding:'utf8',timeout:5000});
        assert.equal(b.status,0,b.stderr);
    }
    const r=spawnSync(binary,[compiled?bytecode:file],{encoding:'utf8',timeout:4000});
    assert.ifError(r.error);return r;
}
try{
    for(const [source,expected] of success){
        for(const compiled of [false,true]){
            const r=launch(source,compiled);
            assert.equal(r.status,0,source+'\n'+r.stderr);assert.equal(r.stdout.trim(),expected,source);
        }
    }
    // 数値の表示精度とJSONの往復精度を混同しない。JSONはbinary64を保持する。
    const precise=[1.1265867011199975,2.4248321625980975,-0,9007199254740991,2.2250738585072014e-308,1.7976931348623157e308];
    const serialized='print(json_encode(json_decode("[1.1265867011199975,2.4248321625980975,-0,9007199254740991,2.2250738585072014e-308,1.7976931348623157e308]")))';
    for(const compiled of [false,true]){
        const r=launch(serialized,compiled);
        assert.equal(r.status,0,r.stderr);assert.deepEqual(JSON.parse(r.stdout),precise);
    }
    const bad=launch(common+'fail()\nuntouched()\n');
    assert.notEqual(bad.status,0);assert.match(bad.stderr,/singular/);assert.equal(bad.stdout,'');
    console.log(`Exception unwind: ${success.length*2+1} native cases passed; binary64 JSON round-trip passed`);
}finally{fs.rmSync(dir,{recursive:true,force:true});}
