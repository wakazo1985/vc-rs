"""Mirror the already-qualified full distribution, without rebuilding or changing it."""
import hashlib,json,pathlib,shutil,sys,zipfile
expected_zip_sha="a94f7a77d97260d1cfce7b6e58eb450c875cd4d398b5bffe5bb73588df30d1b3"
def digest(file):
    with open(file,"rb") as f:return hashlib.file_digest(f,"sha256").hexdigest()
def only_zip(folder):
    files=[p for p in pathlib.Path(folder).rglob("*") if p.is_file()]
    assert len(files)==1, files[:20]
    return files[0]
audit=json.loads(pathlib.Path("audit/portable-audit.json").read_text(encoding="utf-8"))
assert audit["sha256"]==expected_zip_sha
manifest=audit["manifest"]
assert len(manifest)==33936
def verify_zip(p,extract=False):
    with zipfile.ZipFile(p) as z:
        members=[i for i in z.infolist() if not i.is_dir()]
        assert len(members)==len(manifest)
        assert set(i.filename for i in members)==set(manifest)
        for i,entry in enumerate(members):
            name=entry.filename
            assert name.startswith("RVCRealtime.vst3/") and ".." not in pathlib.PurePosixPath(name).parts
            with z.open(entry) as f:
                actual=hashlib.file_digest(f,"sha256").hexdigest()
            assert manifest[name]=={"sha256":actual,"bytes":entry.file_size},name
            if extract:z.extract(entry,"stage")
            if i%5000==0:print("VERIFIED",i,flush=True)
    print("FULL_MIRROR_PASS",len(manifest),p.stat().st_size,digest(p),flush=True)
mode=sys.argv[1]
if mode=="extract":
    p=only_zip("original")
    assert digest(p)==expected_zip_sha
    verify_zip(p,True)
    shutil.rmtree("original")
elif mode=="cleanup":
    shutil.rmtree("stage")
elif mode=="verify":
    verify_zip(only_zip("roundtrip"))
else:
    raise ValueError(mode)
