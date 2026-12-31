// 署名とハッシュを検査した後、GUIやネットワークを起動せずに戻り値を反復利用する。
const fs = require('node:fs');
const os = require('node:os');
const path = require('node:path');
const {spawnSync} = require('node:child_process');
const crypto = require('node:crypto');
const root = path.resolve(__dirname, '..');
const registry = require('../registry/index.json').packages;
const platform = {darwin:'macos-arm64',win32:'windows-x64',linux:'linux-x64'}[process.platform];
const exe = path.resolve(process.argv[2] || 'nihongo');
const inventoryPath=path.join(__dirname,'package-api.json');
const record=process.argv[3]==='--record';
const expected=JSON.parse(fs.readFileSync(inventoryPath,'utf8'));
// 新規13本では両言語の全エントリーを呼ぶ。外部機器への接続には進まない。
function probes(name){
  const pairs=require('./package-arguments.json')[name];
  if(!pairs) return [];
  const names=['エラー','last_error'];
  const lines=['var failed_checks = 0'];
  for(const [jp,en,arity] of pairs){
    for(const key of [jp,en]){
      names.push(key);
      const call='P["'+key+'"]('+Array(arity).fill('null').join(',')+')';
      if(name==='hajimu_test' && en==='monotonic_ms'){
        lines.push('if not is_number('+call+') or P["last_error"]() != "":','    failed_checks += 1','end');
      } else if(name==='hajimu_python' && en==='hold'){
        // 無はPythonのNoneとして保持できる。取得も無なのでエラーの有無を検査する。
        const handle=key===jp?'held_ja':'held_en';
        lines.push('var '+handle+' = '+call,
          'if is_null('+handle+') or P["last_error"]() != "":','    failed_checks += 1','end',
          'if is_null(P["value"]('+handle+')) == false or P["last_error"]() != "":','    failed_checks += 1','end',
          'if P["release"]('+handle+') != true:','    failed_checks += 1','end');
      } else if(!arity) lines.push(call);
      else lines.push('if is_null('+call+') == false:','    failed_checks += 1','end',
        'if P["last_error"]() == "":','    failed_checks += 1','end');
    }
  }
  lines.push('P["エラー"]()', 'P["last_error"]()', 'print("failures:" + 文字列化(failed_checks))');
  if(!record && JSON.stringify(names.sort())!==JSON.stringify(expected[name]))
    throw Error(name+': missing argument tests');
  return lines;
}
const calls = {
  jp_cel:'最後のエラー', engine_2d:'物理終了', engine_3d:'FPS取得',
  engine_audio:'主音量取得', engine_core:'エンジンバージョン',
  engine_physics:'接触数取得', engine_render:'デルタ時間',
  engine_rpg:'バトルメッセージ', engine_ui:'UIカーソルX',
  hajimu_gui:'API対応一覧', hajimu_web:'ミドルウェア一覧',
  hajimu_discord:'サーバー一覧', hajimu_test:'report',
  hajimu_plot:'last_error', hajimu_python:'version',
  hajimu_postgres:'last_error', hajimu_zip:'last_error',
};
// 追加16本では、ライブラリの読み込みだけでなく実際の戻り値を反復利用する。
const nativeChecks = {
  hajimu_http:'P["url_encode"]("a b")',
  hajimu_crypto:'P["sha256"]("abc")',
  hajimu_datetime:'P["parse_iso"]("1970-01-01T09:00:00+09:00")',
  hajimu_log:'P["enabled"](logger,"info")',
  hajimu_config:'P["parse"]("yaml","a: 1")',
  hajimu_auth:'P["state_matches"]("abcdef","abcdef")',
  hajimu_html:'P["first"](doc,"main")',
  hajimu_onnx:'P["runtime_version"]()',
  hajimu_science:'P["cubic_spline"]([0,1,2],[0,1,0],0.5)',
  hajimu_japanese:'P["romaji"]("がっこう")',
  hajimu_stats:'P["mean"]([1,2,3])',
  hajimu_linalg:'P["inverse"]([[2,0],[0,3]])',
  hajimu_nn:'P["take"]([[1],[2]],[1,0])',
  hajimu_chemistry:'P["molar_mass"]("H2O")',
  hajimu_features:'P["feature_names"](prep)',
  hajimu_signal:'P["fft"]([0,1,0,-1])',
};
const expressions = {
  hajimu_jobs:'P["last_error"]()',
  hajimu_exchange:'P["last_error"]()',
  hajimu_system:'P["monotonic_ms"]()',
  hajimu_mcp:'P["last_error"]()',
  hajimu_webview:'P["last_error"]()',
  mesh:'json_decode(P["edit_mesh"](json_encode({})))["ok"]',
  ...nativeChecks,
  hajimu_ml:'P["linear_fit"]([1,2,3],[3,5,7])',
  hajimu_pdf:'P["write"]("out.pdf",["Test"])',
  hajimu_serial:'P["open"]("invalid",9600)',
  hajimu_browser:'P["title"](-1)',
  hajimu_camera:'P["capture"](255,"invalid.txt")',
  hajimu_sqlite:'P["query"](db, "SELECT 1, 2, 3, 4, 5, 6", [])',
  hajimu_dataframe:'P["column"]([["A"],["B"],["C"],["D"],["E"]],0)',
  hajimu_image:'P["pixel"](pic, 0, 0)',
};
const setup = {
  hajimu_log:'var logger = P["open"]("app.jsonl","info")',
  hajimu_html:'var doc = P["parse"]("<main>Test</main>")',
  hajimu_features:'var prep = P["fit"]([["age","city"],[20,"A"],[40,"B"]],["age"],["city"])',
  hajimu_python:`
if is_null(P["call"]("math","sqrt",[-1])) == false or P["last_error"]() == "":
    throw "Python error was not propagated"
end
if P["呼出"]("math","sqrt",[81]) != 9:
    throw "Python runtime did not recover"
end
let ordered = P["call_kw"]("builtins","sorted",[[1,3,2]],[["reverse",true]])
if json_encode(ordered) != "[3,2,1]":
    throw "Unexpected Python list"
end`,
  hajimu_sqlite:'var db = P["open"](":memory:")',
  hajimu_image:'var pic = P["create"](16,16,"red")',
  hajimu_plot:'P["line"]([], "empty.svg")',
  hajimu_postgres:'P["close"](0)',
  hajimu_zip:'P["list"]("missing.zip")',
};
const end = {
  hajimu_sqlite:'P["close"](db)',hajimu_image:'P["close"](pic)',
  hajimu_log:'P["close"](logger)',hajimu_html:'P["close"](doc)',hajimu_features:'P["release"](prep)'
};
const tmp = fs.mkdtempSync(path.join(os.tmpdir(),'hajimu-values-'));
try {
  for (const [name,p] of Object.entries(registry)) {
    if(!require('./package-targets.cjs').targets(p).includes(platform)) continue;
    const hash=p[platform];
    let file=path.join(root,'registry','binaries',hash+'.hjp');
    // ONNX Runtime は固定コミットの配布ディレクトリから相対ロードする。
    if(name==='hajimu_onnx'){
      // 公式 v1.6.0 は署名検証コマンドの引数にバックスラッシュを許可しない。
      const registryDir=path.join(root,'registry').split(path.sep).join('/');
      const env={...process.env, HAJIMU_REGISTRY:registryDir+'/index.json',
        HAJIMU_REGISTRY_PUBLIC_KEY:registryDir+'/public-key.pem'};
      delete env.HAJIMU_ALLOW_SCRIPTS;
      for (const args of [['pkg','init'],['pkg','add',name]]){
        const r=spawnSync(exe,args,{cwd:tmp,env,encoding:'utf8',timeout:120000});
        if(r.status!==0) throw Error(name+': '+(r.error||r.stderr));
      }
      file=path.join(tmp,'hajimu_packages',name,'hajimu-prebuilt.hjp');
    }
    if (crypto.createHash('sha256').update(fs.readFileSync(file)).digest('hex')!==hash)
      throw Error(name+': SHA-256 mismatch');
    const expr=expressions[name] || (calls[name] && 'P["'+calls[name]+'"]()');
    if (!expr) throw Error(name+': missing test');
    const code=[
      '取り込む "'+file.split(path.sep).join('/')+'" として P',
      'print(P["__バージョン__"])',
      'var api_keys = keys(P)', 'var offset_idx = 0',
      'while offset_idx < len(api_keys):',
      '    print("api:" + api_keys[offset_idx])', '    offset_idx += 1','end',
      ...probes(name), setup[name] || '',
      'var idx = 0','while idx < 50:', '    var data_result = '+expr,
      '    var retained = data_result',
      ...(name==='mesh' ? ['    assert(retained == false,"missing mesh command must fail")'] : []),
      ...(nativeChecks[name] ? ['    assert(is_null(retained)==false,"native result")',
        '    assert(P["last_error"]()=="","native error")'] : []),
      '    idx += 1', 'end',
      end[name] || '', 'print("values-ok")'
    ].join('\n')+'\n';
    fs.writeFileSync(path.join(tmp,'values.jp'),code);
    const result=spawnSync(exe,['values.jp'],{cwd:tmp,encoding:'utf8',timeout:30000});
    const lines=(result.stdout||'').trim().split(/\r?\n/);
    const names=lines.filter(x=>x.startsWith('api:')&&!x.startsWith('api:__')).map(x=>x.slice(4)).sort();
    if(record) expected[name]=names;
    const missing=(expected[name]||[]).filter(x=>!names.includes(x));
    const added=names.filter(x=>!expected[name]?.includes(x));
    if(!names.length || missing.length || added.length){
      console.error(name,{missing,added});
      process.exitCode=1;
    }
    if((probes(name).length && !lines.includes('failures:0')) || result.status!==0 || !lines.includes(p.version) || !lines.includes('values-ok')){
      console.error(name,result.status,result.error || result.signal,result.stderr,lines.slice(-3));
      process.exitCode=1;
    } else console.log(name,p.version,names.length,'API OK');
  }
  if(record && !process.exitCode) fs.writeFileSync(inventoryPath,JSON.stringify(expected,null,2)+'\n');
} finally {fs.rmSync(tmp,{recursive:true,force:true});}
