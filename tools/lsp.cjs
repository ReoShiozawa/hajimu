#!/usr/bin/env node
'use strict';
const {spawn} = require('node:child_process');
const {fileURLToPath} = require('node:url');
const {transport} = require('./protocol.cjs');
const {builtins,packages} = require('./api.json');
const executable = process.env.HAJIMU_EXECUTABLE || process.argv[2] || 'hajimu';
const documents = new Map();
let shutdown = false;
let clientCatalog = false;
async function analyze(text, uri) {
  return JSON.parse(await run(text, ['--analyze',fileURLToPath(uri)]));
}
function run(text, args) {
  return new Promise((resolve, reject) => {
    const child = spawn(executable, args, {shell:false, windowsHide:true});
    child.stdout.setEncoding('utf8');
    child.stderr.setEncoding('utf8');
    let data = '', error = '';
    const timer = setTimeout(() => { child.kill(); reject(new Error('解析がタイムアウトしました')); }, 10000);
    child.stdout.on('data', chunk => { data += chunk; if (data.length > 16*1024*1024) child.kill(); });
    child.stderr.on('data', chunk => { error = (error + chunk).slice(-4096); });
    child.on('error', e => { clearTimeout(timer); reject(e); });
    child.on('close', code => {
      clearTimeout(timer);
      if (code !== 0) reject(new Error(error || '対応するはじむ本体が必要です'));
      else resolve(data);
    });
    child.stdin.on('error', () => {}); child.stdin.end(text);
  });
}
function position(doc, token) {
  const line = Math.max(0, token.line - 1);
  const prefix = [...(doc.lines[line] || '')].slice(0, Math.max(0, token.column - 1)).join('');
  return {line, character:prefix.length};
}
function range(doc, token) {
  const start = position(doc, token);
  return {start, end:{line:start.line, character:start.character+token.name.length}};
}
function bind(doc) {
  const ids = doc.analysis.identifiers;
  const used = new Set();
  for (const symbol of doc.analysis.symbols) {
    const index = ids.findIndex((token,i) => !used.has(i) && token.name === symbol.name && token.line === symbol.line && token.column >= symbol.column);
    if (index >= 0) { symbol.token = ids[index]; ids[index].declaration = symbol; used.add(index); }
  }
}
function declaration(doc, token) {
  if (token.member) return null;
  if (token.declaration) return token.declaration;
  const candidates = doc.analysis.symbols.filter(s => s.name === token.name && s.token && (s.scope===0 || (s.scope<=token.line && token.line<=s.scopeEnd)));
  return candidates.sort((a,b) => b.scope-a.scope || b.line-a.line)[0];
}
function lookup(table,key) {
  return Object.hasOwn(table,key) ? table[key] : undefined;
}
function signature(name,info) {
  if (!info) return name+'(...)';
  if (info.args!=null) return name+'('+info.args+')';
  const arity = info.min===info.max ? info.min : info.min+'..'+(info.max===-1?'*':info.max);
  return name+' (引数: '+arity+')';
}
function packageFor(doc,alias,line) {
  const target=declaration(doc,{name:alias,line:line+1});
  return target?.module && lookup(packages,target.module);
}
function memberAt(doc,p) {
  const prefix=doc.lines[p.line]?.slice(0,p.character);
  const match=prefix?.match(/([\p{L}_][\p{L}\p{N}_]*)\s*(?:\.|\[\s*["'])([\p{L}\p{N}_]*)$/u);
  if (!match) return null;
  const pkg=packageFor(doc,match[1],p.line);
  return pkg ? {pkg,prefix:match[2]} : null;
}
function packageDiagnostics(doc) {
  if (!doc.analysis.valid) return [];
  const diagnostics=[];
  for (const call of doc.analysis.calls || []) {
    if (!call.receiver) continue;
    const pkg=packageFor(doc,call.receiver,call.line-1);
    const info=pkg && lookup(pkg.functions,call.name);
    if (!info || (call.count>=info.min && (info.max<0 || call.count<=info.max))) continue;
    diagnostics.push({...call,endColumn:call.column+1,code:'HJ104',
      message:signature(call.name,info)+' は引数が '+info.min+' 個必要です。現在は '+call.count+' 個です（公式版 '+pkg.version+'）。'});
  }
  return diagnostics;
}
async function update(params) {
  const item=params.textDocument;
  if (!item.uri.startsWith('file:')) return;
  const text = item.text ?? params.contentChanges?.[0]?.text;
  if (typeof text !== 'string') return;
  const doc={text,lines:text.split('\n'),version:item.version,analysis:null}; documents.set(item.uri,doc);
  try {
    doc.analysis=await analyze(text,item.uri); bind(doc);
    if (documents.get(item.uri)!==doc) return;
    const diagnostics=[...doc.analysis.diagnostics,...(doc.analysis.warnings || []),...packageDiagnostics(doc)].map(d => {
      const start=position(doc,d), end=position(doc,{line:d.line,column:d.endColumn});
      return {range:{start,end},message:d.message,code:d.code,severity:d.code ? 2 : 1,source:d.code ? 'hajimu-lint' : 'hajimu-parser'};
    });
    send({jsonrpc:'2.0',method:'textDocument/publishDiagnostics',params:{uri:item.uri,version:item.version,diagnostics}});
  } catch (error) { send({jsonrpc:'2.0',method:'window/logMessage',params:{type:1,message:error.message}}); }
}
function tokenAt(doc, p) { return doc.analysis.identifiers.find(t => { const r=range(doc,t); return r.start.line===p.line && r.start.character<=p.character && r.end.character>=p.character; }); }
async function request(method, params) {
  if (method==='initialize') clientCatalog=params?.initializationOptions?.providesCatalog===true;
  if (method==='initialize') return {capabilities:{textDocumentSync:1,completionProvider:{triggerCharacters:['.','"']},definitionProvider:true,referencesProvider:true,renameProvider:{prepareProvider:true},documentSymbolProvider:true,documentFormattingProvider:true,hoverProvider:true},serverInfo:{name:'hajimu',version:'1.1.0'}};
  if (method==='shutdown') { shutdown=true; return null; }
  const doc=documents.get(params?.textDocument?.uri);
  if (!doc) return null;
  if (!doc.analysis) { doc.analysis=await analyze(doc.text,params.textDocument.uri); bind(doc); }
  if (method==='textDocument/documentSymbol') return doc.analysis.symbols.filter(s=>s.token).map(s=>({name:s.name,kind:s.kind==='function'?12:s.kind==='class'?5:13,location:{uri:params.textDocument.uri,range:range(doc,s.token)}}));
  if (method==='textDocument/completion') {
    const p=params.position;
    // VS Code は同じカタログからスニペットを作る。二重表示を避けてローカル宣言だけを追加する。
    if (clientCatalog) {
      if (memberAt(doc,p)) return [];
      return doc.analysis.symbols.filter(s=>!s.scope || (s.scope<=p.line+1 && s.scopeEnd>=p.line+1))
        .map(s=>({label:s.name,kind:s.kind==='function'?3:s.kind==='module'?9:6,detail:s.initialType || s.kind}));
    }
    const prefix=doc.lines[p.line]?.slice(0,p.character);
    if (/^\s*(?:取り込む|import)\s+["'][^"']*$/u.test(prefix)) {
      return Object.entries(packages).map(([label,pkg])=>({label,kind:9,detail:pkg.description+' v'+pkg.version}));
    }
    const member=memberAt(doc,p);
    if (member) return member.pkg.names.map(label=>({label,kind:3,
      detail:signature(label,lookup(member.pkg.functions,label)),documentation:member.pkg.description}));
    const items=new Map(doc.analysis.builtins.map(label=>[label,{label,kind:3,detail:signature(label,lookup(builtins,label))}]));
    for (const s of doc.analysis.symbols) {
      if (s.scope && (s.scope>p.line+1 || s.scopeEnd<p.line+1)) continue;
      items.set(s.name,{label:s.name,kind:s.kind==='function'?3:s.kind==='module'?9:6,
        detail:s.initialType ? '初期値: '+s.initialType : s.module || s.kind});
    }
    return [...items.values()];
  }
  if (method==='textDocument/formatting') {
    if (!doc.analysis.valid) return [];
    const width = params.options?.tabSize;
    const indent = Number.isInteger(width) && width >= 1 && width <= 8 ? width : 4;
    const formatted = await run(doc.text,['fmt','--indent-size',String(indent),'-']);
    if (formatted === doc.text || documents.get(params.textDocument.uri) !== doc) return [];
    const lines = doc.text.split('\n');
    return [{range:{start:{line:0,character:0},end:{line:lines.length-1,character:lines.at(-1).length}},newText:formatted}];
  }
  if (method==='textDocument/hover') {
    const p=params.position, member=memberAt(doc,p);
    if (member) {
      const suffix=doc.lines[p.line].slice(p.character).match(/^[\p{L}\p{N}_]*/u)[0];
      const name=member.prefix+suffix;
      if (member.pkg.names.includes(name)) return {contents:{kind:'plaintext',
        value:signature(name,lookup(member.pkg.functions,name))+'\n'+member.pkg.description+' v'+member.pkg.version}};
    }
  }
  const token=tokenAt(doc,params.position);
  if (!token) return null;
  const target=declaration(doc,token);
  if (method==='textDocument/hover') {
    const info=!token.member && lookup(builtins,token.name);
    const value=target ? target.kind+' '+target.name+(target.initialType?' (初期値: '+target.initialType+')':'') :
      info ? [signature(token.name,info),...info.aliases].join('\n') : null;
    return value ? {contents:{kind:'plaintext',value},range:range(doc,token)} : null;
  }
  if (method==='textDocument/definition') return target ? {uri:params.textDocument.uri,range:range(doc,target.token)} : null;
  if (method==='textDocument/prepareRename') return target ? {range:range(doc,token),placeholder:token.name} : null;
  const occurrences=doc.analysis.identifiers.filter(t=>target && declaration(doc,t)===target);
  if (method==='textDocument/references') return occurrences.filter(t=>params.context?.includeDeclaration || t!==target?.token).map(t=>({uri:params.textDocument.uri,range:range(doc,t)}));
  if (method==='textDocument/rename') {
    if (!target || !/^[\p{L}_][\p{L}\p{N}_]*$/u.test(params.newName)) throw new Error('有効な識別子を指定してください');
    if (doc.analysis.symbols.some(s=>s!==target && s.scope===target.scope && s.name===params.newName)) throw new Error('同じスコープに同名の宣言があります');
    if (doc.analysis.lexemes.some(t=>(t.startsWith('"') || t.startsWith("'")) && t.includes('{') && t.includes(token.name))) throw new Error('文字列補間内の参照を含むため、自動名前変更を適用できません');
    const edits=occurrences.map(t=>({range:range(doc,t),newText:params.newName}));
    let text=doc.text;
    for (const edit of [...edits].reverse()) { const lines=text.split('\n'); const offset=lines.slice(0,edit.range.start.line).reduce((n,l)=>n+l.length+1,0)+edit.range.start.character; text=text.slice(0,offset)+edit.newText+text.slice(offset+token.name.length); }
    if (!(await analyze(text,params.textDocument.uri)).valid) throw new Error('名前変更後の構文が不正になります');
    return {documentChanges:[{textDocument:{uri:params.textDocument.uri,version:doc.version},edits}]};
  }
  throw Object.assign(new Error('Method not found'),{code:-32601});
}
const send=transport(process.stdin,process.stdout,async message=>{
  if (message.method==='exit') return process.exit(shutdown?0:1);
  if (message.method==='textDocument/didOpen'||message.method==='textDocument/didChange') return update(message.params);
  if (message.method==='textDocument/didClose') { documents.delete(message.params.textDocument.uri); send({jsonrpc:'2.0',method:'textDocument/publishDiagnostics',params:{uri:message.params.textDocument.uri,diagnostics:[]}}); return; }
  if (!Object.hasOwn(message,'id')) return;
  try { send({jsonrpc:'2.0',id:message.id,result:await request(message.method,message.params)}); }
  catch(error) { send({jsonrpc:'2.0',id:message.id,error:{code:error.code||-32603,message:error.message}}); }
});
