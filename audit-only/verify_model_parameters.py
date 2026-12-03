# Audit only: use exact candidate RVCStreamEngine and real model files.
import json
import os
from pathlib import Path
import runpy
import sys
import tempfile
from unittest.mock import patch
import numpy as np
import torch

root = Path.cwd().resolve()
worker = root / "RVCRealtimeVST" / "worker" / "rvc_worker.py"
records = []
for log in (Path(tempfile.gettempdir()) / "RVCRealtime" / "logs").glob("*.process.log"):
    for line in log.read_text(encoding="utf-8", errors="replace").splitlines():
        if line.startswith(("LAST_RVC_START ", "LAST_RVC_RELOAD ")):
            records.append(json.loads(line.split(" ", 1)[1]))
d = next(r for r in records if Path(r["model"]).name == "D.pth")
sys.argv = [str(worker)]
ns = runpy.run_path(str(worker))
cfg = {
    "rvc_root": str(root), "model_path": d["model"], "index_path": d["index"],
    "sample_rate": 48000, "block_ms": 130, "crossfade_ms": 80, "extra_ms": 2000,
    "pitch": 15, "formant": 0.0, "index_rate": 1.0, "rms_mix": 0.25,
    "threshold": -60.0, "f0_method": 0,
}
engine = ns["RVCStreamEngine"](cfg)
assert engine.rvc.f0_up_key == 15 and engine.rvc.index_rate == 1.0
assert hasattr(engine.rvc, "index") and engine.rvc.index.ntotal >= 8
assert engine.rvc.index.d == (256 if engine.rvc.version == "v1" else 768)
assert engine.rvc.big_npy.shape == (engine.rvc.index.ntotal, engine.rvc.index.d)
index = engine.rvc.index
print("INDEX_INIT_PASS", index.ntotal, index.d, flush=True)
for method, name, formant in [(0, "rmvpe", 0.0), (1, "fcpe", 1.0), (2, "pm", -1.0)]:
    settings = dict(cfg, f0_method=method, formant=formant)
    original = engine.process
    outputs = []
    def capture(*args):
        result = original(*args)
        outputs.append(result)
        return result
    with patch.object(engine, "process", side_effect=capture) as process, patch.object(engine.rvc, "get_f0", wraps=engine.rvc.get_f0) as f0:
        engine.prewarm(settings)
        assert process.call_count == 1
        assert process.call_args.args[1:] == (15.0, formant, 1.0, 0.25, -60.0, method)
        assert f0.call_count >= 1 and f0.call_args.args[2] == name
    assert engine.rvc.index is index
    assert len(outputs) == 1 and outputs[0].shape == (engine.block_frame,)
    assert np.isfinite(outputs[0]).all()
    assert engine.input_wav.count_nonzero().item() == 0
    assert engine.input_wav_res.count_nonzero().item() == 0
    assert engine.sola_buffer.count_nonzero().item() == 0
    if name in ("rmvpe", "fcpe"):
        assert hasattr(engine.rvc, "model_" + name)
    print("SELECTED_PREWARM_PASS", name, "formant", formant, "index", engine.rvc.index_rate, flush=True)

from tools.cuda_graph import get_cuda_graph_stats
for owner in (engine.rvc.model, engine.rvc.net_g, engine.resampler):
    stats = get_cuda_graph_stats(owner)
    if torch.device(engine.config.device).type == "cpu":
        assert stats["entries"] == 0 and stats["captures"] == 0
print("GRAPH_STATUS", engine.config.device, "cuda_available", torch.cuda.is_available(), "stats", get_cuda_graph_stats(engine.rvc.net_g), flush=True)
