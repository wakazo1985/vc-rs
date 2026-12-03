"""Official vs product: same runner, same files, independent fresh processes."""
import ast
import hashlib
import json
import math
import os
from pathlib import Path
import runpy
import statistics
import subprocess
import sys
import time

manifest_path=Path(sys.argv[1]).resolve()
manifest=json.loads(manifest_path.read_text(encoding="utf-8-sig"))
params={"Roo":(12,0.0,0.5),"D":(15,1.0,0.25),"Russell":(-12,0.0,1.0),"Joyca":(-16,0.0,1.0)}

def process_ast(path):
    cls=next(n for n in ast.parse(Path(path).read_text(encoding="utf-8")).body
             if isinstance(n,ast.ClassDef) and n.name=="RVCStreamEngine")
    return ast.dump(next(n for n in cls.body if isinstance(n,ast.FunctionDef) and n.name=="process"),include_attributes=False)

if len(sys.argv)==2:
    assert process_ast(manifest["official"])==process_ast(manifest["product"])
    print("PROCESS_AST_EXACT_MATCH",flush=True)
    for variant in ("official","product"):
        print("WORKER_SHA256",variant,hashlib.sha256(Path(manifest[variant]).read_bytes()).hexdigest(),flush=True)
    results=[]
    for i,item in enumerate(manifest["models"]):
        # Alternate order by model to avoid always favoring the second run.
        order=("official","product") if i%2==0 else ("product","official")
        paired={}
        for variant in order:
            out=subprocess.run([sys.executable,str(Path(__file__).resolve()),str(manifest_path),variant,item["name"]],
                               cwd=manifest["root"],check=True,capture_output=True,text=True,encoding="utf-8",errors="replace",
                               env={**os.environ,"PYTHONUTF8":"1"})
            print(out.stdout,flush=True)
            if out.stderr: print(out.stderr,file=sys.stderr,flush=True)
            result=json.loads(next(s[len("SAME_RUNNER_RESULT "):] for s in out.stdout.splitlines() if s.startswith("SAME_RUNNER_RESULT ")))
            paired[variant]=result
        a,b=paired["official"],paired["product"]
        assert a["device"]==b["device"] and a["torch"]==b["torch"] and a["threads"]==b["threads"]
        comparison=dict(model=item["name"],official=a,product=b,
                        median_delta_ms=b["median_ms"]-a["median_ms"],
                        median_ratio=b["median_ms"]/a["median_ms"])
        print("OFFICIAL_COMPARISON "+json.dumps(comparison),flush=True)
        results.append(comparison)
    Path(manifest["output"]).write_text(json.dumps(results,indent=2),encoding="utf-8")
    print("OFFICIAL_COMPARISON_COMPLETE",flush=True)
else:
    variant,name=sys.argv[2:4]
    item=next(x for x in manifest["models"] if x["name"]==name)
    pitch,index_rate,rms=params[name]
    worker=Path(manifest[variant]).resolve()
    api=runpy.run_path(str(worker))
    sys.argv=[str(worker)]
    os.environ.setdefault("OPENBLAS_NUM_THREADS","1")
    os.environ.setdefault("OMP_NUM_THREADS","4")
    import numpy as np
    import torch
    cfg=dict(rvc_root=manifest["root"],model_path=item["pth"],index_path=item["index"],
             sample_rate=48000,block_ms=130.0,crossfade_ms=80.0,extra_ms=2000.0,
             pitch=pitch,formant=0.0,index_rate=index_rate,rms_mix=rms,threshold=-60.0,f0_method=0)
    start=time.perf_counter()
    engine=api["RVCStreamEngine"](cfg)
    if variant=="official": engine.prewarm()
    else: engine.prewarm(cfg)
    load_ms=(time.perf_counter()-start)*1000
    block=engine.block_frame
    assert block==6240 and engine.sample_rate==48000
    times=[]
    for k in range(21):
        phase=np.arange(k*block,(k+1)*block,dtype=np.float64)
        samples=(0.1*np.sin(2*np.pi*220*phase/48000)).astype(np.float32)
        t=time.perf_counter()
        audio=engine.process(samples,pitch,0.0,index_rate,rms,-60.0,0)
        times.append((time.perf_counter()-t)*1000)
        assert len(audio)==block and np.isfinite(audio).all()
    first=times[0]
    elapsed=times[1:]
    ordered=sorted(elapsed)
    result=dict(variant=variant,model=name,device=str(engine.config.device),torch=torch.__version__,
                threads=torch.get_num_threads(),load_ms=load_ms,first_call_ms=first,
                count=len(elapsed),budget_ms=130,median_ms=statistics.median(elapsed),
                p95_ms=ordered[math.ceil(.95*len(ordered))-1],max_ms=max(elapsed),
                over_budget=sum(x>130 for x in elapsed),realtime_factor=sum(elapsed)/(len(elapsed)*130))
    print("SAME_RUNNER_RESULT "+json.dumps(result),flush=True)
