'use strict';
const assert = require('node:assert/strict');
const {spawnSync} = require('node:child_process');
const fs = require('node:fs');
const os = require('node:os');
const path = require('node:path');
const bin = process.env.HAJIMU_BIN || path.resolve(__dirname,'..','nihongo');
const cwd = fs.mkdtempSync(path.join(os.tmpdir(),'hajimu-cli-'));
const write = (name, text) => fs.writeFileSync(path.join(cwd,name),text);
const read = name => fs.readFileSync(path.join(cwd,name),'utf8');
function run(args, status = 0, input = '') {
  const r = spawnSync(bin,args,{cwd,input,encoding:'utf8',timeout:10000});
  assert.ifError(r.error);
  assert.equal(r.status,status,[args,r.signal,r.stdout,r.stderr].join('\n'));
  return r;
}
try {
  const source = '変数 値=1+2 # a\r\n表示(値,"a # b")\r\n';
  const name = '日本語 test.jp';
  write(name,source);
  run(['fmt','--check',name],1);
  assert.equal(read(name),source);
  run(['整形','--write',name]);
  assert.equal(read(name),'変数 値 = 1 + 2 # a\r\n表示(値, "a # b")\r\n');
  run(['fmt','--check',name]);
  const literal = '"""abc  def\n   日本語   \nghi"""';
  assert.equal(run(['fmt','-'],0,'let x='+literal).stdout,'let x = '+literal);
  write('broken.jp','let x =\n');
  run(['fmt','--write','broken.jp'],2);
  assert.equal(read('broken.jp'),'let x =\n');
  run(['lint','broken.jp'],1);
  assert.equal(run(['静的検査','-'],0,'print("no")\n').stdout,'');
  const issues = run(['lint','-'],1,'fn f(a,a):\n  return 1\n  print(2)\nend\nlet x={"a":1,"a":2}\n');
  for (const code of ['HJ101','HJ102','HJ103']) assert.ok(issues.stderr.includes(code), issues.stderr);
  fs.mkdirSync(path.join(cwd,'tests','sub'),{recursive:true});
  write('tests/skip.jp','expect(0,1)');
  write('tests/test_加算 1.jp','関数 加算():\n  期待(1+2,3)\n終わり\nテスト("加算",加算)\n');
  write('tests/sub/sub.test.haj','fn verify():\n  expect(3,3)\nend\ntest("once",verify)\nrun_tests()\n');
  assert.equal(run(['test','--list']).stdout.trim().split('\n').length,2);
  const ok = run(['テスト','tests','tests']);
  assert.match(ok.stdout,/2 成功/);
  assert.equal(ok.stdout.split('once').length,2);
  assert.match(ok.stdout,/加算/);
  write('tests/bad_test.jp','fn fail():\n  expect(1,2)\nend\ntest("bad",fail)\n');
  assert.match(run(['test','--fail-fast'],1).stdout,/1 実行/);
  assert.match(run(['test','--filter','bad'],1).stdout,/1 失敗/);
  run(['test','--filter','absent'],2);
  write('tests/bad_test.jp',read('tests/bad_test.jp')+'run_tests()\n');
  run(['test','tests/bad_test.jp'],1);
  write('tests/bad_test.jp','expect(1,2)\n');
  run(['test','tests/bad_test.jp'],1);
  write('tests/bad_test.jp','sleep(5)\n');
  assert.match(run(['test','--timeout','1','tests/bad_test.jp'],1).stderr,/タイムアウト/);
  console.log('developer CLI: OK');
} finally {
  fs.rmSync(cwd,{recursive:true,force:true});
}
