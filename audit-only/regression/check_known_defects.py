"""Baseline regression checks; extract real production statements rather than reimplementing their outcomes.
No GPU or Wave Link is simulated by these unit probes. Nonzero exit blocks release."""
import json, pathlib, re, subprocess, sys, tempfile
root=pathlib.Path(__file__).resolve().parents[2]
cpp=(root/"integration/src/RVCRealtime.cpp").read_text(encoding="utf-8")
http=(root/"integration/src/http/LocalControl.hpp").read_text(encoding="utf-8")
worker=(root/"integration/src/WorkerClient.cpp").read_text(encoding="utf-8")
results=[]
def record(id,passed,detail,kind):
    results.append(dict(id=id,passed=bool(passed),detail=detail,kind=kind))
    print(id, "PASS" if passed else "FAIL",detail,flush=True)
def probe(id,fn,kind):
    try:
        passed,detail=fn();record(id,passed,detail,kind)
    except Exception as e:
        record(id,False,repr(e),"test_error")
def capture(p,s):
    m=re.search(p,s,re.S)
    if not m:raise ValueError("Production statement changed: revise test with review: "+p)
    return m.group(1)
def compile_run(code):
    with tempfile.TemporaryDirectory() as d:
        src=pathlib.Path(d)/"probe.cpp";exe=pathlib.Path(d)/"probe"
        src.write_text(code,encoding="utf-8")
        subprocess.run(["c++","-std=c++17",str(src),"-o",str(exe)],check=True,capture_output=True,text=True)
        return subprocess.check_output([str(exe)],text=True).strip()
def stale():
    expression=capture(r"const int output=(.*?) \? -1 : audible;",cpp)
    # Compile the actual production condition
    # with the old slot still published and the replacement worker ready.
    expression=expression.replace("mWorker.isCurrentGeneration(generation)","currentGeneration")
    got=compile_run("#include <iostream>\nint main(){int audible=1,selected=1; bool configured=true,currentGeneration=true; unsigned long generation=5,audibleGeneration=3; int output="+expression+" ? -1 : audible;std::cout<<output;}")
    same=compile_run("#include <iostream>\nint main(){int audible=1,selected=1; bool configured=true,currentGeneration=true; unsigned long generation=5,audibleGeneration=5; int output="+expression+" ? -1 : audible;std::cout<<output;}")
    return got=="-1" and same=="1",dict(published=int(got),current_published=int(same),expected="not slot 1 until new-generation audio",old_generation=3,requested_generation=5)
def browser():
    # Execute each bundled operation's actual script. The old standalone
    # browser pages were removed; a trigger must report acceptance, not audio
    # completion, and must terminate on stalled transport or rejected commands.
    result=[]
    for slot,name in enumerate(("original","child","girl","male","robot")):
        html=(root/"integration/package/html"/(name+".html")).read_text(encoding="utf-8")
        script=capture(r"<script>(.*?)</script>",html)
        harness=r"""
const scenario=process.argv[1];
let now=0,nextId=0,queue=[],cancelled=new Set(),sent=[],opened=0;
const window={},location={search:scenario==="missing"?"":"?token="+"a".repeat(64)};
const document={documentElement:{dataset:{}},body:{textContent:"",style:{}}};
function setTimeout(fn,ms){const id=++nextId;queue.push({id,at:now+ms,fn});return id;}
function clearTimeout(id){cancelled.add(id);}
class WebSocket{
 constructor(url){if(url!=="ws://127.0.0.1:18765/tanuesa/ws")throw Error("unexpected URL");opened++;setTimeout(()=>this.onopen(),0);}
 send(msg){sent.push(msg);if(scenario==="stall")return;const data=scenario==="deny"?"403":scenario==="busy"?"409":scenario==="retry"&&sent.length===1?"409":"202";setTimeout(()=>this.onmessage({data}),0);}
 close(){setTimeout(()=>this.onclose&&this.onclose(),0);}
}
""" + script + r"""
window.onload();
for(let i=0;queue.length&&i<100;i++){queue.sort((a,b)=>a.at-b.at||a.id-b.id);const t=queue.shift();if(cancelled.has(t.id))continue;now=t.at;t.fn();}
console.log(JSON.stringify({state:document.documentElement.dataset.result,sent:sent.length,opened,elapsed:now,valid:sent.every(x=>x===process.argv[2]+":"+"a".repeat(64))}));
"""
        for scenario,expected,count in (("success","accepted",1),("retry","accepted",2),("busy","error",10),("stall","error",1),("deny","error",1),("missing","error",0)):
            got=json.loads(subprocess.check_output(["node","-e",harness,scenario,str(slot)],text=True,timeout=10))
            ok=got["state"]==expected and got["sent"]==count and got["opened"]==count and got["valid"] and (scenario!="stall" or got["elapsed"]==2500)
            result.append(dict(file=name,scenario=scenario,pass_=ok,**got))
    return all(x["pass_"] for x in result),dict(cases=len(result),failures=[x for x in result if not x["pass_"]])
