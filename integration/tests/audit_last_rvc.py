import ast
import pathlib
import subprocess
import sys

root = pathlib.Path(sys.argv[1])
rel = "RVCRealtimeVST/worker/rvc_worker.py"
original = subprocess.check_output(["git", "show", "HEAD:" + rel], cwd=root).decode("utf-8")
candidate = (root / rel).read_text(encoding="utf-8")
def functions(src):
    tree = ast.parse(src)
    cls = next(n for n in tree.body if isinstance(n, ast.ClassDef) and n.name == "RVCStreamEngine")
    return {n.name: n for n in cls.body if isinstance(n, ast.FunctionDef)}
def dump(node):
    return ast.dump(node, include_attributes=False)
old = functions(original)
new = functions(candidate)
# One explicit deviation is copied from the same pinned official GUI.
# Require the GUI expression to exist, and normalize only that assignment.
gui = ast.parse(subprocess.check_output(["git", "show", "HEAD:realtime_gui.py"], cwd=root).decode("utf-8"))
target = ast.parse("self.input_wav_res[-self.block_frame_16k - 160:] = resampled").body[0].targets[0]
assert any(isinstance(n, ast.Assign) and any(dump(t)==dump(target) for t in n.targets) for n in ast.walk(gui)), "Official GUI overlap assignment missing"
prior = ast.parse("self.input_wav_res[-self.block_frame_16k:] = resampled[-self.block_frame_16k:]").body[0]
replacement = ast.parse("self.input_wav_res[-self.block_frame_16k - 160:] = resampled").body[0]
matches=[i for i,n in enumerate(old["process"].body) if dump(n)==dump(prior)]
assert len(matches)==1,"Official VST assignment changed"
old["process"].body[matches[0]]=replacement
if dump(old["process"]) != dump(new["process"]):
    raise SystemExit("Unexpected inference AST difference")
# Only allow the explicit config argument and parameter forwarding to the
# existing official prewarm call. All probe/reset/synchronization operations
# must match the official AST.
expected = ast.parse('self.process(probe.cpu().numpy(), float(cfg["pitch"]), float(cfg["formant"]), float(cfg["index_rate"]), float(cfg["rms_mix"]), float(cfg["threshold"]), int(cfg["f0_method"]))').body[0]
prewarm = new["prewarm"]
calls = [i for i, node in enumerate(prewarm.body) if dump(node) == dump(expected)]
if len(calls) != 1:
    raise SystemExit("prewarm forwarding changed")
if len(prewarm.args.args) != 2 or prewarm.args.args[1].arg != "cfg":
    raise SystemExit("prewarm signature changed")
prewarm.args = old["prewarm"].args
prewarm.body[calls[0]] = old["prewarm"].body[calls[0]]
if dump(prewarm) != dump(old["prewarm"]):
    raise SystemExit("prewarm arithmetic or lifecycle changed")
print("OFFICIAL_PROCESS_AST_PASS: only pinned official GUI overlap substitution and explicit prewarm parameter forwarding")
