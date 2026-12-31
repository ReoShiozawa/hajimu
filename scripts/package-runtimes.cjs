// インストール先と対象はローカルの固定リストだけから選ぶ。既定は表示のみ。
const {execFileSync} = require('node:child_process');
const registry = require('../registry/index.json').packages;
const deps = {
  hajimu_exchange:['json-c libarchive','libarchive13t64 libjson-c5 libxml2','libarchive json-c libxml2 gcc-libs libwinpthread'],
  hajimu_jobs:['','','gcc-libs libwinpthread'],
  hajimu_mcp:['json-c','libjson-c5',''],
  hajimu_auth:['libsodium openssl@3','libsodium23 libssl3t64 libcurl4t64','libsodium openssl curl'],
  hajimu_crypto:['libsodium','libsodium23','libsodium'],
  hajimu_datetime:['icu4c@78','libicu74','icu'],
  hajimu_japanese:['icu4c@78','libicu74','icu'],
  hajimu_http:['','libcurl4t64','curl'],
  hajimu_html:['','libxml2','libxml2'],
  hajimu_config:['','libyaml-0-2','libyaml'],
  hajimu_linalg:['','libopenblas0','openblas'],
  hajimu_nn:['','libopenblas0','openblas'],
  hajimu_signal:['','libopenblas0','openblas'],
  jp_cel:['','zlib1g','zlib'],
  engine_core:['','','libwinpthread'],
  engine_render:['sdl2-compat','libsdl2-2.0-0 libgl1','SDL2'],
  engine_3d:['sdl2-compat','libsdl2-2.0-0 libgl1','SDL2'],
  hajimu_web:['','zlib1g','zlib'],
  hajimu_discord:['','libopus0 libsodium23 libssl3t64 libcurl4t64','openssl opus libsodium curl'],
  hajimu_sqlite:['','libsqlite3-0','sqlite3'],
  hajimu_postgres:['libpq','libpq5','postgresql'],
  hajimu_dataframe:['','libsqlite3-0','sqlite3'],
  hajimu_image:['imagemagick pango','libmagickwand-6.q16-7t64 libmagickcore-6.q16-7-extra libpangocairo-1.0-0','imagemagick pango'],
  hajimu_plot:['imagemagick','libmagickwand-6.q16-7t64 fonts-dejavu-core','imagemagick librsvg'],
  hajimu_zip:['libarchive','libarchive13t64','libarchive'],
  hajimu_python:['python@3.13','libpython3.12 python3.12','python'],
  hajimu_pdf:['cairo','libcairo2 fonts-noto-cjk','cairo'],
  hajimu_browser:['json-c','libjson-c5 libcurl4t64','json-c curl'],
  hajimu_camera:['ffmpeg','ffmpeg','ffmpeg']
};
const targets = {
  darwin:[0,'brew','install'],
  linux:[1,'apt-get','install'],
  win32:[2,'pacman','-S','--needed']
};
// 単体配布する本体にも同じ依存表を埋め込む。
if (process.argv.length===3 && ['--generate','--check'].includes(process.argv[2])) {
  const fs=require('node:fs');
  const file=require('node:path').join(__dirname,'../src/package_runtime.inc');
  const content=Object.keys(registry).sort().map(name=>{
    const [mac,linux,win]=deps[name]||['','',''];
    const windows=win.split(' ').filter(Boolean).map(p=>'mingw-w64-ucrt-x86_64-'+p).join(' ');
    const row=[name,mac,linux,windows];
    if(row.some(v=>!/^[a-zA-Z0-9_@+. -]*$/.test(v))) throw Error(name);
    return '    {'+row.map(v=>JSON.stringify(v)).join(', ')+'},';
  }).join('\n')+'\n';
  if(process.argv[2]==='--generate') fs.writeFileSync(file,content);
  else if(fs.readFileSync(file,'utf8')!==content) throw Error('node scripts/package-runtimes.cjs --generate');
  process.exit(0);
}
const args=process.argv.slice(2);
const install=args.includes('--install');
const target=args.find(a=>a.startsWith('--platform='))?.slice(11) || process.platform;
if(!Object.hasOwn(targets,target) || (install && target!==process.platform)) throw Error('対象OSを確認してください');
const [index,command,...options]=targets[target];
const names=args.filter(a=>a!=='--install' && !a.startsWith('--platform='));
if(!names.length) throw Error('パッケージ名または --all を指定してください');
const packages=new Set();
for(const name of names.flatMap(n=>n==='--all'?Object.keys(registry):[n])){
  if(!Object.hasOwn(registry,name)) throw Error('未登録: '+name);
  for(const pkg of (deps[name]?.[index]||'').split(' ').filter(Boolean))
    packages.add(index===2?'mingw-w64-ucrt-x86_64-'+pkg:pkg);
}
if(!packages.size){console.log('追加の導入コマンドなし');process.exit(0);}
const params=[...options,...packages];
console.log(command,...params);
if(install){
  if(index===1){
    const info=require('node:fs').readFileSync('/etc/os-release','utf8');
    if(!/^ID=ubuntu$/m.test(info) || !/^VERSION_ID="24\.04"$/m.test(info))
      throw Error('Ubuntu 24.04用です。表示されたパッケージをOSに合わせて確認してください');
  }
  if(index===2 && process.env.MSYSTEM!=='UCRT64') throw Error('MSYS2 UCRT64から実行してください');
  execFileSync(command,params,{stdio:'inherit'});
}
