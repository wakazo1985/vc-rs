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
    return {n.name: ast.dump(n, include_attributes=False) for n in cls.body if isinstance(n, ast.FunctionDef)}
for name in ("process", "prewarm"):
    assert functions(original)[name] == functions(candidate)[name], name + " changed"
print("Official RVC process and prewarm AST identical")
