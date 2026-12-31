'use strict';
const assert=require('node:assert/strict'), path=require('node:path'),fs=require('node:fs'),os=require('node:os');
const {spawnSync}=require('node:child_process');
const {pathToFileURL}=require('node:url');
const root=path.resolve(__dirname,'..'),binary=process.env.HAJIMU_BIN||path.join(root,'nihongo');
const dir=fs.mkdtempSync(path.join(os.tmpdir(),'hajimu-record-'));
const raw=String.raw, quote=JSON.stringify;
const yes=value=>({ok:true,value,error:null,offset:null});
function no(reason,offset){return {ok:false,value:null,error:reason,offset};}
const encode=[
    ['json_encode_deterministic({"z":1,"a":2,"青":{"b":3,"a":4}})',yes('{"a":2,"z":1,"青":{"a":4,"b":3}}')],
    ['json_encode_deterministic({"青":{"a":4,"b":3},"a":2,"z":1})',yes('{"a":2,"z":1,"青":{"a":4,"b":3}}')],
    ['JSON決定的生成([null,true,-0.0,1.1265867011199975])',yes('[null,true,-0,1.1265867011199975]')],
    ['json_encode_deterministic({"b":2,"a":1},13)',yes('{"a":1,"b":2}')],
    ['json_encode_deterministic({"b":2,"a":1},12)',no('byte_limit',12)],
    ['json_encode_deterministic({"b":2,"a":1},100,2)',no('value_limit',0)],
    ['json_encode_deterministic({"a":{}},100,2,1)',no('depth_limit',5)],
    ['json_encode_deterministic(1e308*1e308)',no('number_range',0)],
    ['json_encode_deterministic(vector([1,2]),100,2)',no('value_limit',2)],
    ['json_encode_deterministic(matrix([[1,2]]),100,4)',yes('[[1,2]]')],
    ['json_encode_deterministic(matrix([[1,2]]),100,4,1)',no('depth_limit',0)],
    ['json_encode_deterministic(tensor([[1,2],[3,4]]))',yes('[[1,2],[3,4]]')],
    ['json_encode_deterministic(tensor([[1,2],[3,4]]),100,5)',no('value_limit',8)],
    [`json_encode_deterministic(json_decode(${quote(raw`"\uD800"`)}))`,no('utf8',0)],
    ['json_encode_deterministic(print)',no('unsupported_type',0)],
    ['json_encode_deterministic(1,-1)',no('argument',0)],
];
function record(base,eof,next){return {...base,eof,next_offset:next};}
function recordRows(filename){
    const file=quote(filename);
    return [
        [`read_json_record_strict(${file},0)`,record(yes({町:2}),false,11)],
        [`JSON一行厳密読込(${file},11)`,record(yes(null),false,16)],
        [`read_json_record_strict(${file},16)`,record(yes([1,2]),false,21)],
        [`read_json_record_strict(${file},21)`,record(yes(null),true,21)],
        [`read_json_record_strict(${file},1)`,record(no('record_boundary',0),false,null)],
        [`read_json_record_strict(${file},0,10)`,record(no('byte_limit',10),false,null)],
        [`read_json_record_strict(${file},0,11,1)`,record(no('value_limit',7),false,null)],
        [`read_json_record_strict(${file},0,11,2,0)`,record(no('depth_limit',0),false,null)],
    ];
}
const source=rows=>rows.map(([e])=>`print(json_encode(${e}))`).join('\n')+'\n';
function verify(rows,lines){
    assert.equal(lines.length,rows.length);
    rows.forEach(([e,expected],i)=>assert.deepEqual(JSON.parse(lines[i]),expected,e));
}
function run(args){
    const r=spawnSync(binary,args,{encoding:'utf8',timeout:20000});
    assert.equal(r.status,0,r.stderr);return r.stdout.trim().split('\n');
}
async function main(){
    const file=path.join(dir,'records.jsonl');
    const text='{"町":2}\r\nnull\n[1,2]';
    fs.writeFileSync(file,text);
    assert.equal(Buffer.byteLength(text),21);
    const rows=[...encode,...recordRows(file)];
    const badFile=path.join(dir,'bad.jsonl');
    fs.writeFileSync(badFile,'{"x":1,"x":2}\n\n');
    rows.push([`read_json_record_strict(${quote(badFile)},0)`,record(no('duplicate_key',7),false,null)]);
    rows.push([`read_json_record_strict(${quote(badFile)},14)`,record(no('syntax',0),false,null)]);
    const invalid=path.join(dir,'invalid.jsonl');
    fs.writeFileSync(invalid,Buffer.from([34,0xc0,0xaf,34,10]));
    rows.push([`read_json_record_strict(${quote(invalid)},0)`,record(no('utf8',1),false,null)]);
    const script=path.join(dir,'main.haj'),compiled=path.join(dir,'main.hjp');
    fs.writeFileSync(script,source(rows));verify(rows,run([script]));run(['build',script,compiled]);verify(rows,run([compiled]));
    console.log(`Deterministic/JSONL: ${rows.length} source + bytecode cases passed`);
    if(process.env.HAJIMU_WASM_JS){
        const js=path.resolve(process.env.HAJIMU_WASM_JS),{default:create}=await import(pathToFileURL(js).href);
        const lines=[],errors=[];
        const runtime=await create({wasmBinary:fs.readFileSync(js.replace(/\.js$/,'.wasm')),print:s=>lines.push(s),printErr:s=>errors.push(s)});
        const wasmRows=[...encode,...recordRows('records.jsonl')];
        const setup=`write_file("records.jsonl",${quote(text)})\n`;
        assert.equal(runtime.ccall('hajimu_run_source','number',['string'],[setup+source(wasmRows)]),0,errors.join('\n'));
        verify(wasmRows,lines);console.log(`Deterministic/JSONL: ${wasmRows.length} WASM cases passed`);
    }
}
main().catch(e=>{console.error(e);process.exitCode=1;}).finally(()=>fs.rmSync(dir,{recursive:true,force:true}));
