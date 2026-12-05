import concurrent.futures, hashlib, io, json, pathlib, pickletools, re, tempfile, urllib.request, zipfile

MODELS={
    "Roo":("VofVoices/roo-nikita-hopkins-winnie-the-pooh-RVC-v2",None),
    "JamesEarlJones":("Homiebear/JamesEarlJones_445e_14240s","JamesEarlJones_445e_14240s.zip"),
    "WallE":("Homiebear/Wall-E","WallE.zip"),
}
def fetch(url):
    return urllib.request.urlopen(url, timeout=90)
def inspect(item):
    name,(repo,filename)=item
    with fetch("https://huggingface.co/api/models/"+repo+"?blobs=true") as f:
        info=json.load(f)
    files=info.get("siblings",[])
    print("ORIGINAL_REPO",name,info["sha"],json.dumps([x["rfilename"] for x in files]),flush=True)
    if filename is None:
        candidates=[x["rfilename"] for x in files if x["rfilename"].lower().endswith(".zip")]
        if len(candidates)!=1: raise RuntimeError("ambiguous archive: "+str(candidates))
        filename=candidates[0]
    from urllib.parse import quote
    url="https://huggingface.co/"+repo+"/resolve/"+info["sha"]+"/"+quote(filename)
    expected=next(x for x in files if x["rfilename"]==filename).get("lfs",{}).get("sha256")
    with tempfile.TemporaryDirectory() as d:
        path=pathlib.Path(d)/"model.zip"
        with fetch(url) as f,path.open("wb") as out:
            while chunk:=f.read(1024*1024):out.write(chunk)
        with path.open("rb") as f: actual=hashlib.file_digest(f,"sha256").hexdigest()
        if expected!=actual:raise RuntimeError("archive digest mismatch")
        if name=="Roo" and actual!="365154ba20977d2fe9a4ef5f22b4cff5b2596261746e4529a7f01a98deb65ae3":
            print("ROO_PRIOR_HASH_MISMATCH",actual,flush=True)
        with zipfile.ZipFile(path) as z:
            print("ORIGINAL_ARCHIVE",name,actual,json.dumps([(x.filename,x.file_size) for x in z.infolist()],ensure_ascii=True),flush=True)
            for entry in z.infolist():
                suffix=pathlib.PurePosixPath(entry.filename).suffix.lower()
                if suffix in (".txt",".md",".json",".ini",".cfg",".yaml",".yml",".toml") and entry.file_size<=128000:
                    print("ORIGINAL_TEXT",name,entry.filename,repr(z.read(entry).decode("utf-8-sig",errors="replace")[:12000]),flush=True)
                if suffix==".pth" and entry.file_size<256*1024*1024:
                    # Inspect pickle opcodes only. Never execute/unpickle model contents.
                    b=z.read(entry)
                    if not zipfile.is_zipfile(io.BytesIO(b)):
                        print("PTH_LEGACY_FORMAT",name,entry.filename,flush=True)
                        continue
                    with zipfile.ZipFile(io.BytesIO(b)) as p:
                        q=next((x for x in p.infolist() if x.filename.endswith("/data.pkl")),None)
                        if not q or q.file_size>8*1024*1024:continue
                        ops=list(pickletools.genops(p.read(q)))
                        keys={"config","info","sr","f0","version","pitch","formant","index_rate","rms_mix","rms_mix_rate","f0_method","extra_ms","mix","context","block_ms"}
                        for i,(op,arg,pos) in enumerate(ops):
                            if isinstance(arg,str) and arg.lower() in keys:
                                span=[(o.name,a if isinstance(a,(str,int,float,type(None))) else str(a),pos) for o,a,pos in ops[i:i+18]]
                                print("PTH_METADATA",name,entry.filename,json.dumps(span,ensure_ascii=True),flush=True)
with concurrent.futures.ThreadPoolExecutor(max_workers=3) as e:
    for f in [e.submit(inspect,item) for item in MODELS.items()]:
        try:f.result()
        except Exception as exc:print("AUDIT_ERROR",repr(exc),flush=True)
