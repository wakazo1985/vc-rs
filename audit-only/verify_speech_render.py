import array, json, math, pathlib, sys, wave
p=pathlib.Path(sys.argv[1])
def read(name):
    a=array.array("f");a.frombytes((p/(name+".f32")).read_bytes());return a
x,y,z=(read(n) for n in ("original","robot","echo"))
assert len(x)==len(y)==len(z)>48000
for a in (x,y,z):
    assert all(math.isfinite(v) and abs(v)<=1 for v in a)
def energy(a):return sum(v*v for v in a)
def rms(a):return math.sqrt(energy(a)/len(a))
def relative(a,b):return math.sqrt(sum((u-v)**2 for u,v in zip(a,b))/max(energy(a),1e-20))
# Ignore start-up, trailing silence, and 32ms transport latency for the
# voice-activity coverage metric; no perceptual-quality claim.
latency=int((p/"latency.txt").read_text())
assert latency==2*int(.01633*48000)
active=[]
for i in range(4800,len(x)-4800,2400):
    raw=x[i:i+2400];wet=y[i+latency:i+latency+2400]
    if rms(raw)>.012:active.append(rms(wet)/rms(raw))
assert len(active)>=10
coverage=sum(v>.08 for v in active)/len(active)
report={"samples":len(x),"robot_latency_samples":latency,"original_rms":rms(x),"robot_rms":rms(y),
        "echo_added_rms":rms([a-b for a,b in zip(z,x)]),"robot_diff_ratio":relative(x,y),
        "echo_diff_ratio":relative(x,z),"active_voice_coverage":coverage,
        "scope":"Actual production C++ DSP with eSpeak spoken input; no human listening or Wave Link verification."}
print(json.dumps(report,indent=2))
assert coverage>=.8 and .08<rms(y)/rms(x)<4
assert report["robot_diff_ratio"]>.35 and report["echo_diff_ratio"]>.25
(p/"speech-metrics.json").write_text(json.dumps(report,indent=2))
for name,a in (("01-original",x),("02-robot-LPC",y),("03-echo",z)):
    pcm=array.array("h",(int(max(-1,min(1,v))*32767) for v in a))
    with wave.open(str(p/(name+".wav")),"wb") as f:
        f.setparams((1,2,48000,len(pcm),"NONE","not compressed"));f.writeframes(pcm.tobytes())
for name in ("original","robot","echo"):(p/(name+".f32")).unlink()