def peak():
    body=capture(r"float inputPeak=0;(.*?)float peak=0;",cpp)
    # Compile the actual production peak loop with asymmetric, silent,
    # anti-phase, mono and disconnected inputs; never infer host silence
    # from the mono peak alone.
    cases=[(0,.8,2,(.4,0,.8)),(.8,-.8,2,(0,.8,.8)),(0,0,2,(0,0,0)),(.8,0,1,(.8,.8,.8)),(.8,.8,0,(0,0,0))]
    results=[]
    for l,r,n,expected in cases:
        code="#include <algorithm>\n#include <cmath>\n#include <iostream>\n#include <vector>\nint main(){std::vector<float> mMonoInput(1,-999.f);float l[]={"+str(float(l))+"f},r[]={"+str(float(r))+"f};float* inputs[]={l,r};int nFrames=1;bool diagnose=true;auto NInChansConnected=[](){return "+str(n)+";};float inputPeak=0;"+body+"std::cout<<inputPeak<<' '<<leftPeak<<' '<<rightPeak<<' '<<mMonoInput[0];}"
        got=tuple(map(float,compile_run(code).split()))
        cached=l if n==1 else (l+r)*.5 if n==2 else -999.
        results.append(dict(channels=n,left=l,right=r,reported=got,expected=(*expected,cached),passed=len(got)==4 and all(abs(a-b)<1e-5 for a,b in zip(got,(*expected,cached)))))
    return all(x["passed"] for x in results),dict(cases=results)
def original_status():
    # Verify both main editor status and log text have an explicit original-mode guard.
    editor=capture(r"if \(auto\* status = GetUI\(\)->GetControlWithTag\(kCtrlStatus\)\)(.*?)if \(auto\* performance",cpp)
    diag=capture(r"if\(worker!=mDiagLastWorker\)(.*?)if\(mDiagLastTick",cpp)
    guarded="mRequestedSlot" in editor or "selected" in editor or "original" in editor.lower().replace("original only","")
    logguard="selected" in diag or "kStatusOff" in diag
    return guarded and logguard,dict(editor_guard=guarded,diagnostic_text_guard=logguard)
def shutdown():
    if "const bool exhausted=" in http:
        cond=capture(r"const bool exhausted=(.*?);",http)
        inc=capture(r"if\((!ok&&stop)\)\{\+\+shutdownRetries;",http)
        code="#include <iostream>\nint main(){int shutdownRetries=0,attempt=0;bool stop=true;while(attempt<6){++attempt;bool ok=attempt>=4;const bool exhausted="+cond+";if(exhausted)break;if("+inc+")++shutdownRetries;if(ok)break;}std::cout<<attempt;}"
    else:
        inc=capture(r"if\((!ok&&stop&&shutdownRetries<3)\)",http)
        stop=capture(r"if\((!ok&&stop&&shutdownRetries>=3)\)break;",http)
        code="#include <iostream>\nint main(){int shutdownRetries=0,attempt=0;bool stop=true;while(attempt<6){++attempt;bool ok=attempt>=4;if("+inc+")++shutdownRetries;if("+stop+")break;if(ok)break;}std::cout<<attempt;}"
    attempts=int(compile_run(code))
    return attempts==4,dict(attempts=attempts,expected=4,scenario="initial failure plus three retries; disk recovers on fourth attempt")
