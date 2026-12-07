"""Build one relocatable VST3 bundle; verify every source/output entry."""
import hashlib,json,pathlib,sys,zipfile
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
retired_prefixes=("RVC/models/Russell/","RVC/models/Joyca/")
retired_sources=("RVC/RVCRealtimeVST/src/echo/Delay.cpp","RVC/RVCRealtimeVST/src/echo/Delay.h")
def retired(n):return n.startswith(retired_prefixes) or n in retired_sources
def target(n):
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
changed=["RVCRealtime.cpp","RVCRealtime.h","WorkerClient.cpp","WorkerClient.hpp","http/control_page.hpp","http/LocalControl.hpp"]
overrides={"RVC/RVCRealtimeVST/src/"+p:root/"integration/src"/p for p in changed}
overrides["README-JA.md"]=root/"integration/package/README-JA.md"
# Keep the embedded build configuration in sync with the binary latency policy.
config_entry="RVC/RVCRealtimeVST/config.h"
if config_entry in old:overrides[config_entry]=root/"integration/config.h"
overrides["RVC/RVCRealtimeVST/tools/vst2_smoke.cpp"]=root/"integration/tools/vst2_smoke.cpp"
# Synchronize the source copy when present in the verified baseline inventory.
worker_source=root/"integration/worker/rvc_worker.py"
worker_expected=metadata(worker_source.read_bytes())
source_worker_entry="RVC/RVCRealtimeVST/worker/rvc_worker.py"
if source_worker_entry in old:
    overrides[source_worker_entry]=worker_source
expected={}
out.parent.mkdir(parents=True,exist_ok=True)
with zipfile.ZipFile(base) as z,zipfile.ZipFile(update) as u:
    bi,ui=inventory(z),inventory(u)
    req(set(bi)==set(old),"base inventory mismatch")
    removed={n for n in bi if retired(n)}
    req(len(removed)==6 and set(retired_sources)<=removed,"unexpected retired model/source inventory")
    req(set(overrides)<=set(bi),"source overlay missing")
    # Validate the complete destination map before compressing gigabytes.
    mapped={name:target(name) for name in bi if not retired(name)}
    req(set(mapped)==set(bi)-removed,"destination map input mismatch")
    req(len({n.casefold() for n in mapped.values()})==len(mapped),"destination collision")
    req(len(mapped)==len(bi)-len(removed),"destination map count mismatch")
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
            if name in removed:continue
            dest=mapped[name]
            req(dest not in expected,"destination collision")
            if name in overrides:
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
        native_files=("NativeEffects.hpp","signalsmith-stretch.h","signalsmith-linear/stft.h","signalsmith-linear/fft.h","Signalsmith-Stretch-LICENSE.txt","Signalsmith-Linear-LICENSE.txt","mda-TalkBox-LICENSE.txt")
        for name in native_files:
            dest=resources+"RVC/RVCRealtimeVST/src/echo/"+name
            req(dest not in expected,"DSP source collision")
            data=(root/"integration/src/echo"/name).read_bytes()
            w.writestr(dest,data);expected[dest]=metadata(data)
        marker=resources+"portable-rvc.marker"
        data=b"RVCRealtime portable bundle v1\n"
        w.writestr(marker,data);expected[marker]=metadata(data)
with zipfile.ZipFile(out) as z:
    actual=inventory(z)
    req(set(actual)==set(expected),"final inventory mismatch")
    req(len(actual)==len(old)-len(removed)+5+len(native_files)+1==33935 and all(n.startswith(prefix) for n in actual),"wrong top-level layout")
    req(not any(resources+n in actual for n in retired_sources),"retired Delay implementation retained")
    req(not any(n.startswith(resources+"RVC/models/"+name+"/") for n in actual for name in ("Russell","Joyca","JamesEarlJones","WallE")),"retired model payload retained")
    required=[prefix+"Control.url",prefix+"README-JA.md",prefix+"Contents/x86_64-win/RVCRealtime.vst3",resources+"worker/rvc_worker.py",resources+"RVC/runtime/python.exe",resources+"RVC/infer/rtrvc.py",resources+"RVC/configs/config.py",marker]
    for name in ("Roo","D"):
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
