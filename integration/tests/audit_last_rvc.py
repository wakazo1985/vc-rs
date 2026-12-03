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
if dump(old["process"]) != dump(new["process"]):
    raise SystemExit("process changed")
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
print("Official RVC process AST identical; prewarm differs only by selected parameter forwarding")
