#!/usr/bin/env node
'use strict';
// ネット接続も外部ライブラリも使わず、固定版と導入済みentryのSBOMを出力する。
const fs=require('node:fs'), path=require('node:path'), crypto=require('node:crypto');
const {TextDecoder}=require('node:util');
const JsonLimit=8*1024*1024;
const namePattern=/^[A-Za-z0-9][A-Za-z0-9_.-]{0,254}$/;
const sha256=/^[a-f0-9]{64}$/i;
const commit=/^(?:[a-f0-9]{40}|[a-f0-9]{64})$/i;
const version=/^\d+\.\d+\.\d+(?:[-+][0-9A-Za-z.-]+)?$/;
const targetKeys=['macos-arm64','linux-x64','windows-x64'];
function check(ok,message){if(!ok)throw Error(message);}
function object(o){return o!==null&&typeof o==='object'&&!Array.isArray(o);}
const sorted=items=>[...items].sort();

// JSON.parse単独は重複キーを上書きする。厳密な構文・キー検査を行い、prototypeの無い辞書にする。
function parseUnique(text){
    let pos=0,remaining=200000;
    const tokenPattern=/(null|true|false|-?(?:0|[1-9]\d*)(?:\.\d+)?(?:[eE][+-]?\d+)?)/y;
    function ws(){while(pos<text.length&&/[ \t\r\n]/.test(text[pos]))pos++;}
    function string(){
        check(text[pos]==='"','JSON文字列が必要');
        const start=pos++;
        while(pos<text.length){
            if(text[pos]==='\\'){pos+=2;continue;}
            if(text[pos++]==='"'){
                const value=JSON.parse(text.slice(start,pos));
                for(const ch of value){const cp=ch.codePointAt(0);check(cp<0xd800||cp>0xdfff,'JSON不正Unicode');}
                return value;
            }
        }
        throw Error('JSON文字列終了なし');
    }
    function read(depth){
        ws();check(depth<64&&remaining-->0,'JSON深度・値数上限');
        if(text[pos]==='"')return string();
        if(text[pos]==='{'||text[pos]==='['){
            const dict=text[pos++]==='{',end=dict?'}':']';
            const result=dict?Object.create(null):[];
            ws();if(text[pos]===end){pos++;return result;}
            for(;;){
                ws();
                if(dict){
                    const key=string();check(!Object.hasOwn(result,key),'JSON重複キー');
                    ws();check(text[pos++]===':','JSON colon不足');result[key]=read(depth+1);
                }else result.push(read(depth+1));
                ws();
                if(text[pos]===end){pos++;return result;}
                check(text[pos++]===',','JSON区切り不正');
            }
        }
        tokenPattern.lastIndex=pos;
        const token=tokenPattern.exec(text);
        check(token,'JSON値が不正');
        pos+=token[0].length;
        const value=JSON.parse(token[0]);check(typeof value!=='number'||Number.isFinite(value),'JSON非有限数');
        return value;
    }
    const value=read(0);ws();check(pos===text.length,'JSON末尾データ');return value;
}
function safeFile(base,relative){
    check(typeof relative==='string'&&relative.length>0&&relative.length<=4096&&!/^[\\/]|^[A-Za-z]:|\0/.test(relative),'相対経路不正');
    const parts=relative.split(/[\\/]/);check(parts.every(p=>p&&p!=='.'&&p!=='..'),'経路逸脱');
    let current=base;
    for(let i=0;i<parts.length;i++){
        current=path.join(current,parts[i]);
        const stat=fs.lstatSync(current);
        check(!stat.isSymbolicLink(),'symlinkは対象外');
        check(i===parts.length-1?stat.isFile():stat.isDirectory(),'通常ファイル経路が必要');
    }
    return current;
}
function fileDigest(filename,limit=1024*1024*1024,readData=false){
    const fd=fs.openSync(filename,fs.constants.O_RDONLY|(fs.constants.O_NOFOLLOW||0));
    try{
        const before=fs.fstatSync(fd,{bigint:true});
        check(before.isFile()&&before.size<=BigInt(limit),'ファイルサイズ上限');
        const reader=Buffer.alloc(65536),hash=crypto.createHash('sha256'),chunks=[];
        const header=Buffer.alloc(65536);let headerBytes=0;
        let total=0;
        for(;;){
            const n=fs.readSync(fd,reader,0,reader.length,null);
            if(!n)break;
            total+=n;check(total<=limit,'ファイルサイズ上限');
            hash.update(reader.subarray(0,n));
            if(headerBytes<header.length){const keep=Math.min(n,header.length-headerBytes);reader.copy(header,headerBytes,0,keep);headerBytes+=keep;}
            if(readData)chunks.push(Buffer.from(reader.subarray(0,n)));
        }
        const after=fs.fstatSync(fd,{bigint:true});
        const byPath=fs.lstatSync(filename,{bigint:true});
        check(total===Number(before.size)&&after.size===before.size&&after.mtimeNs===before.mtimeNs&&
              after.ctimeNs===before.ctimeNs&&byPath.dev===before.dev&&byPath.ino===before.ino,
              '読み込み中にファイルが変更されました');
        return {hash:hash.digest('hex'),header:header.subarray(0,headerBytes),data:readData?Buffer.concat(chunks):null};
    }finally{fs.closeSync(fd);}
}
function loadJson(base,relative){
    const result=fileDigest(safeFile(base,relative),JsonLimit,true);
    const text=new TextDecoder('utf-8',{fatal:true,ignoreBOM:true}).decode(result.data);
    return {...result,json:parseUnique(text)};
}
function deps(manifest){
    check(object(manifest.dependencies), '依存辞書が必要');
    const names=sorted(Object.keys(manifest.dependencies));
    for(const name of names)check(namePattern.test(name),'依存名不正');
    return names;
}
function prop(name,value){return {name:'hajimu:'+name,value:String(value)};}
function safeVcs(source){
    if(typeof source!=='string')return null;
    if(/^[\w.-]+\/[\w.-]+$/.test(source))return 'https://github.com/'+source;
    try{
        const u=new URL(source);
        if(u.protocol!=='https:'||u.username||u.password||u.search||u.hash)return null;
        return u.href;
    }catch{return null;}
}
function id(name,ver,rev){return 'hajimu:'+name+'@'+ver+'#'+rev;}
function defaultTarget(){
    const platform={darwin:'macos',linux:'linux',win32:'windows'}[process.platform];
    check(platform,'明示的なtargetが必要');return platform+'-'+process.arch;
}
// ヘッダーだけで判定できるOS/CPU/ライブラリ形式を照合。ロードや依存DLLの検証ではない。
function checkBinaryHeader(bytes,target){
    if(bytes.length>=4&&bytes.subarray(0,4).toString('ascii')==='HJPB')return 'portable_hjpb_header';
    const [os,arch]=target.split('-');
    if(bytes.length>=32 && bytes.readUInt32LE(0)===0xfeedfacf){
        const cpu=bytes.readUInt32LE(4),type=bytes.readUInt32LE(12);
        check(os==='macos'&&cpu===(arch==='arm64'?0x0100000c:0x01000007)&&(type===6||type===8),'Mach-O target/種類不一致');
        return 'target_header_match_macho';
    }
    if(bytes.length>=64&&bytes.readUInt32BE(0)===0x7f454c46){
        check(os==='linux'&&bytes[4]===2&&bytes[5]===1&&bytes.readUInt16LE(16)===3&&
            bytes.readUInt16LE(18)===(arch==='arm64'?183:62),'ELF target/種類不一致');
        return 'target_header_match_elf';
    }
    if(bytes.length>=64&&bytes.subarray(0,2).toString('ascii')==='MZ'){
        const pe=bytes.readUInt32LE(60);
        check(pe<=bytes.length-24&&bytes.readUInt32LE(pe)===0x4550,'PEヘッダー不正');
        check(os==='windows'&&bytes.readUInt16LE(pe+4)===(arch==='arm64'?0xaa64:0x8664)&&
              (bytes.readUInt16LE(pe+22)&0x2000)!==0,'PE target/種類不一致');
        return 'target_header_match_pe';
    }
    // FATや特殊なABIの完全検証は行わず、未対応として明示的に止める。
    throw Error('対応していないバイナリヘッダー');
}
function build(project,options){
    // root自体をユーザが明示。相対経路はその配下の普通ファイルのみ。
    const base=fs.realpathSync(project);
    const lockFile=loadJson(base,'hajimu.lock'),manifestFile=loadJson(base,'hajimu.json');
    const lock=lockFile.json,manifest=manifestFile.json;
    check(lock.schema_version===1&&object(lock.packages),'lock schema 1が必要');
    check(manifest.schema_version===2&&typeof manifest.name==='string'&&namePattern.test(manifest.name)&&typeof manifest.version==='string'&&version.test(manifest.version),'manifest schema 2/name/version不正');
    const names=sorted(Object.keys(lock.packages));check(names.length<=4096,'lock件数上限');
    const lookup=new Map(),components=[],graph=new Map();
    for(const name of names){
        const item=lock.packages[name];
        check(namePattern.test(name)&&object(item)&&typeof item.version==='string'&&version.test(item.version)&&typeof item.commit==='string'&&commit.test(item.commit)&&
              typeof item.source==='string'&&item.source.length>0,'lock entry不正: '+name);
        for(const key of [...targetKeys,'sha256'])if(Object.hasOwn(item,key))
            check(typeof item[key]==='string'&&sha256.test(item[key]),'lock digest不正: '+name);
        check(!Object.hasOwn(item,'distribution')||['source','dist',''].includes(item.distribution),'distribution不正: '+name);
        const ref=id(name,item.version,item.commit.toLowerCase());lookup.set(name,ref);
        const props=[prop('git_commit',item.commit.toLowerCase()),prop('distribution',item.distribution||'unspecified')];
        if(item.sha256)props.push(prop('release_archive_sha256',item.sha256.toLowerCase()));
        for(const key of targetKeys)if(item[key])props.push(prop('expected_entry_sha256:'+key,item[key].toLowerCase()));
        const component={type:'library','bom-ref':ref,name,version:item.version,properties:props};
        const source=safeVcs(item.source);
        if(source)component.externalReferences=[{type:'vcs',url:source}];
        else props.push(prop('vcs','redacted_or_local'));
        const expected=targetKeys.includes(options.target)?item[options.target]:undefined;
        if(options.lockOnly){
            props.push(prop('entry_verification','not_installed_checked'));graph.set(name,[]);
        }else{
            const prefix='hajimu_packages/'+name+'/';
            const local=loadJson(base,prefix+'hajimu.json');
            const pkg=local.json;
            check(pkg.name===name&&pkg.version===item.version,'manifestとlockが不一致: '+name);
            graph.set(name,deps(pkg));
            props.push(prop('installed_manifest_sha256',local.hash));
            check(typeof pkg.entry==='string' && pkg.entry.length>0 && !/^[\\/]|:|\0/.test(pkg.entry),'entry不正: ' + name);
            const entry=safeFile(base,prefix+pkg.entry);
            const measured=fileDigest(entry),actual=measured.hash;
            props.push(prop('installed_entry',pkg.entry),prop('installed_entry_sha256',actual));
            if(typeof pkg.license==='string'&&pkg.license.length<=256)component.licenses=[{license:{name:pkg.license}}];
            if(expected){
                check(pkg.entry==='hajimu-prebuilt.hjp'&&actual===expected.toLowerCase(),'固定バイナリ不一致: '+name);
                component.hashes=[{alg:'SHA-256',content:actual}];
                props.push(prop('entry_verification','pinned_binary_match'),
                    prop('entry_compatibility',checkBinaryHeader(measured.header,options.target)));
            }else{
                check(!options.requirePinned,'固定バイナリhashなし: '+name);
                props.push(prop('entry_verification','measured_only'));
            }
        }
        components.push(component);
    }
    const rootRef='hajimu:project:'+manifest.name+'@'+manifest.version;
    const rootDeps=deps(manifest);
    function checkDeps(list){for(const n of list)check(lookup.has(n),'lockに無い依存: '+n);}
    checkDeps(rootDeps);
    for(const list of graph.values())checkDeps(list);
    if(!options.lockOnly){
        const visited=new Set(),visiting=new Set();
        function visit(n){
            check(!visiting.has(n),'依存循環: '+n);if(visited.has(n))return;
            visiting.add(n);graph.get(n).forEach(visit);visiting.delete(n);visited.add(n);
        }
        rootDeps.forEach(visit);check(visited.size===names.length,'lockに未到達の依存があります');
    }
    const dependencies=[{ref:rootRef,dependsOn:rootDeps.map(n=>lookup.get(n))}];
    if(!options.lockOnly)for(const n of names)dependencies.push({ref:lookup.get(n),dependsOn:graph.get(n).map(x=>lookup.get(x))});
    // タイムスタンプ・ローカル絶対パスを埋めず、同一入力で同一SBOMを得る。
    return {
        bomFormat:'CycloneDX',specVersion:'1.5',version:1,
        metadata:{component:{type:'application','bom-ref':rootRef,name:manifest.name,version:manifest.version},
            properties:[prop('target',options.target),prop('lock_sha256',lockFile.hash),
                prop('project_manifest_sha256',manifestFile.hash),
                prop('dependency_graph',options.lockOnly?'root_only':'installed_manifests'),
                prop('verification_scope','local entries against lock, no signature or registry validation')]},
        components,dependencies
    };
}
function main(){
    let project='.',given=false;
    const options={target:defaultTarget(),lockOnly:false,requirePinned:false};
    for(let i=2;i<process.argv.length;i++){
        const arg=process.argv[i];
        if(arg==='--target'){options.target=process.argv[++i];check(/^(macos|linux|windows)-(arm64|x64)$/.test(options.target||''),'target不正');}
        else if(arg==='--lock-only')options.lockOnly=true;
        else if(arg==='--require-pinned-binary')options.requirePinned=true;
        else if(!given&&!arg.startsWith('-')){project=arg;given=true;}
        else throw Error('使用法: node scripts/offline-sbom.cjs PROJECT [--target TARGET] [--lock-only | --require-pinned-binary]');
    }
    check(!(options.lockOnly&&options.requirePinned),'両optionは併用できません');
    process.stdout.write(JSON.stringify(build(project,options),null,2)+'\n');
}
if(require.main===module){try{main();}catch(e){console.error('SBOM生成失敗: '+e.message);process.exitCode=1;}}
