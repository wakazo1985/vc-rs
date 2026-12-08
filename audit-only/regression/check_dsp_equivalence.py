"""Run the actual old and new C++ DSP and require byte-identical output."""
import hashlib,json,pathlib,subprocess,sys,tempfile
root=pathlib.Path(__file__).resolve().parents[2]
# Retain the last fully qualified distribution as the reference.
old="1794e335fec0eba0adedb22bba7abd8eddd2a453"
out=pathlib.Path(sys.argv[1])
with tempfile.TemporaryDirectory() as temp:
    d=pathlib.Path(temp)
    source=root/"audit-only/dsp_equivalence.cpp"
    inc=root/"integration/src/echo"
    baseline=d/"baseline.hpp"
    baseline.write_bytes(subprocess.check_output(["git","show",old+":integration/src/echo/NativeEffects.hpp"],cwd=root))
    files={}
    metrics={}
    for name,header in (("baseline",baseline),("candidate",inc/"NativeEffects.hpp")):
        binary=d/name
        subprocess.run(["c++","-std=c++17","-O2","-I"+str(inc),'-DDSP_HEADER="'+str(header)+'"',str(source),"-o",str(binary)],check=True)
        raw=d/(name+".f32")
        r=subprocess.run([str(binary),str(raw)],check=True,capture_output=True,text=True)
        files[name]=raw.read_bytes()
        metrics[name]=r.stderr.strip()
    assert len(files["baseline"])==len(files["candidate"])>400000
    assert files["baseline"]==files["candidate"],"DSP output differs from approved baseline"
    report={"baseline":old,"bit_exact":True,"samples":len(files["candidate"])//4,"sha256":hashlib.sha256(files["candidate"]).hexdigest(),"rates":[44100,48000,96000,192000],"scenarios":"native voice switches, dynamic pitch/formant, mix, robot controls, echo and silence","timing_observations":metrics,"timing_claim":"single run; no benchmark speedup claim"}
    out.parent.mkdir(parents=True,exist_ok=True)
    out.write_text(json.dumps(report,indent=2),encoding="utf-8")
    print("DSP_EQUIVALENCE_PASS",json.dumps(report),flush=True)
