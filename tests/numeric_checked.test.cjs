'use strict';
const assert = require('node:assert/strict');
const fs = require('node:fs');
const os = require('node:os');
const path = require('node:path');
const {spawnSync} = require('node:child_process');
const {pathToFileURL} = require('node:url');
const root = path.resolve(__dirname, '..');
const binary = process.env.HAJIMU_BIN || path.join(root, 'nihongo');
const dir = fs.mkdtempSync(path.join(os.tmpdir(), 'hajimu-checked-numeric-'));

const good = [
  ['astype_checked(vector([1.5,-2.25,0]),"f32")', [1.5,-2.25,0]],
  ['astype_checked(vector([1.1]),"f32",true)', [Math.fround(1.1)]],
  ['astype_checked(vector([1.401298464324817e-45]),"f32")', [Math.fround(1e-45)]],
  ['astype_checked(vector([3.4028234663852886e38]),"f32")', [Math.fround(3.4028234663852886e38)]],
  ['astype_checked(vector([-0.0]),"f32")', [-0]],
  ['型安全変換(vector([-2147483648,2147483647]),"i32")', [-2147483648,2147483647]],
  ['astype_checked(vector([-9007199254740991,9007199254740991]),"i64")', [-9007199254740991,9007199254740991]],
  ['astype_checked(vector([1,0,1]),"bool")', [1,0,1]],
  ['astype_checked(vector([]),"f32")', []],
  ['astype_checked(matrix([[1,2],[3,4]]),"i32")', [[1,2],[3,4]]],
  ['astype_checked(transpose(matrix([[1,2,3],[4,5,6]])),"f32")', [[1,4],[2,5],[3,6]]],
  ['dtype(astype_checked(vector([1]),"i32"))', 'i32'],
  ['dtype(astype_checked(matrix([[1]]),"f32"))', 'f32'],
  ['nbytes(astype_checked(vector([1,0,1]),"bool"))', 3],
  ['nbytes(astype_checked(matrix([[1,2],[3,4]]),"f32"))',16],
  // 従来APIの切捨て・飽和の互換性
  ['astype(vector([1.9,1e20,-1e20]),"i32")', [1,2147483647,-2147483648]],
  ['astype(vector([1e30,-1e30,1.9]),"i64")', [2**63,-(2**63),1]],
  ['astype(vector([1e40,-1e40]),"f32")', [null,null]]
];

const bad = [
  ['astype_checked(vector([1,0.1]),"f32")','要素[1]', 'inexact'],
  ['astype_checked(vector([1e40]),"f32",true)','要素[0]','range'],
  ['astype_checked(vector([1e-100]),"f32",true)','要素[0]','underflow'],
  ['astype_checked(vector([1,1.5]),"i32")','要素[1]','fractional'],
  ['astype_checked(vector([2147483648]),"i32")','要素[0]','range'],
  ['astype_checked(vector([-2147483649]),"i32")','要素[0]','range'],
  ['astype_checked(vector([9007199254740992]),"i64")','要素[0]','range'],
  ['astype_checked(vector([-9007199254740992]),"i64")','要素[0]','range'],
  ['astype_checked(vector([-0.0]),"i32")','要素[0]','negative_zero'],
  ['astype_checked(vector([2]),"bool")','要素[0]','range'],
  ['astype_checked(vector([0.5]),"bool")','要素[0]','fractional'],
  ['astype_checked(vector([1]),"i64",true)','astype_checked','argument'],
  ['astype_checked(vector([1]),"f32",1)','astype_checked','argument'],
  ['astype_checked([1],"f32")','astype_checked','argument'],
  ['astype_checked(vector([1]),"not_dtype")','astype_checked','argument'],
  ['astype_checked(matrix([[1,2],[3,4.1]]),"i32")','要素[1,1]','fractional'],
  ['astype_checked(astype(vector([1e40]),"f32"),"f64")','要素[0]','non_finite'],
  ['astype_checked(astype(vector([1e30]),"i64"),"f64")','要素[0]','unsafe_integer']
];

function native(source) {
    const file = path.join(dir,'program.haj');
    fs.writeFileSync(file, source);
    return spawnSync(binary,[file],{encoding:'utf8',timeout:20000});
}
function program(rows) {
    return rows.map(([expr])=>`print(json_encode(${expr}))`).join('\n')+'\n';
}
function verify(out, rows) {
    const lines = out.trim().split('\n').map(JSON.parse);
    assert.equal(lines.length,rows.length);
    rows.forEach(([expr,expected],i)=>assert.deepEqual(lines[i],expected,expr));
}
function rejected(run, expr, index, code) {
    assert.notEqual(run.status,0,expr);
    assert.ok(run.stderr.includes(code),run.stderr);
    assert.ok(run.stderr.includes(index),run.stderr);
}

