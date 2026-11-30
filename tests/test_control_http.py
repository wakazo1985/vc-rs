import json, subprocess, tempfile, pathlib, time, urllib.request, urllib.error
BASE="http://127.0.0.1:17846"
def req(path,post=False,headers=None):
    h={"X-VoiceBank":"1"} if post else {}
    h.update(headers or {})
    r=urllib.request.Request(BASE+path,headers=h,method="POST" if post else "GET")
    try:
        with urllib.request.urlopen(r,timeout=2) as f:return f.status,f.read()
    except urllib.error.HTTPError as e:return e.code,e.read()
def state():return json.loads(req("/api/state")[1])
with tempfile.TemporaryDirectory() as tmp:
    path=pathlib.Path(tmp)/"keys.txt"
    for restart in (False,True):
        p=subprocess.Popen(["ControlTest.exe",str(path)],stdin=subprocess.PIPE)
        try:
            for i in range(50):
                try:
                    assert req("/api/state")[0]==200
                    break
                except OSError:time.sleep(.1)
            else:raise RuntimeError("server not ready")
            assert state()["selected"]==0
            assert state()["keys"]==([65,66,67,68,69,70] if restart else [118,119,120,121,122,123])
            assert req("/control.html")[0]==200
            for i in range(5):
                assert req(f"/api/voice/{i}",True)[0]==200
                assert state()["selected"]==i
            assert req("/api/voice/5",True)[0]==400
            assert req("/api/voice/1",True,{"Origin":"https://example.org"})[0]==403
            assert req("/api/voice/1",True,{"X-VoiceBank":"0"})[0]==403
            assert req("/api/voice/1",True,{"Host":"example.org"})[0]==403
            assert req("/api/keys/65,65,67,68,69,70",True)[0]==400
            assert req("/api/keys/65,66,67,68,69,70",True)[0]==200
            assert state()["keys"]==[65,66,67,68,69,70]
        finally:
            p.stdin.write(b"\n");p.stdin.flush();p.wait(timeout=5)
print("Loopback HTTP selection, validation, origin/host rejection and persistent keys passed")
