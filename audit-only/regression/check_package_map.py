"""Execute production package map and inventory checks on the real baseline manifest
before downloading/recompressing the multi-gigabyte ZIP."""
import ast,json,pathlib,sys
src=pathlib.Path("audit-only/assemble_portable.py")
tree=ast.parse(src.read_text(encoding="utf-8"))
def assignment(node,name):
    return isinstance(node,ast.Assign) and any(isinstance(x,ast.Name) and x.id==name for x in node.targets)
def statement(body,name):
    return next(n for n in body if assignment(n,name))
defs=[n for n in tree.body if isinstance(n,ast.FunctionDef) and n.name in ("req","retired","target")]
defs.extend(statement(tree.body,n) for n in ("prefix","oldprefix","resources","retired_prefixes") if n!="resources")
defs.append(statement(tree.body,"resources"))
defs.append(statement(tree.body,"retired_sources"))
# The top-level "with" owns the source and destination inventory checks.
body=next(n.body for n in tree.body if isinstance(n,ast.With) and any(assignment(s,"mapped") for s in n.body))
start=body.index(statement(body,"removed"))
end=body.index(statement(body,"roots"))
nodes=body[start:end]
nodes=[n for n in nodes if not (isinstance(n,ast.Expr) and "source overlay missing" in ast.unparse(n))]
bi=json.loads(pathlib.Path(sys.argv[1]).read_text(encoding="utf-8"))["all_file_manifest"]
assert len(bi)==33928
scope={"bi":bi}
exec(compile(ast.Module(body=defs+nodes,type_ignores=[]),str(src),"exec"),scope)
assert len(scope["removed"])==6 and len(scope["mapped"])==33922
# A real case-insensitive destination collision must still fail.
bad=dict(bi)
key=next(n for n in bad if n.startswith("RVC/") and not scope["retired"](n))
bad[key.upper() if key.upper().startswith("RVC/") else "RVC/"+key[4:].upper()]=None
try:
    exec(compile(ast.Module(body=nodes,type_ignores=[]),str(src),"exec"),dict(scope,bi=bad))
except RuntimeError as e:
    assert str(e)=="destination collision",str(e)
else:
    raise AssertionError("collision was not rejected")
print("PACKAGE_MAP_PREFLIGHT_PASS",len(bi),len(scope["removed"]),len(scope["mapped"]),flush=True)
