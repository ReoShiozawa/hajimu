'use strict';
// Neutral, deterministic model document exchange. No project files or user data.
const assert=require('node:assert/strict'),fs=require('node:fs'),os=require('node:os'),path=require('node:path');
const {spawnSync}=require('node:child_process');
const {pathToFileURL}=require('node:url');
const d=fs.mkdtempSync(path.join(os.tmpdir(),'hajimu-typed-contract-'));
const bin=process.env.HAJIMU_BIN||path.resolve(__dirname,'../nihongo');
const q=JSON.stringify;
const document={schema:1,units:'mm',document_id:'fixture-α',name:'試験部品🌍',selection:null,
  vertices:[[0,0,0],[10,0,0],[10,20,0],[0,20,0]],indices:[0,1,2,0,2,3],
  bodies:[{id:'body-1',material:'鋼',transform:[1,0,0,0,1,0,0,0,1,12.5,-20,0],visible:true}],
  dimensions:[{id:'length-1',kind:'distance',value:10,unit:'mm',color:'青'}],
  optional:{comment:null,encoding:'UTF-8',unknown_future_field:{flag:true}}};
const encoded=JSON.stringify(document);
const source=[
  'var table=json_decode('+q(encoded)+')',
  'var vertex_rows=table["vertices"]',
  'var first=vertex_rows[0]',
  'first[1]=100',
  'print(json_encode(vertex_rows))',
  'print(json_encode(table["selection"]))',
  'print(json_encode(table["bodies"][0]["transform"]))',
  'print(json_encode(table["indices"]))'
].join('\n')+'\n';
const expected=[document.vertices,null,document.bodies[0].transform,document.indices];
const rows=[
 [`json_decode_strict(${q(encoded)})`, {ok:true,value:document,error:null,offset:null}],
 ['json_decode_strict("null")',{ok:true,value:null,error:null,offset:null}],
 ['json_decode_strict("0 1")',{ok:false,value:null,error:'syntax',offset:2}],
 [`JSON厳密解析(${q(encoded)})["value"]["name"]`,document.name],
 [`json_decode_strict(${q('{"transform":[],"transform":[1]}')})["error"]`,'duplicate_key'],
 [`json_decode_strict(${q('{"a":1,"\\u0061":2}')})["error"]`,'duplicate_key'],
 [`json_decode_strict(${q('{"a":"\\ud800"}')})["error"]`,'surrogate'],
 [`json_decode_strict(${q(encoded)},${Buffer.byteLength(encoded)-1})["error"]`,'byte_limit'],
 [`json_decode_strict(${q(encoded)},${Buffer.byteLength(encoded)})["ok"]`,true],
 [`json_decode_strict(${q(encoded)},8192,10000,1)["error"]`,'depth_limit'],
 ['astype_checked(vector([0,1,2,0,2,3]),"i32")',document.indices],
 ['型安全変換(vector([12.5,-20,0]),"f32")',[12.5,-20,0]],
 ['astype_checked(vector([12.1]),"f32",true)',[Math.fround(12.1)]],
 ['shape(tensor([[1,2,3],[4,5,6]]))',[2,3]],
 ['tensor_sum(tensor([[1,2,3],[4,5,6]]))',21],
];
const extra=rows.map(([x])=>`print(json_encode(${x}))`).join('\n')+'\n';
function cli(binary,...args){
  const r=spawnSync(binary,args,{encoding:'utf8',timeout:30000,maxBuffer:2**20});
  assert.equal(r.status,0,r.error||r.stderr);return r.stdout.trim().split('\n');
}
function verify(lines,wanted){assert.deepEqual(lines.map(JSON.parse),wanted);}
async function main(){
  const file=path.join(d,'model.jp'),bc=path.join(d,'model.hjp');
  fs.writeFileSync(file,source+extra);
  const all=expected.concat(rows.map(x=>x[1]));
  verify(cli(bin,file),all);cli(bin,'build',file,bc);verify(cli(bin,bc),all);
  // Cross-version legacy subset can be run on the 1.5.2 runtime, never send the new strict APIs to it.
  fs.writeFileSync(file,source);
  if(process.env.HAJIMU_LEGACY_BIN){
    verify(cli(process.env.HAJIMU_LEGACY_BIN,file),expected);
    const oldBc=path.join(d,'legacy.hjp');
    cli(process.env.HAJIMU_LEGACY_BIN,'build',file,oldBc);
    verify(cli(process.env.HAJIMU_LEGACY_BIN,oldBc),expected);
    verify(cli(bin,oldBc),expected);
    console.log('Legacy document subset: 1.5.2 source/bytecode and 1.7 old bytecode passed');
  }
  if(process.env.HAJIMU_WASM_JS){
    const js=path.resolve(process.env.HAJIMU_WASM_JS),out=[],err=[];
    const {default:create}=await import(pathToFileURL(js).href);
    const runtime=await create({wasmBinary:fs.readFileSync(js.replace(/\.(m?js)$/,'.wasm')),print:s=>out.push(s),printErr:s=>err.push(s)});
    assert.equal(runtime.ccall('hajimu_run_source','number',['string'],[source+extra]),0,err.join('\n'));
    verify(out,all);
    console.log('WASM ESM document contract:',all.length,'cases');
  }
  console.log('Native/source and bytecode document contract:',all.length,'cases');
}
main().catch(e=>{console.error(e);process.exitCode=1}).finally(()=>fs.rmSync(d,{recursive:true,force:true}));
