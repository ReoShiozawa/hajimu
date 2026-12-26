// 署名済みレジストリと同一の3バイナリだけをリリースする。
const fs=require('node:fs');
const os=require('node:os');
const path=require('node:path');
const crypto=require('node:crypto');
const {execFileSync}=require('node:child_process');
const root=path.resolve(__dirname,'../registry');
const read=f=>fs.readFileSync(path.join(root,f));
const index=read('index.json');
if(!crypto.verify('sha256',index,read('public-key.pem'),read('index.json.sig'))) throw Error('署名不正');
const [name,mode,...rest]=process.argv.slice(2);
if(!/^[a-z0-9_]+$/.test(name||'') || rest.length || (mode && mode!=='--publish')) throw Error('名前 [--publish]');
const pkg=JSON.parse(index).packages[name];
if(!pkg || !/^ReoShiozawa\/[\w-]+$/.test(pkg.source) || !/^[a-f0-9]{40}$/.test(pkg.commit)
   || !/^\d+\.\d+\.\d+$/.test(pkg.version)) throw Error('登録情報が不正です');
const tag='v'+pkg.version;
const dir=fs.mkdtempSync(path.join(os.tmpdir(),'hajimu-release-'));
try {
  const assets=[],sums=[];
  for(const platform of ['macos-arm64','linux-x64','windows-x64']){
    const hash=pkg[platform];
    if(!/^[a-f0-9]{64}$/.test(hash)) throw Error(platform);
    const data=read('binaries/'+hash+'.hjp');
    if(crypto.createHash('sha256').update(data).digest('hex')!==hash) throw Error(platform);
    const file=name+'-'+platform+'.hjp';
    assets.push(path.join(dir,file));
    fs.writeFileSync(assets.at(-1),data);
    sums.push(hash+'  '+file);
  }
  assets.push(path.join(dir,'SHA256SUMS'));
  fs.writeFileSync(assets.at(-1),sums.join('\n')+'\n');
  console.log(pkg.source,tag,pkg.commit,sums.length);
  if(mode==='--publish'){
    const gh=(...args)=>execFileSync('gh',args,{encoding:'utf8'}).trim();
    const commit=gh('api','repos/'+pkg.source+'/commits/main','--jq','.sha');
    if(commit!==pkg.commit) throw Error('mainと登録コミットが不一致');
    const tags=gh('api','repos/'+pkg.source+'/git/matching-refs/tags/'+tag,'--jq','.[].ref').split('\n');
    if(tags.includes('refs/tags/'+tag)) throw Error('既存タグは上書きしません');
    console.log(gh('release','create',tag,'--repo',pkg.source,'--target',commit,
      '--title',name+' '+tag,'--notes',pkg.description+'\n\n'+sums.join('\n'),...assets));
  }
} finally { fs.rmSync(dir,{recursive:true,force:true}); }
