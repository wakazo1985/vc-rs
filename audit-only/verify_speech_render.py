import array,json,math,pathlib,sys,wave
p=pathlib.Path(sys.argv[1])
names=("original","robot","echo","pitch","formant","strength","metal","clarity")
def read(name):
    a=array.array("f");a.frombytes((p/(name+".f32")).read_bytes());return a
data={n:read(n) for n in names}
x,y,z=(data[n] for n in ("original","robot","echo"))
assert len(x)>48000 and all(len(a)==len(x) and all(math.isfinite(v) and abs(v)<=1 for v in a) for a in data.values())
def energy(a):return sum(v*v for v in a)
def rms(a):return math.sqrt(energy(a)/len(a))
def relative(a,b):
    assert len(a)==len(b)>0
    return math.sqrt(sum((u-v)**2 for u,v in zip(a,b))/max(energy(a),1e-20))
latency=int((p/"latency.txt").read_text())
assert latency==2*int(.01633*48000)
start=4800;end=len(x)-4800
raw=x[start:end]
def aligned(a):return a[start+latency:end+latency]
# Negative control: the previous unaligned metric accepts delayed dry speech.
delay_only=array.array("f",[0.0])*latency+x[:-latency]
negative=relative(raw,aligned(delay_only))
assert negative<1e-8
actual=relative(raw,aligned(y))
# Strength=0 is the aligned original with the existing output peak protection.
# Independently calculate its documented smooth knee, including full-scale input.
def protected(v):
    return v if abs(v)<=.85 else math.copysign(.85+.149*math.tanh((abs(v)-.85)/.149),v)
strength_error=relative([protected(v) for v in raw],aligned(data["strength"]))
changes={n:relative(aligned(y),aligned(data[n])) for n in ("pitch","formant","strength","metal","clarity")}
active=[]
for i in range(start,end-2400,2400):
    a=x[i:i+2400];b=y[i+latency:i+latency+2400]
    if rms(a)>.012:active.append(rms(b)/rms(a))
assert len(active)>=10
coverage=sum(v>.08 for v in active)/len(active)
report={"samples":len(x),"robot_latency_samples":latency,"original_rms":rms(x),"robot_rms":rms(y),
        "echo_added_rms":rms([a-b for a,b in zip(z,x)]),"robot_diff_ratio":actual,
        "old_unaligned_robot_diff_ratio":relative(x,y),"delayed_dry_negative_control":negative,
        "strength_zero_dry_error":strength_error,"robot_control_diff_ratios":changes,
        "echo_diff_ratio":relative(x,z),"active_voice_coverage":coverage,
        "scope":"Actual production DSP, latency-aligned speech; numerical changes, not subjective quality or Wave Link acceptance."}
print(json.dumps(report,indent=2))
assert coverage>=.8 and .08<rms(y)/rms(x)<4
assert actual>.35 and report["echo_diff_ratio"]>.25
assert strength_error<1e-6 and all(v>.01 for v in changes.values())
(p/"speech-metrics.json").write_text(json.dumps(report,indent=2))
for i,name in enumerate(names,1):
    pcm=array.array("h",(int(max(-1,min(1,v))*32767) for v in data[name]))
    with wave.open(str(p/(f"{i:02d}-{name}.wav")),"wb") as f:
        f.setparams((1,2,48000,len(pcm),"NONE","not compressed"));f.writeframes(pcm.tobytes())
for name in names:(p/(name+".f32")).unlink()
