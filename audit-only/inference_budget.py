"""Audit only: time the exact pinned product RVCStreamEngine, without changing DSP."""
import json
import math
import os
from pathlib import Path
import runpy
import statistics
import sys
import time

manifest = json.loads(Path(sys.argv[1]).read_text(encoding="utf-8-sig"))
root = Path(manifest["root"]).resolve()
worker = Path(manifest["worker"]).resolve()
api = runpy.run_path(str(worker))
sys.argv = [str(worker)]
# The product sets these defaults before importing NumPy/PyTorch.
os.environ.setdefault("OPENBLAS_NUM_THREADS", "1")
os.environ.setdefault("OMP_NUM_THREADS", "4")
import numpy as np
import torch

assert torch.__version__ == "2.7.1+cu128", torch.__version__
assert torch.cuda.is_available(), "CUDA is unavailable"
print("GPU_PROFILE " + json.dumps({"name":torch.cuda.get_device_name(0),"capability":torch.cuda.get_device_capability(0)}), flush=True)

print("AUDIT_DEVICE " + json.dumps({"torch": torch.__version__,
    "cuda_available": torch.cuda.is_available(),
    "cuda": torch.version.cuda,
    "device_count": torch.cuda.device_count()}), flush=True)
params = {"Roo": (12,0.0,0.5), "D": (15,1.0,0.25),
          "Russell": (-12,0.0,1.0), "Joyca": (-16,0.0,1.0)}
previous = None
results = []
for item in manifest["models"]:
    pitch, index_rate, rms = params[item["name"]]
    cfg = dict(rvc_root=str(root), model_path=item["pth"], index_path=item["index"],
               sample_rate=48000, block_ms=130.0, crossfade_ms=80.0, extra_ms=2000.0,
               pitch=pitch, formant=0.0, index_rate=index_rate, rms_mix=rms,
               threshold=-60.0, f0_method=0)
    t = time.perf_counter()
    engine = api["RVCStreamEngine"](cfg, previous=previous)
    assert torch.device(engine.config.device).type == "cuda", engine.config.device
    engine.prewarm(cfg)
    load_ms = (time.perf_counter()-t)*1000
    previous = engine
    block = engine.block_frame
    budget = block*1000/cfg["sample_rate"]
    assert block == 6240 and budget == 130.0
    elapsed = []
    for k in range(20):
        # Same deterministic 220Hz test signal as existing VST regression.
        phase = np.arange(k*block,(k+1)*block,dtype=np.float64)
        samples = (0.1*np.sin(2*np.pi*220*phase/cfg["sample_rate"])).astype(np.float32)
        start = time.perf_counter()
        audio = engine.process(samples,pitch,0.0,index_rate,rms,-60.0,0)
        elapsed.append((time.perf_counter()-start)*1000)
        assert len(audio) == block and np.isfinite(audio).all()
    ordered = sorted(elapsed)
    result = dict(model=item["name"], device=str(engine.config.device),
                  budget_ms=budget, load_ms=load_ms, count=len(elapsed),
                  median_ms=statistics.median(elapsed),
                  p95_ms=ordered[math.ceil(.95*len(ordered))-1],
                  max_ms=max(elapsed), over_budget=sum(x>budget for x in elapsed),
                  total_ms=sum(elapsed),
                  realtime_factor=sum(elapsed)/(len(elapsed)*budget))
    results.append(result)
    print("INFERENCE_BUDGET "+json.dumps(result),flush=True)
Path(manifest["output"]).write_text(json.dumps(results,indent=2),encoding="utf-8")
# A successful measurement is not a claim of meeting the realtime budget.
print("INFERENCE_BUDGET_MEASUREMENT_COMPLETE",flush=True)
if any(row["over_budget"] for row in results):
    raise SystemExit("GPU_INFERENCE_DEADLINE_FAIL")
print("GPU_INFERENCE_DEADLINE_PASS (not VST audio continuity)", flush=True)
