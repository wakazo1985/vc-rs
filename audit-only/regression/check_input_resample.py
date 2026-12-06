"""Execute actual deployed worker input-resample statements on continuous signals.
CPU torchaudio numerical regression; not a neural model or GPU/Wave Link test.
"""
import ast
import math
import pathlib
import sys
from types import SimpleNamespace

import torch
from torchaudio.transforms import Resample

torch.set_num_threads(1)
path = pathlib.Path(sys.argv[1])
tree = ast.parse(path.read_text(encoding="utf-8"))
matches = []
for node in ast.walk(tree):
    if not isinstance(node, ast.FunctionDef) or node.name != "process":
        continue
    for i, stmt in enumerate(node.body):
        if not isinstance(stmt, ast.Assign):
            continue
        if len(stmt.targets) == 1 and isinstance(stmt.targets[0], ast.Name) and stmt.targets[0].id == "resample_input":
            matches.append(node.body[i - 1:i + 3])
assert len(matches) == 1, "production resampling section changed"
stmts = matches[0]
assert len(stmts) == 4
assert ast.unparse(stmts[-1]) == "self.input_wav_res[-self.block_frame_16k - 160:] = resampled", ast.unparse(stmts[-1])
code = compile(ast.Module(body=stmts, type_ignores=[]), str(path), "exec")
old_tree = ast.parse("self.input_wav_res[-self.block_frame_16k:] = resampled[-self.block_frame_16k:]")
legacy = compile(ast.fix_missing_locations(ast.Module(body=stmts[:-1]+old_tree.body,type_ignores=[])), "<retired regression control>", "exec")
freqs = (110, 137, 220, 330, 1000, 5000)
results = []
rate = 48000
for block_ms in (130, 200, 250):
    zc = rate // 100
    block = rate * block_ms // 1000
    b16 = block * 160 // zc
    hist = block * 8
    source = Resample(rate, 16000, dtype=torch.float32)
    def stream(signal, script):
        state = SimpleNamespace(block_frame=block, block_frame_16k=b16, zc=zc,
                                input_wav_res=torch.zeros(hist//3), resampler=source,
                                run_cuda_graph=lambda owner, name, fn, x: fn(x))
        for end in range(block, signal.numel()+1, block):
            tail = signal[max(0,end-hist):end]
            state.input_wav = torch.cat((torch.zeros(hist-tail.numel()),tail))
            exec(script, {"self": state})
        return state.input_wav_res
    for freq in freqs:
        x = torch.arange(hist, dtype=torch.float64) / rate
        signal = (0.2 * torch.sin(2*math.pi*freq*x + 0.31)).float()
        target = source(signal)
        got = stream(signal,code)
        bad = stream(signal,legacy)
        # Compare interior joins only: both streams lack future samples at final edge.
        indices = torch.cat([torch.arange(i-16,i+16) for i in range(b16,target.numel()-b16+1,b16)])
        error = (got[indices]-target[indices]).abs().max().item()
        before = (bad[indices]-target[indices]).abs().max().item()
        print("RESAMPLE_CONTINUITY",block_ms,freq,"legacy_max",before,"fixed_max",error,flush=True)
        assert error < 1e-5, (block_ms,freq,error)
        results.append((before,error))
assert any(before > 1e-4 for before,error in results), "regression control failed to reproduce"
print("RESAMPLE_CONTINUITY_PASS",len(results),flush=True)
