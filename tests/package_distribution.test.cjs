// 明示実行専用。確認済みの公式コミットをローカルのGitから取得し、
// 一時プロジェクトでビルド・ロードする。未コミットの生成物は使わない。
const fs = require('node:fs');
const path = require('node:path');
const os = require('node:os');
const {spawnSync} = require('node:child_process');
const root = path.resolve(__dirname, '..');
const packages = require('../registry/index.json').packages;
const stage = process.argv.includes('--stage');
const prebuilt = process.argv.includes('--prebuilt');
const target = ({'darwin-arm64':'macos-arm64','linux-x64':'linux-x64','win32-x64':'windows-x64'})[process.platform+'-'+process.arch];
if ((stage || prebuilt) && !target) throw Error('未対応のビルド環境です');
if (stage && prebuilt) throw Error('作成と検証は別に実行してください');
const output = path.join(root, 'build', 'packages', target || 'other');
if (stage) fs.mkdirSync(output,{recursive:true});
const work = fs.mkdtempSync(path.join(os.tmpdir(), 'hajimu-dist-'));
let passed = 0;
let required = 0;
try {
  for (const [name, pkg] of Object.entries(packages)) {
    if (target && !require('../scripts/package-targets.cjs').targets(pkg).includes(target)) continue;
    required++;
    const next = path.resolve(root,'../jp-pack/jp-libs-next',name.replace(/^hajimu_/, ''));
    const repo = fs.existsSync(path.join(next,'.git')) ? next : path.resolve(root, '..', name === 'hajimu_discord' ? 'jp-discord' :
      'jp-pack/jp-' + name.replace(/^(hajimu|jp)_/, ''));
    const cwd = path.join(work, name);
    fs.mkdirSync(cwd);
    const env = {...process.env, HOME: work, GIT_CONFIG_COUNT: '1',
      GIT_CONFIG_KEY_0: 'url.'+repo+'.insteadOf',
      GIT_CONFIG_VALUE_0: 'https://github.com/'+pkg.source+'.git',
      GIT_ALLOW_PROTOCOL: 'file',
      HAJIMU_REGISTRY: path.join(root, 'registry/index.json'),
      HAJIMU_REGISTRY_PUBLIC_KEY: path.join(root, 'registry/public-key.pem')};
    const run = (...args) => {
      const result = spawnSync(path.join(root, 'nihongo'), args, {cwd,env,encoding:'utf8',timeout:120000});
      if (result.status !== 0) throw Error([result.error,result.signal,result.stdout,result.stderr].join('\n'));
      return result.stdout;
    };
    try {
      run('pkg','init');
      delete env.HAJIMU_ALLOW_SCRIPTS;
      if (stage) {
        if (pkg[target]) throw Error('再構築時は対象ハッシュを外し、一覧に再署名してください');
        const remap = '-ffile-prefix-map='+fs.realpathSync(work)+'=.';
        env.CFLAGS = remap;
        env.CXXFLAGS = remap;
      }
      run('pkg','add',name,...(prebuilt ? [] : ['--allow-scripts']));
      run('pkg','audit');
      const pin = JSON.parse(fs.readFileSync(path.join(cwd,'hajimu.lock'))).packages[name];
      if (pin.commit !== pkg.commit || pin.version !== pkg.version) throw Error('固定版不一致');
      fs.writeFileSync(path.join(cwd,'main.jp'), '取り込む "'+name+'" として 試験\n表示("load-ok")\n');
      if (!run('main.jp').includes('load-ok')) throw Error('ロード未完了');
      const dir = path.join(cwd,'hajimu_packages',name);
      const manifest = JSON.parse(fs.readFileSync(path.join(dir,'hajimu.json')));
      if (stage) {
        fs.copyFileSync(path.join(dir,manifest.entry),path.join(output,name+'.hjp'));
        fs.writeFileSync(path.join(output,name+'.json'),JSON.stringify({commit:pin.commit,version:pin.version,target}));
      }
      if (prebuilt) {
        if (!pkg[target] || pin[target] !== pkg[target] || manifest.entry !== 'hajimu-prebuilt.hjp')
          throw Error('配布物を使用していません');
        fs.appendFileSync(path.join(dir,manifest.entry),'test');
        const check = spawnSync(path.join(root,'nihongo'),['pkg','audit'],{cwd,env,encoding:'utf8'});
        if (check.status !== 1 || !check.stderr.includes('配布物の不整合')) throw Error('破損を検出できません');
        fs.rmSync(path.join(cwd,'hajimu_packages'),{recursive:true});
        run('pkg','install');
        run('pkg','audit');
        if (!run('main.jp').includes('load-ok')) throw Error('再導入失敗');
      }
      console.log('OK', name, pin.version);
      passed++;
    } catch (error) {
      console.error('FAIL', name, error.message.slice(-1200));
      process.exitCode = 1;
    }
  }
} finally {
  fs.rmSync(work, {recursive:true,force:true});
}
console.log(passed+'/'+required);
