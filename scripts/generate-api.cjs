'use strict';
// 実行バイナリと配布物の検査用データを一次情報とする。外部通信・プラグイン実行は不要。
const fs = require('node:fs');
const path = require('node:path');
const assert = require('node:assert/strict');
const {execFileSync} = require('node:child_process');
const root = path.resolve(__dirname,'..');
const registry = require('../registry/index.json').packages;
const inventory = require('./package-api.json');
const pairs = require('./package-arguments.json');
const rows = JSON.parse(execFileSync(process.env.HAJIMU_BIN || path.join(root,'nihongo'),['--builtin-api']));
const builtins = Object.create(null);
const packages = Object.create(null);
const typed = {
  read_json_strict:'path: string, maxBytes?: number, maxValues?: number, maxDepth?: number',
  json_encode_deterministic:'value: any, maxBytes?: number, maxValues?: number, maxDepth?: number',
  read_json_record_strict:'path: string, offset: number, maxBytes?: number, maxValues?: number, maxDepth?: number',
  json_decode_strict:'text: string, maxBytes?: number, maxValues?: number, maxDepth?: number',
  tensor:'data: array | vector | matrix | tensor, shape?: array', reshape:'data, shape: array',
  tensor_get:'data: tensor, indices: array', tensor_sum:'data: tensor, axis?: number',
  tensor_add:'left: tensor | number, right: tensor | number', tensor_mul:'left: tensor | number, right: tensor | number',
  tensor_transpose:'data: tensor, axes?: array',
  await_task_result:'task: number, timeoutSeconds?: number',
  matmul:'left: matrix | tensor, right: matrix | tensor', transpose:'data: matrix | tensor',
  shape:'data: array | vector | matrix | tensor', dtype:'data: vector | matrix | tensor',
  len:'value: string | array | vector | tensor', typeof:'value: any', to_string:'value: any',
  sqrt:'value: number', abs:'value: number', floor:'value: number', ceil:'value: number',
  test:'name: string, callback: function', expect_error:'callback: function',
  astype_checked:'data: vector | matrix, dtype: string, allowRounding?: boolean',
  sleep:'seconds: number', print:'...values: any'
};
const lines = [
  '# はじむ API 一覧 / API index','',
  '生成元: scripts/generate-api.cjs。引数欄の * は可変長、? は情報未収録です。',
  'Arguments: * = variadic, ? = not recorded. Names on the same row are aliases.','',
  '## 組み込み / Built-ins','',
  '| 名前 / Names | 引数の数 / Arity | 引数 / Parameters |','|---|---|---|'
];
const arity = (a,b) => a===b ? String(a) : a+'..'+(b===-1?'*':b);
const code = s => '\x60'+s.replaceAll('|','\\|')+'\x60';
const groups = new Map();
for (const [name,alias,min,max] of rows) {
  assert(!Object.hasOwn(builtins,name),name);
  if (!groups.has(alias)) groups.set(alias,[]);
  groups.get(alias).push(name);
  builtins[name]={min,max};
}
for (const names of groups.values()) {
  const args = typed[names.find(n=>Object.hasOwn(typed,n))];
  for (const name of names) {
    builtins[name].aliases=names.filter(n=>n!==name);
    if (args) builtins[name].args=args;
  }
  const {min,max}=builtins[names[0]];
  lines.push('| '+names.map(code).join(', ')+' | '+arity(min,max)+' | '+(args ? code(args) : '')+' |');
}
assert.deepEqual(Object.keys(inventory).sort(),Object.keys(registry).sort());
lines.push('','## 公式パッケージ / Official packages','');
for (const [id,entry] of Object.entries(registry)) {
  const names=inventory[id];
  assert.equal(new Set(names).size,names.length,id);
  const functions=Object.create(null);
  const remaining=new Set(names);
  packages[id]={version:entry.version,description:entry.description,names,functions};
  lines.push('### ['+id+' v'+entry.version+'](https://github.com/'+entry.source+'/tree/'+entry.commit+')','',
    entry.description+' ('+names.length+')','');
  if (Object.hasOwn(pairs,id)) {
    lines.push('| 日本語 | English | 引数 / Parameters |','|---|---|---|');
    for (const [jp,en,n,args,max=n] of [...pairs[id],['エラー','last_error',0,'']]) {
      assert.equal(args ? args.split(',').length : 0,max,id+'.'+en);
      assert(n<=max,id+'.'+en);
      assert(remaining.delete(jp) && remaining.delete(en),id+'.'+jp);
      functions[jp]={min:n,max,args,aliases:[en]};
      functions[en]={min:n,max,args,aliases:[jp]};
      lines.push('| '+code(jp)+' | '+code(en)+' | '+code('('+args+')')+' |');
    }
    assert.equal(remaining.size,0,id);
  } else {
    for (let i=0;i<names.length;i+=8) lines.push('- '+names.slice(i,i+8).map(code).join(', '));
  }
  lines.push('');
}
function emit(file,content) {
  const target=path.join(root,file);
  if (process.argv.includes('--check')) {
    if (fs.readFileSync(target,'utf8')!==content) throw Error(file+': make generate-api で再生成してください');
  } else fs.writeFileSync(target,content);
}
emit('tools/api.json',JSON.stringify({builtins,packages},null,2)+'\n');
emit('docs/API_INDEX.md',lines.join('\n'));
console.log(rows.length+' builtin names, '+Object.keys(packages).length+' packages, '+
  Object.values(inventory).flat().length+' exports');
