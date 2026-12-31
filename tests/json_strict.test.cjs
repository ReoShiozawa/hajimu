'use strict';
const assert = require('node:assert/strict');
const fs = require('node:fs');
const os = require('node:os');
const path = require('node:path');
const { spawnSync } = require('node:child_process');
const { pathToFileURL } = require('node:url');

const root = path.resolve(__dirname, '..');
const binary = process.env.HAJIMU_BIN || path.join(root, 'nihongo');
const dir = fs.mkdtempSync(path.join(os.tmpdir(), 'hajimu-json-strict-'));
const raw = String.raw;
const quote = JSON.stringify;
const yes = value => ({ok: true, value, error: null, offset: null});
const no = (error, offset) => ({ok: false, value: null, error, offset});
const scalar = (source, expected, options = '', fn = 'json_decode_strict') =>
    [`${fn}(${quote(source)}${options})`, expected];

const cases = [
    scalar('null', yes(null)),
    scalar('{"点":[12.5,-2e1],"色":"青"}', yes({点: [12.5, -20], 色: '青'}), '', 'JSON厳密解析'),
    scalar(raw`"\uD83C\uDF0D"`, yes('🌍')),
    scalar(raw`"\uDBFF\uDFFF"`, yes(String.fromCodePoint(0x10ffff))),
    scalar(raw`"\u0000a"`, yes('\0a')),
    scalar('{"a":null,"a":1}', no('duplicate_key', 10)),
    scalar(raw`{"a":1,"\u0061":2}`, no('duplicate_key', 7)),
    scalar(raw`{"🌍":0,"\ud83c\udf0d":1}`, no('duplicate_key', 10)),
    scalar('{"a":1,"b":{"a":2}}', yes({a:1, b:{a:2}})),
    scalar(raw`{"x\u0000y":1}`, no('nul_key', 1)),
    scalar(raw`"\ud800"`, no('surrogate', 1)),
    scalar(raw`"\udc00"`, no('surrogate', 1)),
    scalar(raw`"\ud800\u1234"`, no('surrogate', 1)),
    scalar(raw`"\ud800\uzzzz"`, no('surrogate', 1)),
    scalar('01', no('syntax', 1)), scalar('-01', no('syntax', 2)),
    scalar('1e309', no('number_range', 0)), scalar('1e', no('syntax', 2)),
    scalar('[true,]', no('syntax', 6)), scalar('false true', no('syntax', 6)),
    scalar('null', yes(null), ',4,1,0'), scalar('null', no('byte_limit', 3), ',3'),
    scalar('["町"]', yes(['町']), ',7,2,1'), scalar('["町"]', no('byte_limit', 6), ',6'),
    scalar('{"a":[0]}', yes({a:[0]}), ',100,3,2'),
    scalar('{"a":[0]}', no('value_limit', 6), ',100,2'),
    scalar('{"a":[0]}', no('depth_limit', 5), ',100,3,1'),
    scalar('[0]', no('depth_limit', 0), ',100,2,0'),
    scalar('null', no('value_limit', 0), ',100,0'),
    scalar('1', no('argument', 0), ',1.5'), scalar('1', no('argument', 0), ',-1'),
    scalar('1', no('argument', 0), ',8388609'), scalar('1', no('argument', 0), ',1,100001'),
    scalar('1', no('argument', 0), ',1,1,65'),
    ['json_decode_strict(5)', no('argument',0)],
    [`json_decode_strict(${quote('['.repeat(64)+'0'+']'.repeat(64))})["ok"]`, true],
    scalar('['.repeat(65)+'0'+']'.repeat(65), no('depth_limit', 64)),
    ['json_decode("{\\"a\\":1,\\"a\\":2}")', {a:2}],
    ['json_decode("01")', 1],
];

