"""Build one relocatable VST3 bundle; verify every source/output entry."""
import hashlib,json,pathlib,sys,zipfile,urllib.request,tempfile
base,update,manifest,out=map(pathlib.Path,sys.argv[1:])
root=pathlib.Path.cwd()
prefix="RVCRealtime.vst3/"
oldprefix="VST3/RVCRealtime.vst3/"
resources=prefix+"Contents/Resources/"
basehash="c72791b05008525b5a755f0827a9ac695cae6d5b978fe418ac3376cb58a9877e"
def req(ok,msg):
    if not ok:raise RuntimeError(msg)
def digest(p):
    with p.open("rb") as f:return hashlib.file_digest(f,"sha256").hexdigest()
def metadata(b):return dict(sha256=hashlib.sha256(b).hexdigest(),bytes=len(b))
def inventory(z):
    d={}
    folded=set()
    for i in z.infolist():
        if i.is_dir():continue
        n=i.filename;p=pathlib.PurePosixPath(n)
        req(n.casefold() not in folded and not p.is_absolute() and ".." not in p.parts and "\\" not in n and ":" not in n,"invalid member "+n)
        folded.add(n.casefold());d[n]=i
    return d
model_specs={
    "Russell":("JamesEarlJones","Homiebear/JamesEarlJones_445e_14240s","JamesEarlJones_445e_14240s.zip"),
    "Joyca":("WallE","Homiebear/Wall-E","WallE.zip"),
}
def get_models(folder):
    result={}
    for old_name,(new_name,repo_id,filename) in model_specs.items():
        api="https://huggingface.co/api/models/"+repo_id+"?blobs=true"
        with urllib.request.urlopen(api,timeout=90) as response: info=json.load(response)
        revision=info["sha"]
        member=next(x for x in info["siblings"] if x["rfilename"]==filename)
        expected_hash=member["lfs"]["sha256"]
        archive=folder/filename
        url="https://huggingface.co/"+repo_id+"/resolve/"+revision+"/"+filename
        with urllib.request.urlopen(url,timeout=120) as response, archive.open("wb") as output:
            while chunk:=response.read(1024*1024): output.write(chunk)
        req(digest(archive)==expected_hash,"model archive hash mismatch: "+new_name)
        with zipfile.ZipFile(archive) as mz:
            entries=inventory(mz)
            for suffix in ("pth","index"):
                choices=[x for x in entries if x.lower().endswith("."+suffix) and not pathlib.PurePosixPath(x).name.startswith(("G_","D_","trained_"))]
                req(len(choices)==1,"ambiguous "+new_name+" "+suffix+": "+str(choices))
                data=mz.read(choices[0])
                req(len(data)>1024,"invalid model member: "+choices[0])
                result["RVC/models/"+old_name+"/model."+suffix]=data
                print("MODEL_VERIFIED",new_name,suffix,metadata(data),revision,flush=True)
    return result
def target(n):
    for old_name,(new_name,_,__) in model_specs.items():
        if n.startswith("RVC/models/"+old_name+"/"):
            return resources+n.replace("RVC/models/"+old_name+"/","RVC/models/"+new_name+"/",1)
    if n.startswith(oldprefix):return prefix+n[len(oldprefix):]
    if n.startswith("RVC/"):return resources+n
    if n.startswith("Licenses/"):return prefix+n
    if n in ("README-JA.md","Control.url"):return prefix+n
    raise RuntimeError("Unknown root entry: "+n)
req(digest(base)==basehash,"wrong baseline")
req(digest(update)==pathlib.Path(str(update)+".sha256").read_text(encoding="ascii").split()[0],"wrong compiled bundle")
report=json.loads(manifest.read_text(encoding="utf-8"))
req(report["inner_sha256"]==basehash,"wrong report")
old=report["all_file_manifest"]
req(len(old)==33928,"wrong baseline inventory")
changed=["RVCRealtime.cpp","RVCRealtime.h","WorkerClient.cpp","WorkerClient.hpp","http/control_page.hpp","http/LocalControl.hpp","echo/Delay.cpp","echo/Delay.h"]
overrides={"RVC/RVCRealtimeVST/src/"+p:root/"integration/src"/p for p in changed}
overrides["README-JA.md"]=root/"integration/package/README-JA.md"
overrides["RVC/RVCRealtimeVST/tools/vst2_smoke.cpp"]=root/"integration/tools/vst2_smoke.cpp"
# Synchronize the source copy when present in the verified baseline inventory.
worker_source=root/"integration/worker/rvc_worker.py"
worker_expected=metadata(worker_source.read_bytes())
source_worker_entry="RVC/RVCRealtimeVST/worker/rvc_worker.py"
if source_worker_entry in old:
    overrides[source_worker_entry]=worker_source
