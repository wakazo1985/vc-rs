import importlib, importlib.metadata as md, json, pathlib, platform, sys, struct
from packaging.requirements import Requirement
import torch, torchaudio
assert sys.version_info[:2]==(3,12) and struct.calcsize("P")==8
assert torch.__version__=="2.7.1+cu128"
assert torchaudio.__version__=="2.7.1+cu128"
assert torch.version.cuda=="12.8"
checks=[]
for line in pathlib.Path("requirments_cu128_py312.txt").read_text().splitlines():
    line=line.split("#",1)[0].strip()
    if not line or line.startswith("-"): continue
    r=Requirement(line)
    v=md.version(r.name)
    checks.append({"requirement":str(r),"installed":v,"match":r.specifier.contains(v)})
assert all(r["match"] for r in checks)
mods={}
for name in ("torch","torchaudio","faiss","numpy","scipy","librosa","soundfile","sounddevice","parselmouth","torchfcpe","transformers","infer.hubert","infer.rmvpe","infer.rtrvc","infer.module.models","configs.config","tools.cuda_graph"):
    m=importlib.import_module(name)
    mods[name]=str(getattr(m,"__file__",""))
# Tiny CPU-only library sanity checks, NOT voice conversion.
import numpy as np, faiss
index=faiss.IndexFlatL2(2);index.add(np.array([[0,0],[1,1]],dtype=np.float32))
d,i=index.search(np.array([[1,1]],dtype=np.float32),1)
assert int(i[0,0])==1
assert torch.equal(torch.tensor([1,2])+1,torch.tensor([2,3]))
assert torchaudio.transforms.Resample(48000,16000)(torch.zeros(480)).shape[-1]==160
report={"python":sys.version,"platform":platform.platform(),"torch":torch.__version__,"torchaudio":torchaudio.__version__,"cuda_build":torch.version.cuda,"cuda_available":torch.cuda.is_available(),"requirements":checks,"imports":mods,"cpu_library_checks":"pass","installed_distributions":sorted([{"name":d.metadata["Name"],"version":d.version} for d in md.distributions()],key=lambda d:d["name"].lower()),"limitations":["New Windows environment assembled from official requirements, not extracted portable archive","No character models or GPU execution","No Wave Link test"]}
pathlib.Path("stage02-runtime-report.json").write_text(json.dumps(report,indent=2),encoding="utf-8")
print(json.dumps({k:v for k,v in report.items() if k not in ("installed_distributions","requirements")},indent=2))
print("OFFICIAL_REQUIREMENTS_MATCH",len(checks))
