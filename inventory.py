import io, json, re, pathlib, requests, py7zr
from packaging.utils import canonicalize_name
from packaging.version import Version
repo="lj1995/VoiceConversionWebUI"
name="RVC20260718Nvidia50x0.7z"
s=requests.Session()
tree=s.get(f"https://huggingface.co/api/models/{repo}/tree/main",params={"expand":"true"},timeout=45)
tree.raise_for_status()
meta=next(x for x in tree.json() if x["path"]==name)
size=meta["size"]
oid=meta["lfs"]["oid"]
assert re.fullmatch("[a-f0-9]{64}",oid),oid
revision=meta["lastCommit"]["id"]
url=f"https://huggingface.co/{repo}/resolve/{revision}/{name}"
class RangeReader(io.RawIOBase):
    def __init__(self):
        self.pos=0
        self.total=0
        self.cache={}
    def readable(self): return True
    def seekable(self): return True
    def tell(self): return self.pos
    def seek(self,n,whence=0):
        self.pos= n if whence==0 else self.pos+n if whence==1 else size+n
        if self.pos<0: raise ValueError("negative seek")
        return self.pos
    def read(self,n=-1):
        if n<0: n=size-self.pos
        n=min(n,size-self.pos)
        if n<=0:return b""
        if n>16*1024*1024: raise RuntimeError("Range exceeds audit cap")
        key=(self.pos,n)
        if key not in self.cache:
            if self.total+n>32*1024*1024:raise RuntimeError("32MiB total range cap")
            with s.get(url,headers={"Range":f"bytes={self.pos}-{self.pos+n-1}","Accept-Encoding":"identity"},stream=True,timeout=90) as r:
                if r.status_code!=206:raise RuntimeError(f"Server did not honor Range: {r.status_code}")
                assert r.headers["Content-Range"].startswith(f"bytes {self.pos}-{self.pos+n-1}/"),r.headers
                b=r.raw.read(n+1)
                assert len(b)==n,(len(b),n)
                self.cache[key]=b
            self.total+=n
        b=self.cache[key]
        self.pos+=n
        return b
    def readinto(self,b):
        data=self.read(len(b)); b[:len(data)]=data;return len(data)
reader=RangeReader()
with py7zr.SevenZipFile(reader,"r") as z:
    files=z.getnames()
packages={}
for p in files:
    p=p.replace("\\","/")
    m=re.search(r"(?:^|/)([^/]+)-([0-9][^/]*?)\.dist-info(?:/|$)",p)
    if m:
        try: v=str(Version(m[2]))
        except: continue
        packages.setdefault(canonicalize_name(m[1]),set()).add(v)
packages={k:sorted(v) for k,v in sorted(packages.items())}
result={"archive":name,"revision":revision,"published_sha256":oid,"size_bytes":size,"header_bytes_transferred":reader.total,"file_count":len(files),"distribution_metadata_versions":packages,"python_executables":[p for p in files if p.lower().endswith("/python.exe")],"python_dlls":[p for p in files if re.search(r"python3\d+\.dll$",p,re.I)],"model_paths":[p for p in files if re.search(r"hubert_base[/\\](?:config.json|preprocessor_config.json|pytorch_model.bin)$|rmvpe[/\\]rmvpe.pt$",p,re.I)],"limitations":["Only 7z metadata read, not full archive SHA verification or execution","No model payload transferred","No GPU or Wave Link test"]}
pathlib.Path("report").mkdir(exist_ok=True)
pathlib.Path("report/official_runtime_inventory.json").write_text(json.dumps(result,indent=2),encoding="utf-8")
pathlib.Path("report/archive_filenames.txt").write_text("\n".join(files),encoding="utf-8")
print(json.dumps({k:v for k,v in result.items() if k!="distribution_metadata_versions"},indent=2))
for p in ["torch","torchaudio","faiss-cpu","transformers","numpy","scipy","librosa","soundfile","sounddevice","praat-parselmouth","torchfcpe"]:
    print(p,packages.get(p))
assert packages,"No dist-info metadata in archive"
