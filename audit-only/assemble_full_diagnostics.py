"""Reassemble only the audited overlay and validated VST3; compare every archived byte to the Stage17 manifest."""
import hashlib
import json
import pathlib
import shutil
import sys
import zipfile
root=pathlib.Path.cwd()
base,update,manifest_file,out=map(pathlib.Path,sys.argv[1:])
def require(ok,msg):
    if not ok: raise RuntimeError(msg)
def digest_file(p):
    with p.open("rb") as f: return hashlib.file_digest(f,"sha256").hexdigest()
def sidecar(p):
    return pathlib.Path(str(p)+".sha256").read_text(encoding="ascii").split()[0].lower()
base_hash="312022ee0088f02a2b2f43669b07b46621f991ba7e230b3596728f8d7de59459"
require(digest_file(base)==sidecar(base)==base_hash,"Original distribution SHA256 mismatch")
require(digest_file(update)==sidecar(update),"Update ZIP SHA256 mismatch")
report=json.loads(manifest_file.read_text(encoding="utf-8"))
require(report["inner_sha256"]==base_hash,"Wrong Stage17 report")
old=report["all_file_manifest"]
require(len(old)==33928,"Wrong original file count")
def inventory(z):
    files=[i for i in z.infolist() if not i.is_dir()]
    names=[i.filename for i in files]
    require(len(names)==len(set(n.casefold() for n in names)),"Duplicate or colliding archive member")
    for n in names:
        p=pathlib.PurePosixPath(n)
        require(not p.is_absolute() and ".." not in p.parts and "\\" not in n and ":" not in n,"Unsafe archive member: "+n)
    return {i.filename:i for i in files}
prefix="VST3/RVCRealtime.vst3/"
changed_src=["HotkeyState.hpp","RVCRealtime.cpp","RVCRealtime.h","WorkerClient.cpp","WorkerClient.hpp","http/LocalControl.hpp","http/control_page.hpp"]
overlay={"RVC/RVCRealtimeVST/src/"+p:root/"integration/src"/p for p in changed_src}
overlay["README-JA.md"]=root/"integration/package/README-JA.md"
require(set(overlay)<=set(old),"Missing original source")
def copy_hash(src,dst):
    h=hashlib.sha256()
    total=0
    for data in iter(lambda:src.read(1024*1024),b""):
        h.update(data)
        dst.write(data)
        total+=len(data)
    return {"sha256":h.hexdigest(),"bytes":total}
def expected_entry(data):
    return {"sha256":hashlib.sha256(data).hexdigest(),"bytes":len(data)}
expected={}
with zipfile.ZipFile(base) as z, zipfile.ZipFile(update) as u:
    bi,ui=inventory(z),inventory(u)
    require(set(bi)==set(old),"Original file inventory differs")
    require(all(n.startswith("RVCRealtime.vst3/") for n in ui),"Unexpected update layout")
    replacements={"VST3/"+n:i for n,i in ui.items()}
    require(set(replacements)=={n for n in bi if n.startswith(prefix)},"VST3 member set differs; inspect before changing package")
    worker=prefix+"Contents/Resources/worker/rvc_worker.py"
    binary=prefix+"Contents/x86_64-win/RVCRealtime.vst3"
    require(worker in replacements and binary in replacements,"Missing VST3 payload")
    require(u.read(replacements[worker])==(root/"integration/worker/rvc_worker.py").read_bytes() or expected_entry(u.read(replacements[worker]))==old[worker],"Worker differs")
    require(u.read(replacements[binary])[:2]==b"MZ","Invalid VST3 binary")
    require(expected_entry(u.read(replacements[binary]))!=old[binary],"Update binary is old")
    print("PACKAGING",len(bi),"files; replace",len(replacements),"bundle files and",len(overlay),"source/docs",flush=True)
    with zipfile.ZipFile(out,"w",compression=zipfile.ZIP_DEFLATED,compresslevel=6,allowZip64=True) as w:
        for index,(name,info) in enumerate(bi.items(),1):
            if name in overlay:
                data=overlay[name].read_bytes()
                w.writestr(name,data)
                expected[name]=expected_entry(data)
            else:
                source,entry=(u,replacements[name]) if name in replacements else (z,info)
                with source.open(entry) as f,w.open(name,"w",force_zip64=entry.file_size>=2**31) as g:
                    value=copy_hash(f,g)
                if name not in replacements: require(value==old[name],"Original payload differs: "+name)
                expected[name]=value
            if index%5000==0: print("PACKED",index,flush=True)
print("PACKED",len(expected),flush=True)
require(set(expected)==set(old),"Final inventory differs")
with zipfile.ZipFile(out) as z:
    zi=inventory(z)
    require(set(zi)==set(expected),"Final ZIP entries differ")
    for index,(name,info) in enumerate(zi.items(),1):
        with z.open(info) as f:
            value={"sha256":hashlib.file_digest(f,"sha256").hexdigest(),"bytes":info.file_size}
        require(value==expected[name],"Final ZIP payload mismatch: "+name)
        if index%5000==0: print("VERIFIED",index,flush=True)
    require(z.read("Control.url")== (root/"integration/package/Control.url").read_bytes() or expected_entry(z.read("Control.url"))==old["Control.url"],"Control URL mismatch")
changes=sorted(n for n in expected if expected[n]!=old[n])
allowed=set(overlay)|set(replacements)
require(set(changes)<=allowed,"Unexpected payload changes")
require(binary in changes,"Updated VST3 absent")
digest=digest_file(out)
pathlib.Path(str(out)+".sha256").write_text(digest+"  "+out.name+"\n",encoding="ascii")
audit={"inner_sha256":digest,"base_sha256":base_hash,"update_sha256":digest_file(update),"zip_files":len(expected),"changed_files":changes,"unchanged_files":len(expected)-len(changes),"all_file_manifest":expected,"gpu_audio_test":"not performed"}
(out.parent/"full-package-audit.json").write_text(json.dumps(audit,ensure_ascii=False,indent=2),encoding="utf-8")
print("FULL_PACKAGE_PASS",out.stat().st_size,digest,"changed",len(changes),"unchanged",audit["unchanged_files"],flush=True)