expected={}
with tempfile.TemporaryDirectory() as d: model_replacements=get_models(pathlib.Path(d))
out.parent.mkdir(parents=True,exist_ok=True)
with zipfile.ZipFile(base) as z,zipfile.ZipFile(update) as u:
    bi,ui=inventory(z),inventory(u)
    req(set(bi)==set(old),"base inventory mismatch")
    req(set(model_replacements)<=set(bi),"old model entries missing")
    for old_name in model_specs:
        req({n for n in bi if n.startswith("RVC/models/"+old_name+"/")}=={n for n in model_replacements if n.startswith("RVC/models/"+old_name+"/")},"unexpected old model payload")
    req(set(overrides)<=set(bi),"source overlay missing")
    # Validate the complete destination map before compressing gigabytes.
    mapped={name:target(name) for name in bi}
    req(len({n.casefold() for n in mapped.values()})==len(bi),"destination collision")
    roots=sorted({n.split("/")[0] for n in bi})
    print("SOURCE_ROOTS",roots,"MAPPED",len(mapped),flush=True)
    req(any(n.startswith("Licenses/") for n in bi),"license inventory missing")
    replacements={oldprefix+n[len(prefix):]:i for n,i in ui.items() if n.startswith(prefix)}
    req(len(replacements)==len(ui) and set(replacements)=={n for n in bi if n.startswith(oldprefix)},"bundle inventory changed")
    binary=oldprefix+"Contents/x86_64-win/RVCRealtime.vst3"
    worker=oldprefix+"Contents/Resources/worker/rvc_worker.py"
    req(metadata(u.read(replacements[binary]))!=old[binary] and u.read(replacements[binary])[:2]==b"MZ","new DLL missing")
    # The worker is an intentional candidate overlay, not immutable upstream inference.
    req(metadata(u.read(replacements[worker]))==worker_expected,"compiled worker differs from candidate source")
    print("CANDIDATE_WORKER_VERIFIED",worker_expected,flush=True)
    with zipfile.ZipFile(out,"w",compression=zipfile.ZIP_DEFLATED,compresslevel=6,allowZip64=True) as w:
        for i,(name,info) in enumerate(bi.items(),1):
            dest=mapped[name]
            req(dest not in expected,"destination collision")
            if name in model_replacements:
                data=model_replacements[name]
                req(metadata(data)!=old[name],"old model data retained: "+name)
                w.writestr(dest,data);expected[dest]=metadata(data)
            elif name in overrides:
                data=overrides[name].read_bytes()
                w.writestr(dest,data);expected[dest]=metadata(data)
            else:
                src,entry=(u,replacements[name]) if name in replacements else (z,info)
                h=hashlib.sha256();size=0
                with src.open(entry) as f,w.open(dest,"w",force_zip64=entry.file_size>=2**31) as g:
                    for chunk in iter(lambda:f.read(1024*1024),b""):
                        h.update(chunk);size+=len(chunk);g.write(chunk)
                m=dict(sha256=h.hexdigest(),bytes=size)
                if name not in replacements:req(m==old[name],"original payload changed: "+name)
                expected[dest]=m
            if i%5000==0:print("PACKED",i,flush=True)
        for name in ("original","child","girl","male","robot"):
            dest=prefix+name+".html"
            req(dest not in expected,"HTML destination collision")
            data=(root/"integration/package/html"/(name+".html")).read_bytes()
            w.writestr(dest,data);expected[dest]=metadata(data)
        marker=resources+"portable-rvc.marker"
        data=b"RVCRealtime portable bundle v1\n"
        w.writestr(marker,data);expected[marker]=metadata(data)
with zipfile.ZipFile(out) as z:
    actual=inventory(z)
    req(set(actual)==set(expected),"final inventory mismatch")
    req(len(actual)==33934 and all(n.startswith(prefix) for n in actual),"wrong top-level layout")
    required=[prefix+"Control.url",prefix+"README-JA.md",prefix+"Contents/x86_64-win/RVCRealtime.vst3",resources+"worker/rvc_worker.py",resources+"RVC/runtime/python.exe",resources+"RVC/infer/rtrvc.py",resources+"RVC/configs/config.py",marker]
    for name in ("Roo","D","JamesEarlJones","WallE"):
        for suffix in ("pth","index"):required.append(resources+"RVC/models/"+name+"/model."+suffix)
    required.extend(prefix+name+".html" for name in ("original","child","girl","male","robot"))
    req(set(required)<=set(actual),"required portable content missing")
    req(expected[resources+"worker/rvc_worker.py"]==worker_expected,"packaged worker differs from candidate source")
    if source_worker_entry in old:
        req(expected[target(source_worker_entry)]==worker_expected,"packaged source worker differs from candidate source")
    req(all(target(n) in actual for n in old if n.startswith("Licenses/")),"license files lost")
    for i,(n,entry) in enumerate(actual.items(),1):
        with z.open(entry) as f:m=dict(sha256=hashlib.file_digest(f,"sha256").hexdigest(),bytes=entry.file_size)
        req(m==expected[n],"packed bytes differ: "+n)
        if i%5000==0:print("VERIFIED",i,flush=True)
    longest=max(actual,key=len)
sha=digest(out)
pathlib.Path(str(out)+".sha256").write_text(sha+"  "+out.name+"\n",encoding="ascii")
(out.parent/"portable-audit.json").write_text(json.dumps(dict(sha256=sha,files=len(expected),max_relative_path_chars=len(longest),longest_path=longest,manifest=expected),ensure_ascii=False,indent=2),encoding="utf-8")
print("PORTABLE_PACKAGE_PASS",len(expected),out.stat().st_size,sha,"max_relative_path_chars",len(longest),flush=True)
