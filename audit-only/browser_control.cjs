// Audit only, deterministic fake network and DOM; exercise the exact embedded JS.
const fs=require('node:fs'),vm=require('node:vm'),assert=require('node:assert/strict');
const page=fs.readFileSync(process.argv[2],'utf8');
const script=page.split('<script>')[1].split('</script>')[0];
function setup(){
  const els=new Map(), allFields=new Map();
  class El {
    constructor(tag){this.tagName=tag.toUpperCase();this.children=[];this.textContent='';this.value='';this.disabled=false;}
    append(...nodes){this.children.push(...nodes);for(const n of nodes){if(n.id)els.set(n.id,n);if(n.name)allFields.set(n.name,n);}}
    setAttribute(k,v){this[k]=String(v)}
    addEventListener(k,f){this['on'+k]=f}
    get elements(){const walk=e=>e.children.flatMap(x=>[x,...walk(x)]);const list=walk(this).filter(x=>['INPUT','SELECT','BUTTON'].includes(x.tagName));list.namedItem=k=>allFields.get(k);return list;}
  }
  const get=id=>{if(!els.has(id))els.set(id,new El('div'));return els.get(id)};
  const field=k=>{if(!allFields.has(k))allFields.set(k,new El('input'));return allFields.get(k)};
  get('keys').append(get('fields'),new El('button'));
  get('settings').append(get('modelpaths'),get('parameters'),get('autofill'),get('saveSettings'));
  for(const k of ['root','python']){const e=field(k);e.name=k;e.value='C:\\RVC';get('settings').append(e)}
  // Make static markup consistent with its actual form controls.
  for(const k of ['autofill','saveSettings'])get(k).tagName='BUTTON';
  let status={selected:0,output_slot:0,worker_error:false,switching:false,echo:false,hotkey_active:true,hotkey_error:0,keys:[7,8,9,10,11,12],pending:false,command_id:'0',completed_id:'0',completed_result:'idle'};
  let settings=new URLSearchParams({root:'C:\\RVC',python:'',save_id:'0',save_state:'idle'});
  let online=true,postStatus=202,id=0,posts=0;
  let settingsOffline=false;
  const response=(code,body,headers={})=>({ok:code>=200&&code<300,status:code,json:async()=>body,text:async()=>String(body),headers:{get:k=>headers[k]??null}});
  const fetch=async(path,opt={})=>{
    if(!online)throw Error('offline');
    if(opt.method==='POST'){
      posts++;
      if(postStatus!==202)return response(postStatus,'busy');
      id++;status.command_id=String(id);status.pending=true;
      if(path==='/settings'){settings.set('save_id',String(id));settings.set('save_state','pending');}
      return response(202,path==='/settings'?String(id):'accepted',{'X-Control-Command-Id':String(id)});
    }
    if(path==='/status')return response(200,{...status,keys:[...status.keys]});
    if(path==='/settings'){if(settingsOffline)return response(503,'');return response(200,settings.toString())}
    throw Error(path);
  };
  const ctx=vm.createContext({document:{getElementById:get,createElement:t=>new El(t)},location:{href:'http://127.0.0.1:18765/control.html',origin:'http://127.0.0.1:18765'},URLSearchParams,FormData:class {constructor(form){this.entries=form.elements.filter(e=>e.name&&!e.disabled).map(e=>[e.name,e.value])}[Symbol.iterator](){return this.entries[Symbol.iterator]()}},fetch,setTimeout:()=>0,console});
  vm.runInContext(script,ctx);
  const drain=()=>new Promise(r=>setImmediate(r));
  const tick=async()=>{await vm.runInContext('refresh()',ctx);await drain()};
  const call=expr=>vm.runInContext(expr,ctx);
  return {get,field,status,settings,tick,call,drain,offline:()=>online=false,online:()=>online=true,setPost:n=>postStatus=n,posts:()=>posts,setSettingsOffline:v=>settingsOffline=v};
}
(async()=>{
  const t=setup();await t.drain();
  assert(!t.get('voices').children[0].disabled);
  await t.call("send('/select',{slot:2})");
  assert(t.get('voices').children[0].disabled);
  assert.match(t.get('voicemsg').textContent,/適用待ち/);
  const p=t.posts();await t.call("send('/select',{slot:3})");assert.equal(t.posts(),p);
  t.status.selected=2;t.status.completed_id='1';t.status.completed_result='selected';t.status.pending=false;
  await t.tick();assert.match(t.get('voicemsg').textContent,/反映/);assert(!t.get('voices').children[0].disabled);
  t.setPost(409);await t.call("send('/select',{slot:3})");
  assert.match(t.get('voicemsg').textContent,/409/);assert(!t.get('voices').children[0].disabled);
  t.setPost(202);await t.call("send('/keys',{k0:1,k1:2,k2:3,k3:4,k4:5,k5:6})");
  t.offline();await t.tick();assert.match(t.get('msg').textContent,/通信切断/);assert(t.get('voices').children[0].disabled);
  t.online();t.status.completed_id='2';t.status.completed_result='saved';t.status.pending=false;t.status.keys=[1,2,3,4,5,6];
  await t.tick();assert.match(t.get('msg').textContent,/保存しました/);
  await t.call("send('/select',{slot:4})");
  t.status.command_id='4';t.status.completed_id='4';t.status.completed_result='selected';t.status.pending=false;
  await t.tick();assert.match(t.get('voicemsg').textContent,/確認できません/);assert(!t.get('voices').children[0].disabled);
  // settings id superseded: no permanently locked save button
  t.call("pendingSettings='19';settingsDirty=true;updateControls()");
  t.settings.set('save_id','20');t.settings.set('save_state','settings_saved');
  await t.tick();assert.match(t.get('settingsmsg').textContent,/確認できません/);assert(!t.get('saveSettings').disabled);
  // Settings fetch failure cannot erase valid voice status.
  t.setSettingsOffline(true);await t.tick();assert.match(t.get('state').textContent,/選択:/);
  console.log('BROWSER_CONTROL_REGRESSION_PASS: busy, correlated completion, disconnect/reconnect, superseded command, settings result and partial connection');
})().catch(e=>{console.error(e);process.exit(1)});