def control_timeout():
    page=(root/"integration/src/http/control_page.hpp").read_text(encoding="utf-8")
    helper=capture(r"(function controlFetch\(path,options=\{\}\)\{.*?\n\})",page)
    # Test production helper with an actual stalled fetch and abort signal.
    # Shorten only the waiting interval in the test adapter, not production.
    harness=r"""
const assert=require('node:assert/strict');
let seen=0;
const realTimeout=AbortSignal.timeout;
AbortSignal.timeout=ms=>{assert.equal(ms,5000);return realTimeout(20);};
let keep=setInterval(()=>{},1000);
globalThis.fetch=(path,opts)=>{
  assert.equal(path,'/settings');assert.equal(opts.method,'POST');seen++;
  return Promise.resolve({text:()=>new Promise((resolve,reject)=>{
    opts.signal.addEventListener('abort',()=>reject(opts.signal.reason),{once:true});
  })});
};
""" + helper + r"""
(async()=>{
 try {
   const response=await controlFetch('/settings',{method:'POST'});
   await assert.rejects(response.text(),e=>e.name==='TimeoutError');
   assert.equal(seen,1);
   console.log('PASS');
 }finally{clearInterval(keep);}
})().catch(e=>{console.error(e);process.exitCode=1});
"""
    got=subprocess.check_output(["node","-e",harness],text=True,timeout=10).strip()
    return got=="PASS",dict(response_body_timeout=True,post_count=1,timeout_ms=5000)
def stop_command():
    import ast,runpy
    path=root/"integration/worker/rvc_worker.py"
    src=path.read_text(encoding="utf-8")
    env=runpy.run_path(str(path))
    tree=ast.parse(src)
    fn=next(n for n in tree.body if isinstance(n,ast.FunctionDef) and n.name=="run")
    loop=next(n for n in ast.walk(fn) if isinstance(n,ast.While))
    stop=next(n for n in loop.body if isinstance(n,ast.If) and any(isinstance(x,ast.Break) for x in n.body))
    condition=compile(ast.Expression(stop.test),str(path),"eval")
    shared=bytearray(env["MAP_BYTES"])
    env["shared"]=shared
    write=env["write_value"]
    write(shared,env["COMMAND_OFFSET"],"I",env["COMMAND_STOP"])
    write(shared,8,"i",env["STATUS_READY"]) # inference completed after stop was requested
    got=eval(condition,env)
    write(shared,env["COMMAND_OFFSET"],"I",0)
    normal=eval(condition,env)
    return got and not normal and "writeAt<uint32_t>(ipc_->view, kCommandOffset, kCommandStop);" in worker,dict(late_ready_still_stops=got,normal_inference_stops=normal)
for id,fn,kind in [
    ("R11_control_response_timeout",control_timeout,"executed_production_javascript"),
    ("R12_worker_stop_race",stop_command,"executed_production_condition"),
    ("R01_stale_generation",stale,"compiled_condition"),
    ("R06_html_stalled",browser,"executed_production_javascript"),
    ("R07_stereo_peak",peak,"compiled_production_loop"),
    ("R09_original_status",original_status,"source_contract"),
    ("R10_shutdown_retry",shutdown,"compiled_conditions")]:
    probe(id,fn,kind)
report=pathlib.Path(sys.argv[1] if len(sys.argv)>1 else "regression-report/known-defects.json")
report.parent.mkdir(parents=True,exist_ok=True)
report.write_text(json.dumps({"results":results,"passed":sum(x["passed"] for x in results),"total":len(results),"limits":"Extracted source probes, not complete VST3, GPU, or Wave Link tests"},ensure_ascii=False,indent=2),encoding="utf-8")
sys.exit(0 if all(x["passed"] for x in results) else 1)
