"""Test-only CPU stage isolation with the actual packaged RVC models.
No changes to shipped worker, parameters, GPU policy or microphone recording.
"""
import importlib.util
import inspect
import json
import pathlib
import sys
import time
import traceback
import numpy as np
import torch

bundle=pathlib.Path(sys.argv[1]).resolve()
report=pathlib.Path(sys.argv[2]).resolve()
report.mkdir(parents=True,exist_ok=True)
sys.argv=sys.argv[:1]  # official Config parses command line
root=bundle/"Contents/Resources/RVC"
worker=bundle/"Contents/Resources/worker/rvc_worker.py"
spec=importlib.util.spec_from_file_location("deployed_worker",worker)
mod=importlib.util.module_from_spec(spec)
spec.loader.exec_module(mod)
torch.set_num_threads(min(4,torch.get_num_threads()))
# Only permit explicit CPU inference in this isolated audit. Production worker
# retains its CUDA requirement, and CUDA behavior is not certified by this test.
assert not torch.cuda.is_available(), "this audit is for the CPU runner"
def audit_backend(torch, config):
    assert torch.device(config.device).type=="cpu"
    assert not config.is_half and not config.cuda_graph
mod.verify_runtime_backend=audit_backend
source,start=inspect.getsourcelines(mod.RVCStreamEngine.process)
def line_for(prefix):
    return next(start+i for i,line in enumerate(source) if line.strip().startswith(prefix))
lines={line_for("if self.resampler2 is not None:"):"model",line_for("if rms_mix < 1.0:"):"resampled",line_for("conv_input ="):"rms_mixed",line_for("infer_wav = infer_wav[sola_offset:]"):"alignment",line_for("self.sola_buffer[:] = infer_wav["):"joined"}
rate=48000
block=6240
profiles={"Roo":(12,3,0,.5),"D":(15,1,1,.25),"JamesEarlJones":(-8,0,.5,.25),"WallE":(0,0,0,1)}
def rms(a):
    a=np.asarray(a,dtype=np.float64)
    return float(np.sqrt(np.mean(a*a))) if a.size else 0.
def array(a):
    return a.detach().float().cpu().numpy().copy()
def envelope(a,fs):
    n=max(1,int(fs*.02)); hop=max(1,int(fs*.01))
    return [rms(a[i:i+n]) for i in range(0,len(a)-n+1,hop)]
def vowel(f0,seconds):
    # Deterministic sustained harmonic source, vowel-like formant weighting.
    t=np.arange(int(rate*seconds))/rate
    y=np.zeros_like(t)
    for h in range(1,min(100,int(6500/f0))):
        f=h*f0
        w=(.4+sum(np.exp(-.5*((f-c)/b)**2) for c,b in ((730,100),(1090,130),(2440,180))))/h
        y+=w*np.sin(2*np.pi*f*t+.13*h)
    return (.08*y/np.max(np.abs(y))).astype(np.float32)
result={"backend":"CPU FP32; not GPU or Wave Link","input":"synthetic steady harmonic vowel, no microphone","stages":{}}
def save():
    (report/"male-stage-isolation.json").write_text(json.dumps(result,indent=2),encoding="utf-8")
engine=None
try:
    for name,(pitch,formant,index,mix) in profiles.items():
        cfg=dict(rvc_root=str(root),model_path=str(root/"models"/name/"model.pth"),index_path=str(root/"models"/name/"model.index"),pitch=pitch,formant=formant,index_rate=index,rms_mix=mix,threshold=-60,f0_method=0,sample_rate=rate,block_ms=130,crossfade_ms=80,extra_ms=2000)
        engine=mod.RVCStreamEngine(cfg,previous=engine)
        for f0 in (100,180):
            engine.reset_stream()
            torch.manual_seed(12345)
            signal=vowel(f0,4.0)
            records=[]
            result["stages"][name+"_"+str(f0)]=records
            for i in range(len(signal)//block):
                current={}
                def trace(frame,event,arg):
                    if event=="call":
                        return trace if frame.f_code is mod.RVCStreamEngine.process.__code__ else None
                    if event!="line" or frame.f_lineno not in lines:return trace
                    local=frame.f_locals
                    stage=lines[frame.f_lineno]
                    audio=array(local["infer_wav"])
                    if stage=="alignment":
                        prev=array(engine.sola_buffer)
                        off=int(local["sola_offset"])
                        candidate=audio[off:off+len(prev)]
                        denom=np.linalg.norm(prev)*np.linalg.norm(candidate)
                        current["alignment"]={"offset_samples":off,"normalized_correlation":float(np.dot(prev,candidate)/denom) if denom>1e-10 else None,"search_samples":engine.sola_search_frame,"previous_rms":rms(prev),"candidate_rms":rms(candidate)}
                        return trace
                    fs=engine.rvc.tgt_sr if stage=="model" else rate
                    entry={"rms":rms(audio),"envelope":envelope(audio,fs),"finite":bool(np.isfinite(audio).all())}
                    if stage=="model":
                        f=array(engine.rvc.cache_pitchf)[-engine.return_length:]
                        voiced=f[f>0]
                        entry["f0_median_hz"]=float(np.median(voiced)) if voiced.size else None
                        entry["f0_voiced_fraction"]=float(voiced.size/max(1,f.size))
                        entry["f0_values_hz"]=f.tolist()
                    if stage=="joined":
                        entry["overlap_rms"]=rms(audio[:engine.sola_buffer_frame])
                    current[stage]=entry
                    return trace
                sys.settrace(trace)
                try:
                    output=engine.process(signal[i*block:(i+1)*block],pitch,formant,index,mix,-60,0)
                finally:sys.settrace(None)
                if i>=16:
                    assert len(current)==5, current.keys()
                    assert len(output)==block and np.isfinite(output).all()
                    current["output_rms"]=rms(output)
                    current["output_envelope"]=envelope(output,rate)
                    records.append(current)
            save()
            print(name,f0,"measured blocks",len(records),flush=True)
    assert len(result["stages"])==8 and all(len(x)>=10 for x in result["stages"].values())
    result["completed"]=True
except Exception:
    result["error"]=traceback.format_exc()
    raise
finally:save()
