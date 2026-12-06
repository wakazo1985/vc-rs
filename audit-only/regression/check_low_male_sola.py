"""Exercise the deployed worker's exact SOLA statements, including low F0.
Synthetic test of phase cancellation only; not a neural model quality test.
"""
import ast
import math
import pathlib
import sys
from types import SimpleNamespace
import torch
import torch.nn.functional as F
torch.set_num_threads(1)
path=pathlib.Path(sys.argv[1])
tree=ast.parse(path.read_text(encoding="utf-8"))
cls=next(n for n in tree.body if isinstance(n,ast.ClassDef) and n.name=="RVCStreamEngine")
init=next(n for n in cls.body if isinstance(n,ast.FunctionDef) and n.name=="__init__")
process=next(n for n in cls.body if isinstance(n,ast.FunctionDef) and n.name=="process")
def assignment(body,target):
    return next(n for n in body if isinstance(n,ast.Assign) and any(ast.unparse(t)==target for t in n.targets))
search=assignment(init.body,"self.sola_search_frame")
history=assignment(init.body,"total_frames")
length=assignment(init.body,"self.return_length")
compile_nodes=lambda ns:compile(ast.Module(body=ns,type_ignores=[]),str(path),"exec")
init_code=compile_nodes([search,history,length])
begin=process.body.index(assignment(process.body,"conv_input"))
end=next(i for i,n in enumerate(process.body) if isinstance(n,ast.Return))
join_code=compile_nodes(process.body[begin:end])
def state(rate,name):
    zc=rate//100
    s=SimpleNamespace(zc=zc,block_frame=13*zc,crossfade_frame=8*zc,
        sola_buffer_frame=4*zc,extra_frame=200*zc)
    env={"self":s,"Path":pathlib.Path,"cfg":{"model_path":str(pathlib.Path("models")/name/"model.pth")}}
    exec(init_code,env)
    assert env["total_frames"]==s.extra_frame+s.crossfade_frame+s.sola_search_frame+s.block_frame
    assert s.return_length*zc==s.block_frame+s.sola_buffer_frame+s.sola_search_frame
    s.sola_den_kernel=torch.ones(1,1,s.sola_buffer_frame)
    s.fade_in_window=torch.sin(torch.linspace(0,math.pi/2,s.sola_buffer_frame))**2
    s.fade_out_window=1-s.fade_in_window
    return s
def run(rate,freq,phase,search_ms):
    s=state(rate,"JamesEarlJones")
    s.sola_search_frame=rate*search_ms//1000
    n=s.sola_buffer_frame
    t=torch.arange(n,dtype=torch.float64)/rate
    s.sola_buffer=(.2*torch.sin(2*math.pi*freq*t)).float()
    original=s.sola_buffer.clone()
    # Exact output size expected by the worker, including search margin.
    t=torch.arange(s.block_frame+n+s.sola_search_frame,dtype=torch.float64)/rate
    candidate=(.2*torch.sin(2*math.pi*freq*t+phase)).float()
    env={"self":s,"F":F,"torch":torch,"infer_wav":candidate}
    exec(join_code,env)
    joined=env["infer_wav"]
    offset=env["sola_offset"]
    assert 0<=offset<=s.sola_search_frame
    assert joined.numel()>=s.block_frame+n
    assert s.sola_buffer.numel()==n
    assert torch.isfinite(joined).all()
    # Aligned equal-amplitude source should cancel neither waveform.
    relative=torch.linalg.vector_norm(joined[:n]-original)/torch.linalg.vector_norm(original)
    return relative.item()
count=0
for rate in (44100,48000):
    for name in ("Roo","D","WallE"):
        assert state(rate,name).sola_search_frame==rate//100
    assert state(rate,"JamesEarlJones").sola_search_frame==3*(rate//100)
    for freq in (35,40,45,50,63,75,100,180,300):
        old=[]; new=[]
        for i in range(24):
            phase=2*math.pi*i/24
            old.append(run(rate,freq,phase,10))
            new.append(run(rate,freq,phase,30))
        print("SOLA_PHASE_ERROR",rate,freq,"old",max(old),"new",max(new),flush=True)
        assert max(new)<.035,(rate,freq,max(new))
        if freq<=50:assert max(old)>.1,(rate,freq,max(old))
        count+=24
print("SOLA_LOW_MALE_REGRESSION_PASS",count,"phase cases; other search paths unchanged",flush=True)
