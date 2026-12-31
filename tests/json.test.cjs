'use strict';
const fs=require('node:fs'),path=require('node:path'),os=require('node:os'),assert=require('node:assert/strict');
const {spawnSync}=require('node:child_process');
const {pathToFileURL}=require('node:url');
async function main() {
    const root=path.resolve(__dirname,'..'),dir=fs.mkdtempSync(path.join(os.tmpdir(),'hajimu-json-'));
    const source=[
        `print(json_encode(json_decode(${JSON.stringify('{"name":"日本語","list":[1,true,null]}')})))`,
        `print(json_encode(json_decode(${JSON.stringify('[1,]')})))`,
        `print(json_encode(json_decode(${JSON.stringify('['.repeat(1024)+'0'+']'.repeat(1024))})))`,
        'var nested = 0',
        'for i from 0 to 79:',
        '    nested = [nested]',
        'end',
        'print(json_encode(nested))',
        ''
    ].join('\n');
    try {
        const filename=path.join(dir,'json.haj');fs.writeFileSync(filename,source);
        const result=spawnSync(path.join(root,'nihongo'),[filename],{encoding:'utf8',timeout:10000});
        assert.equal(result.status,0,result.stderr);
        const lines=result.stdout.trim().split('\n');
        assert.deepEqual(JSON.parse(lines[0]),{name:'日本語',list:[1,true,null]});
        assert.equal(lines[1],'null');
        assert.equal(lines[2],'null');
        assert.equal(lines[3],'null');
        if(process.env.HAJIMU_WASM_JS) {
            const js=path.resolve(process.env.HAJIMU_WASM_JS);
            const {default:create}=await import(pathToFileURL(js).href);
            const output=[],errors=[];
            const runtime=await create({wasmBinary:fs.readFileSync(js.replace(/\.js$/,'.wasm')),print:line=>output.push(line),printErr:line=>errors.push(line)});
            assert.equal(runtime.ccall('hajimu_run_source','number',['string'],[source]),0,errors.join('\n'));
            assert.deepEqual(output,lines);
            console.log('Native/WASM JSON parity and depth limits passed');
            assert.equal(runtime._hajimu_wasm_utf8_abi_version(),1);
            const executeBytes=bytes=>{
                const ptr=runtime._malloc(Math.max(1,bytes.length));
                assert(ptr);
                try {
                    // mallocによるmemory.grow後は必ず新しいビューを取得する。
                    runtime.HEAPU8.set(bytes,ptr);
                    return runtime._hajimu_run_source_utf8(ptr,bytes.length);
                } finally {runtime._free(ptr);}
            };
            const old=runtime.HEAPU8,oldLength=old.length;
            const big=runtime._malloc(oldLength+4096);
            assert(big);
            assert(runtime.HEAPU8.length>oldLength);
            assert.notEqual(runtime.HEAPU8.buffer,old.buffer);
            runtime._free(big);
            assert.equal(executeBytes(new TextEncoder().encode('表示("日本語🌍")')),0);
            assert.equal(output.at(-1),'日本語🌍');
            const before=output.length;
            for(const bytes of [
                Uint8Array.from([0x70,0,0x31]),
                Uint8Array.from([0xc0,0xaf]),
                Uint8Array.from([0xed,0xa0,0x80]),
                Uint8Array.from([0xf4,0x90,0x80,0x80]),
                Uint8Array.from([0xe3,0x81])
            ]) assert.equal(executeBytes(bytes),2);
            assert.equal(runtime._hajimu_run_source_utf8(runtime.HEAPU8.length-1,2),2);
            assert.equal(runtime._hajimu_run_source_utf8(0,0),2);
            assert.equal(output.length,before);
            assert.equal(executeBytes(new TextEncoder().encode('print(7)')),0);
            assert.equal(output.at(-1),'7');
            console.log('WASM UTF8 ABI: memory growth, explicit byte length, invalid input, recovery passed');

        } else {
            console.log('Native JSON parsing, encoding, and depth limits passed');
        }
    } finally {fs.rmSync(dir,{recursive:true,force:true});}
}
main().catch(error=>{console.error(error);process.exitCode=1;});