// C ABIの借用ポインタで、言語のscalar経由でない正確なi64を用意する。
// raw格納の範囲を実際に観測し、旧astypeの飽和と新astype_checkedの拒否を別々に検査。
function nativeBufferFixture() {
    const fixture = path.join(dir,'fixture.c');
    fs.writeFileSync(fixture,`
#include "hajimu_plugin.h"
#include <stdint.h>
#include <math.h>
static Value large_i64(int argc,Value *argv) {
    (void)argc; (void)argv;
    Value v=hajimu_numeric_from_f64_copy(NULL,1);
    v.numeric_array.dtype=NUMERIC_DTYPE_I64;
    ((int64_t*)v.numeric_array.data)[0]=INT64_C(9007199254740993);
    return v;
}
static Value signed_limits(int argc,Value *argv) {
    (void)argc;
    Value *v=&argv[0];
    if (v->type!=VALUE_NUMERIC_ARRAY || v->numeric_array.length!=3 ||
        v->numeric_array.dtype!=NUMERIC_DTYPE_I64) return hajimu_bool(false);
    int64_t *p=(int64_t*)v->numeric_array.data;
    return hajimu_bool(p[0]==INT64_MAX && p[1]==INT64_MIN && p[2]==INT64_C(9223372036854774784));
}
static Value finite_test(int argc,Value *argv) {
    (void)argc; (void)argv;
    double d[]={NAN,INFINITY};
    return hajimu_numeric_from_f64_copy(d,2);
}
static Value stored_zero(int argc,Value *argv){
    (void)argc;
    return hajimu_bool(argv[0].type==VALUE_NUMERIC_ARRAY &&
        argv[0].numeric_array.dtype==NUMERIC_DTYPE_F32 &&
        signbit(((float*)argv[0].numeric_array.data)[0]));
}
static HajimuPluginFunc funcs[]={
    {"large_i64",large_i64,0,0},{"signed_limits",signed_limits,1,1},
    {"finite_test",finite_test,0,0},{"stored_zero",stored_zero,1,1}};
HAJIMU_PLUGIN_ABI_EXPORT()
HAJIMU_PLUGIN_EXPORT HajimuPluginInfo *hajimu_plugin_init(void){
    static HajimuPluginInfo info={"fixture","1.0.0","test","test",funcs,4};
    return &info;
}`);
    const plugin=path.join(dir,'fixture.hjp');
    const build=spawnSync('cc',['-shared','-fPIC','-I'+path.join(root,'include'),fixture,'-o',plugin],{encoding:'utf8'});
    assert.equal(build.status,0,build.stderr);
    const pre=`import ${JSON.stringify(plugin)} as fixture\n`;
    const saturated=native(pre+'print(json_encode(fixture.signed_limits(astype(vector([1e30,-1e30,9223372036854774784]),"i64"))))\n'+
       'print(json_encode(fixture.stored_zero(astype_checked(vector([-0.0]),"f32"))))\n');
    assert.equal(saturated.status,0,saturated.stderr);
    assert.deepEqual(saturated.stdout.trim().split('\n'),['true','true']);
    for(const [expr,code] of [
        ['astype_checked(fixture.large_i64(),"f64")','unsafe_integer'],
        ['astype_checked(fixture.finite_test(),"f64")','non_finite']
    ]) rejected(native(pre+expr+'\n'),expr,'要素[0]',code);
    console.log('Native plugin fixture: exact raw i64 limits, signed zero, unsafe i64, non-finite');
}

async function main() {
    const success=native(program(good));
    assert.equal(success.status,0,success.stderr);
    verify(success.stdout,good);
    for(const [expr,index,code] of bad) rejected(native(expr+'\n'),expr,index,code);
    // バイトコードから起動しても同じ組込み関数と結果が得られる。
    const file=path.join(dir,'good.haj'),compiled=path.join(dir,'good.hjp');
    fs.writeFileSync(file,program(good));
    const build=spawnSync(binary,['build',file,compiled],{encoding:'utf8'});
    assert.equal(build.status,0,build.stderr);
    const run=spawnSync(binary,[compiled],{encoding:'utf8'});
    assert.equal(run.status,0,run.stderr);verify(run.stdout,good);
    console.log(`Checked numeric: ${good.length} source + ${good.length} bytecode + ${bad.length} rejection cases passed`);
    nativeBufferFixture();
    if (process.env.HAJIMU_WASM_JS) {
        const js=path.resolve(process.env.HAJIMU_WASM_JS);
        const {default:create}=await import(pathToFileURL(js).href);
        const out=[],errors=[];
        const runtime=await create({wasmBinary:fs.readFileSync(js.replace(/\.js$/,'.wasm')),
            print:s=>out.push(s),printErr:s=>errors.push(s)});
        const exec = source => runtime.ccall('hajimu_run_source','number',['string'],[source]);
        assert.equal(exec(program(good)),0,errors.join('\n'));verify(out.join('\n'),good);
        for(const [expr,index,code] of bad) {
            errors.length=0;
            assert.notEqual(exec(expr+'\n'),0,expr);
            assert.ok(errors.join('\n').includes(index),errors.join('\n'));
            assert.ok(errors.join('\n').includes(code),errors.join('\n'));
        }
        console.log(`Checked numeric: ${good.length+bad.length} WASM cases passed`);
    }
}
main().catch(e=>{console.error(e);process.exitCode=1;}).finally(()=>fs.rmSync(dir,{recursive:true,force:true}));
