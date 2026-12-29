// GitHub上の配布状態を照合する。署名・公開・開発ブランチへの追従は自動化しない。
const fs = require('node:fs');
const path = require('node:path');
const { execFileSync } = require('node:child_process');
const file = path.join(__dirname, '../registry/index.json');
const index = JSON.parse(fs.readFileSync(file, 'utf8'));
const entries = Object.entries(index.packages);
const query = entries.map(([name, p], i) => {
  if (!/^[\w.-]+\/[\w.-]+$/.test(p.source)) throw Error(name);
  const [owner, repo] = p.source.split('/');
  return 'p'+i+':repository(owner:"'+owner+'",name:"'+repo+'"){'+
    'defaultBranchRef{target{oid}} latestRelease{tagName releaseAssets(first:1){totalCount}} '+
    'object(expression:"HEAD:hajimu.json"){...on Blob{text}}}';
});
const { data } = JSON.parse(execFileSync('gh', ['api','graphql','-f','query={'+query.join(' ')+'}']));
let gaps = 0;
for (const [i, [name, p]] of entries.entries()) {
  const remote = data['p'+i];
  const head = remote.defaultBranchRef.target.oid;
  const m = JSON.parse(remote.object.text);
  if (m.name !== name || !/^\d+\.\d+\.\d+$/.test(m.version)) throw Error(name);
  const release = remote.latestRelease;
  const assets = release?.releaseAssets.totalCount ?? 0;
  const notes = [];
  if (p.commit !== head || p.version !== m.version) notes.push('HEAD差分');
  if (release?.tagName !== 'v'+p.version) notes.push('Release不一致');
  if (!assets) notes.push('添付なし');
  const missing = require('./package-targets.cjs').targets(p).filter(key => !p[key]);
  if (missing.length) notes.push('配布物未登録:'+missing.join('/'));
  if (notes.length) gaps++;
  console.log(name, '登録:'+p.version, 'HEAD:'+m.version, 'Release:'+(release?.tagName ?? '-'),
    '添付:'+assets, notes.join(', '));
}
console.log(entries.length+' 件中、要確認 '+gaps+' 件（添付件数は実機動作の保証ではありません）');
if (gaps && process.argv.includes('--strict')) process.exitCode = 1;
