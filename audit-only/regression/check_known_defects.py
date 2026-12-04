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
    script=http.split("const state=document.getElementById('state');",1)[1].split("\n</script></html>",1)[0]
    script="const state=document.getElementById('state');"+script.replace("selectVoice();","await selectVoice();")
    harness=r"""
(async()=>{
const mockState={textContent:''};const document={getElementById:()=>mockState};const slot=1;
let polls=0,elapsed=0;const setTimeout=(fn,ms)=>{elapsed+=ms;fn();};
const Date={now:()=>elapsed};
const performance={now:()=>elapsed};
const fetch=async path=>path==='/select'?{status:202,headers:{get:()=>'1'}}:
{ok:true,json:async()=>{if(++polls>2000)throw Error('PROBE_LIMIT');return {command_id:'1',completed_id:'1',completed_result:'selected',selected:1,engine_enabled:true,terminal_error:false,worker_error:false,audio_callback_id:'0',output_slot:0,switching:true};}};
""" + script + r"""
console.log(JSON.stringify({polls,elapsed,state:state.textContent}));
})().catch(e=>{console.error(e);process.exit(2)});
"""
    result=json.loads(subprocess.check_output(["node","-e",harness],text=True,timeout=10))
    active_harness=harness.replace("audio_callback_id:\'0\',output_slot:0,switching:true","audio_callback_id:String(polls),output_slot:polls===700?1:0,switching:polls!==700")
    active=json.loads(subprocess.check_output(["node","-e",active_harness],text=True,timeout=10))
    return "音声処理の停止" in result["state"] and result["polls"]<=32 and active["state"]=="切替完了" and active["polls"]==700,dict(stalled=result,active_long_load=active)
def peak():
    body=capture(r"float inputPeak=0;(.*?)auto finishDiagnostics",cpp)
    # Compile the actual production peak-calculation loop with asymmetric input.
    code="#include <algorithm>\n#include <cmath>\n#include <iostream>\nint main(){float l[]={0.f},r[]={.8f};float* inputs[]={l,r};int nFrames=1;bool diagnose=true;auto NInChansConnected=[](){return 2;};float inputPeak=0;"+body+"std::cout<<inputPeak;}"
    got=float(compile_run(code))
    return abs(got-.4)<1e-5,dict(reported=got,expected=.4,left=0,right=.8)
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
for id,fn,kind in [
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
