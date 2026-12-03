"""Audit-only factorial test. Never alters product or inference implementation."""
import hashlib, json, math, os, platform, runpy, statistics, subprocess, sys, time
from pathlib import Path
manifest_path=Path(sys.argv[1]).resolve()
m=json.loads(manifest_path.read_text(encoding="utf-8-sig"))
params={"Roo":(12,0.0,0.5),"D":(15,1.0,0.25),"Russell":(-12,0.0,1.0),"Joyca":(-16,0.0,1.0)}
if len(sys.argv)==2:
    # Identical workload for every cell; independent processes for clean state.
    # Alternate order to reduce temporal confounding, then repeat in reverse.
    cells=[("reuse","default"),("fresh","default"),("no_reuse","default"),
           ("fresh","2"),("reuse","2"),("no_reuse","2"),
           ("no_reuse","4"),("reuse","4"),("fresh","4")]
    rows=[]
    for rep,order in enumerate((cells,list(reversed(cells)))):
        for mode,threads in order:
            groups=[[x["name"]] for x in m["models"]] if mode=="fresh" else [[x["name"] for x in m["models"]]]
            for group in groups:
                p=subprocess.run([sys.executable,str(Path(__file__).resolve()),str(manifest_path),mode,threads,*group],
                                 cwd=m["root"],capture_output=True,text=True,encoding="utf-8",errors="replace",
                                 env={**os.environ,"PYTHONUTF8":"1"})
                print(p.stdout,flush=True)
                if p.stderr: print(p.stderr,file=sys.stderr,flush=True)
                p.check_returncode()
                for line in p.stdout.splitlines():
                    if line.startswith("CAUSAL_CELL "):
                        r=json.loads(line[len("CAUSAL_CELL "):]);r["repeat"]=rep;rows.append(r)
    assert len(rows)==72
    summary=[]
    for name in params:
        for mode in ("reuse","no_reuse","fresh"):
            for threads in ("default","2","4"):
                rr=[r for r in rows if r["model"]==name and r["mode"]==mode and r["requested_threads"]==threads]
                assert len(rr)==2
                result=dict(model=name,mode=mode,requested_threads=threads,
                            actual_threads=[r["actual_threads"] for r in rr],
                            median_ms=statistics.mean(r["median_ms"] for r in rr),
                            repeats_ms=[r["median_ms"] for r in rr])
                summary.append(result)
                print("CAUSAL_SUMMARY "+json.dumps(result),flush=True)
    Path(m["output"]).write_text(json.dumps({"rows":rows,"summary":summary},indent=2),encoding="utf-8")
    print("CAUSAL_ISOLATION_COMPLETE",flush=True)
else:
    mode,requested,*names=sys.argv[2:]
    worker=Path(m["product"]).resolve()
    api=runpy.run_path(str(worker))
    sys.argv=[str(worker)]
    os.environ.setdefault("OPENBLAS_NUM_THREADS","1")
    os.environ.setdefault("OMP_NUM_THREADS","4")
    import numpy as np
    import torch
    import faiss
    # Test-only manipulation of the documented PyTorch thread control,
    # never a proposed product setting.
    if requested!="default": torch.set_num_threads(int(requested))
    print("CAUSAL_ENV "+json.dumps(dict(mode=mode,requested=requested,threads=torch.get_num_threads(),
          interop=torch.get_num_interop_threads(),faiss_threads=faiss.omp_get_max_threads(),
          cpu_count=os.cpu_count(),processor=platform.processor(),omp=os.environ.get("OMP_NUM_THREADS"),
          mkl=os.environ.get("MKL_NUM_THREADS"),openblas=os.environ.get("OPENBLAS_NUM_THREADS"),
          torch=torch.__version__,worker_sha256=hashlib.sha256(worker.read_bytes()).hexdigest())),flush=True)
    previous=None
    for name in names:
        item=next(x for x in m["models"] if x["name"]==name)
        pitch,index_rate,rms=params[name]
        cfg=dict(rvc_root=m["root"],model_path=item["pth"],index_path=item["index"],
                 sample_rate=48000,block_ms=130.0,crossfade_ms=80.0,extra_ms=2000.0,
                 pitch=pitch,formant=0.0,index_rate=index_rate,rms_mix=rms,threshold=-60.0,f0_method=0)
        old=previous
        engine=api["RVCStreamEngine"](cfg,previous=old if mode=="reuse" else None)
        engine.prewarm(cfg)
        previous=engine if mode=="reuse" else None
        hubert_reused=old is not None and old.rvc.model is engine.rvc.model
        if mode=="reuse" and old is not None: assert hubert_reused
        del old
        block=engine.block_frame
        assert block==6240
        elapsed=[]
        for k in range(21):
            phase=np.arange(k*block,(k+1)*block,dtype=np.float64)
            samples=(0.1*np.sin(2*np.pi*220*phase/48000)).astype(np.float32)
            t=time.perf_counter()
            audio=engine.process(samples,pitch,0.0,index_rate,rms,-60.0,0)
            elapsed.append((time.perf_counter()-t)*1000)
            assert len(audio)==block and np.isfinite(audio).all()
        timings=elapsed[1:]
        result=dict(mode=mode,model=name,requested_threads=requested,actual_threads=torch.get_num_threads(),
                    faiss_threads=faiss.omp_get_max_threads(),hubert_reused=hubert_reused,
                    first_call_ms=elapsed[0],median_ms=statistics.median(timings),
                    original_20_median_ms=statistics.median(elapsed[:20]),
                    p95_ms=sorted(timings)[18],max_ms=max(timings),over_budget=sum(t>130 for t in timings),
                    count=len(timings))
        print("CAUSAL_CELL "+json.dumps(result),flush=True)
        del engine
