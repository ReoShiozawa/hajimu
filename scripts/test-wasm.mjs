import assert from 'node:assert/strict';
import fs from 'node:fs';
import createModule from '../build/wasm/hajimu_wasm.js';

const output = [];
const runtime = await createModule({
  wasmBinary: fs.readFileSync(new URL('../build/wasm/hajimu_wasm.wasm', import.meta.url)),
  print: line => output.push(line),
});
assert.equal(runtime.ccall('hajimu_version', 'string', [], []), process.argv[2]);
assert.equal(runtime.ccall('hajimu_run_source', 'number', ['string'], ['表示(6 * 7)']), 0);
assert.deepEqual(output, ['42']);
const example = 'print(json_encode(tensor_sum(tensor([[1,2],[3,4]]), 0)))';
assert.equal(runtime.ccall('hajimu_run_source', 'number', ['string'], [example]), 0);
assert.equal(output.at(-1), '[4,6]');