function source(rows) {
    return rows.map(([expr]) => `print(json_encode(${expr}))`).join('\n') + '\n';
}
function cli(...args) {
    const proc = spawnSync(binary, args, {encoding:'utf8', timeout:30000, maxBuffer:2**20});
    assert.equal(proc.status, 0, proc.error || proc.stderr);
    return proc.stdout.trim().split('\n');
}
function verify(rows, lines) {
    assert.equal(lines.length, rows.length);
    rows.forEach(([expr, expected], i) => assert.deepEqual(JSON.parse(lines[i]), expected, expr));
}
function fileCases() {
    const rows = [];
    function file(bytes, result, args='', name='read_json_strict') {
        const file = path.join(dir, 'input-'+rows.length);
        fs.writeFileSync(file, bytes);
        rows.push([`${name}(${quote(file)}${args})`, result]);
    }
    file('{"点":[1,2]}', yes({点:[1,2]}), '', 'JSON厳密読込');
    file(Buffer.from('0\0ignored'), no('syntax',1));
    file(Buffer.from([34,0xc0,0xaf,34]), no('utf8',1));  // 過長形式
    file(Buffer.from([34,0xe3,0x81]), no('utf8',1));     // 途中で終わった3バイト文字
    file(Buffer.from([34,0xe2,0x28,0xa1,34]), no('utf8',2));
    file(Buffer.from([34,0xed,0xa0,0x80,34]), no('utf8',1));
    file(Buffer.from([34,0xf4,0x90,0x80,0x80,34]), no('utf8',1));
    file('', no('syntax',0));
    file('0'.padStart(8192), yes(0), ',8192');
    file('0'.padStart(8193), no('byte_limit',8192), ',8192');
    // 上限判定に、ファイル全体の確保やC文字列の終端探索が必要ないことを確かめる。
    file('0'.padStart(1024*1024), no('byte_limit', 4), ',4');
    const bounded = path.join(dir, 'default-limits.json');
    fs.writeFileSync(bounded, '[' + Array(99_999).fill('0').join(',') + ']');
    rows.push([`read_json_strict(${quote(bounded)})["ok"]`, true]); // 配列自身を含めて10万値
    file('[' + Array(100_000).fill('0').join(',') + ']', no('value_limit',199999));
    file('0'.padStart(8 * 1024 * 1024), yes(0));
    file('0'.padStart(8 * 1024 * 1024 + 1), no('byte_limit',8 * 1024 * 1024));
    rows.push([`read_json_strict(${quote(path.join(dir,'not-a-file'))})`, no('io',0)]);
    return rows;
}

async function main() {
    const program = path.join(dir, 'strict.haj');
    const rows = [...cases, ...fileCases()];
    fs.writeFileSync(program, source(rows));
    verify(rows, cli(program));
    const compiled = path.join(dir, 'strict.hjp');
    cli('build', program, compiled);
    verify(rows, cli(compiled));
    console.log(`Strict JSON: ${rows.length} source + ${rows.length} bytecode cases passed`);
    if (process.env.HAJIMU_WASM_JS) {
        const js = path.resolve(process.env.HAJIMU_WASM_JS);
        const {default:create} = await import(pathToFileURL(js).href);
        const lines = [], errors = [];
        const runtime = await create({wasmBinary:fs.readFileSync(js.replace(/\.js$/,'.wasm')),
            print:s=>lines.push(s), printErr:s=>errors.push(s)});
        // 仮想ファイルシステム：ホスト側パスをWASMに渡すことはしない。
        const wasmCases = [...cases, ['JSON厳密読込("sample.json")',yes({x:2})]];
        const setup = 'write_file("sample.json","{\\"x\\":2}")\n';
        assert.equal(runtime.ccall('hajimu_run_source','number',['string'],[setup+source(wasmCases)]),0,errors.join('\n'));
        verify(wasmCases, lines);
        console.log(`Strict JSON: ${wasmCases.length} WASM cases passed`);
    }
}
main().catch(e=>{console.error(e);process.exitCode=1;}).finally(()=>fs.rmSync(dir,{recursive:true,force:true}));
