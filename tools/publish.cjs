// 作者向け。公式レジストリへの書込み、署名、利用者コードの実行はしない。
'use strict';
const fs = require('node:fs');
const path = require('node:path');
const {execFileSync} = require('node:child_process');
const {createHash} = require('node:crypto');
const git = (...args) => execFileSync('git', args, {encoding:'utf8'}).trimEnd();
const check = (ok, message) => { if (!ok) throw Error(message); };

function prepare() {
  const [repo, mode, out, ...rest] = process.argv.slice(2);
  check(/^[\w-]+\/[\w-][\w.-]*$/.test(repo || '') && !rest.length &&
    ((!mode && !out) || (mode === '--out' && out)),
    'node tools/publish.cjs OWNER/REPO [--out 新規ディレクトリ]');
  check(!git('rev-parse','--show-prefix') && !git('status','--porcelain','--untracked-files=all'),
    '作業ツリーをクリーンにし、リポジトリのルートで実行してください');
  const commit = git('rev-parse','HEAD');
  check(/^[a-f0-9]{40}$/.test(commit), '登録には40桁のコミットIDが必要です');
  const files = git('ls-tree','-rz',commit).split('\0').filter(Boolean).map(row => {
    const [info, file, ...extra] = row.split('\t');
    check(info.startsWith('100644 blob ') && !extra.length &&
      /^(?:hajimu\.json|README\.md|LICENSE|(?:[\p{L}\p{N}_-]+\/)*[\p{L}\p{N}_-]+\.jp)$/u.test(file),
      '配布対象外のファイルまたはリンク: '+file);
    return file;
  });
  for (const file of ['hajimu.json','README.md','LICENSE'])
    check(files.includes(file) && git('show',commit+':'+file).trim(), file+' が必要です');
  const pkg = JSON.parse(git('show',commit+':hajimu.json'));
  const {name,version,entry,description,license} = pkg;
  check(Object.keys(pkg).every(k=>['schema_version','name','version','entry','description',
    'license','author','dependencies'].includes(k)) && pkg.schema_version===2 &&
    /^[a-z][a-z0-9_]{0,62}$/.test(name || '') && /^\d+\.\d+\.\d+$/.test(version || '') &&
    files.includes(entry) && entry.endsWith('.jp'), 'スクリプト専用のv2マニフェストを確認してください');
  check(typeof description==='string' && description.trim() && description.length<=160 &&
    typeof license==='string' && /^[a-zA-Z0-9-.+]+$/.test(license), 'description と license が必要です');
  check(!pkg.dependencies || (typeof pkg.dependencies==='object' && !Array.isArray(pkg.dependencies)
    && !Object.keys(pkg.dependencies).length), 'この公開経路は依存なしのパッケージ専用です');
  const cli = process.env.HAJIMU_BIN || 'hajimu';
  execFileSync(cli,['pkg','validate'],{stdio:'inherit'});
  for (const file of files.filter(f=>f.endsWith('.jp')))
    execFileSync(cli,['lint',file],{stdio:'inherit'});
  console.log(name,version,commit);
  if (!out) return;
  fs.mkdirSync(out);
  try {
    const zip = name+'-'+version+'.zip';
    const file = path.resolve(out,zip);
    git('archive','--format=zip','--prefix='+name+'/', '--output='+file,commit);
    const sha256 = createHash('sha256').update(fs.readFileSync(file)).digest('hex');
    const request = {name,version,description,license,source:repo,commit,entry,archive:zip,sha256};
    const write = (filename,text)=>fs.writeFileSync(path.join(out,filename),text,{flag:'wx'});
    write('SHA256SUMS',sha256+'  '+zip+'\n');
    write('registry-request.json',JSON.stringify(request,null,2)+'\n');
    write('REGISTRATION.md',[
      '## 登録申請: '+name+' v'+version,
      'https://github.com/'+repo+'/tree/'+commit,
      'https://github.com/'+repo+'/releases/tag/v'+version,
      '', '~~~json',JSON.stringify(request,null,2),'~~~','',
    ].join('\n'));
  } catch (error) {
    fs.rmSync(out,{recursive:true,force:true});
    throw error;
  }
}
try { prepare(); } catch (error) { console.error(error.message); process.exitCode=1; }
