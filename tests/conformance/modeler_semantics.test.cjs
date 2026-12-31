'use strict';
const assert=require('node:assert/strict'),fs=require('node:fs'),path=require('node:path'),os=require('node:os');
const {spawnSync}=require('node:child_process');
const dir=fs.mkdtempSync(path.join(os.tmpdir(),'hajimu-js-contract-'));
const binary=process.env.HAJIMU_BIN||path.resolve(__dirname,'../../nihongo');
const sample='🌍e\u0301';
const src=`
function twice(x):
    return x*2
end
function gt2(x):
    return x>2
end
function plus(x,y):
    return x+y
end
print(json_encode(sort([10,2,1,2])))
print(json_encode(unique([1,"1",1,true,0,false,-0.0,null,null])))
print(json_encode(1=="1"))
print(json_encode(true==1))
print(json_encode(has({"a":null},"a")))
print(json_encode(has({"a":null},"b")))
print(json_encode({"a":null}["b"]))
print(json_encode(len("${sample}")))
print(json_encode("${sample}"[0]))
print(json_encode(regex_match("abc123","[0-9]+")))
print(json_encode(map([1,2,3],twice)))
print(json_encode(filter([1,2,3],gt2)))
print(json_encode(reduce([1,2,3],plus,0)))
print(json_encode(is_null(to_number("not numeric"))))
print(json_encode({"a":1,"b":2}=={"b":2,"a":1}))
print(json_encode(unique([{"a":1},{"a":1}])))
`;
const m=new Map([['a',null]]);
const equal=[
 [10,2,1,2].sort((a,b)=>a-b),
 [...new Set([1,'1',1,true,0,false,-0,null,null])],
 1==='1',true===1,m.has('a'),m.has('b'),m.get('b')??null,
 [...sample].length,[...sample][0],/[0-9]+/.test('abc123'),
 [1,2,3].map(x=>x*2),[1,2,3].filter(x=>x>2),[1,2,3].reduce((x,y)=>x+y,0)
];
// 互換でない動作は「等価」として扱わない。移行側で意図的に変換するための回帰契約。
const hajimuDifferences=[true,false,[{a:1}]];
try{
 const f=path.join(dir,'semantic.haj'),b=path.join(dir,'semantic.hjp');fs.writeFileSync(f,src);
 let r=spawnSync(binary,['build',f,b],{encoding:'utf8',timeout:5000});assert.equal(r.status,0,r.stderr);
 for(const file of [f,b]){
  r=spawnSync(binary,[file],{encoding:'utf8',timeout:5000});assert.equal(r.status,0,r.stderr);
  const values=r.stdout.trim().split('\n').map(JSON.parse);
  assert.deepEqual(values.slice(0,equal.length),equal);
  assert.deepEqual(values.slice(equal.length),hajimuDifferences);
 }
 console.log('JS migration: 13 matched scalar/collection/Unicode/HOF contracts + 3 explicit differences, CLI/bytecode passed');
}finally{fs.rmSync(dir,{recursive:true,force:true});}
