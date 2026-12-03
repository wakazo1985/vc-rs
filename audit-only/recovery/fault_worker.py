# Audit-only fault injector. Never package or replace production source.
import runpy
from pathlib import Path
import json, mmap, os, time

api = runpy.run_path(str(Path(__file__).with_name("original_worker.py")))
args = api["parse_args"]()
cfg = json.loads(Path(args.config).read_text(encoding="utf-8"))
root = Path(cfg["rvc_root"])
mode = Path(cfg["model_path"]).name
pid = os.getpid()
with (root / "starts.txt").open("a", encoding="ascii") as f:
    f.write(str(pid) + "\n")
shared = mmap.mmap(-1, api["MAP_BYTES"], tagname=args.map, access=mmap.ACCESS_WRITE)
request = api["WinEvent"](args.request)
response = api["WinEvent"](args.response)
write = api["write_value"]
read = api["read_value"]
status = api["write_status"]
def marker(name):
    (root / name).write_text(str(pid), encoding="ascii")
def hang():
    while True:
        time.sleep(1)
try:
    assert read(shared, 0, "I") == api["MAGIC"]
    assert read(shared, 4, "I") == api["PROTOCOL_VERSION"]
    status(shared, api["STATUS_LOADING"], "audit fixture loading")
    if mode == "hang-start":
        marker("startup.pid")
        hang()
    if mode == "fail-once" and not (root / "failed.pid").exists():
        marker("failed.pid")
        status(shared, api["STATUS_ERROR"], "audit injected startup failure")
        response.set()
        raise SystemExit(7)
    status(shared, api["STATUS_READY"], "audit fixture ready")
    marker("ready.pid")
    while True:
        result = request.wait(1000)
        if result == api["WAIT_TIMEOUT"]:
            continue
        assert result == api["WAIT_OBJECT_0"]
        if read(shared, 8, "i") == api["STATUS_STOP"]:
            break
        seq = read(shared, 12, "I")
        if read(shared, api["COMMAND_OFFSET"], "I") == api["COMMAND_RELOAD"]:
            status(shared, api["STATUS_LOADING"], "audit fixture reload")
            marker("reload.pid")
            next_cfg = json.loads(Path(args.config + ".reload").read_text(encoding="utf-8"))
            model = Path(next_cfg["model_path"]).name
            with (root / "reloads.txt").open("a", encoding="ascii") as f:
                f.write(model + "\n")
            if mode == "underflow" and model == "underflow":
                marker("recovery-loading.pid")
                while not (root / "release-recovery").exists():
                    time.sleep(0.01)
            if model == "switch-B":
                marker("B-loading.pid")
                while not (root / "release-B").exists():
                    time.sleep(0.01)
            write(shared, 16, "I", seq)
            status(shared, api["STATUS_READY"], "audit fixture switched")
            response.set()
            continue
        frames = read(shared, 20, "I")
        # Allow exactly one conversion result, then block later results.
        if mode == "underflow" and (root / "inferred.txt").exists():
            marker("blocked.pid")
            while not (root / "release-infer").exists():
                time.sleep(0.01)
        if mode == "input-overflow" and not (root / "blocked.pid").exists():
            marker("blocked.pid")
            while not (root / "release-infer").exists():
                time.sleep(0.01)
        shared[api["OUTPUT_OFFSET"]:api["OUTPUT_OFFSET"]+4*frames] = shared[api["INPUT_OFFSET"]:api["INPUT_OFFSET"]+4*frames]
        with (root / "inferred.txt").open("a", encoding="ascii") as log:
            log.write(str(seq) + "\n")
        write(shared, 16, "I", seq)
        status(shared, api["STATUS_READY"], "audit fixture ready")
        response.set()
finally:
    request.close()
    response.close()
    shared.close()
