"""Read-only source audit: Git objects, raw checkout bytes and declared checkout filters."""
import hashlib
import json
import os
import pathlib
import subprocess

ROOT = pathlib.Path.cwd()
EVIDENCE = ROOT / "evidence"
EVIDENCE.mkdir(exist_ok=True)
PINNED = {
    "RVC-Official": "81eed5e8f68b6bed1789f682fe78cdd324495afc",
    "RVC-Official/RVCRealtimeVST/third_party/iPlug2": "5c2df9dce3f5258acfeff3846a6a9563f382212c",
    "RVC-Official/RVCRealtimeVST/third_party/vst2sdk": "339d4f31590bf77c0d0d248e09a380ac6285e069",
    "RVC-Official/RVCRealtimeVST/third_party/vst3sdk": "58f8da7936800732561402d7936584ca4505de07",
    "RVC-Official/RVCRealtimeVST/third_party/vst3sdk/base": "3d2e82f8e6bff59c1d8b7a27491a29c2286b5206",
    "RVC-Official/RVCRealtimeVST/third_party/vst3sdk/cmake": "de6e54eeaaab35b7145f5c32c279b5e892146e04",
    "RVC-Official/RVCRealtimeVST/third_party/vst3sdk/doc": "6d4737c9e70750056e731d88d49aa06eefc8a1a4",
    "RVC-Official/RVCRealtimeVST/third_party/vst3sdk/pluginterfaces": "31d6eeba6daaa3e2a8bfbe3e7a90ca0b7fbfbc1c",
    "RVC-Official/RVCRealtimeVST/third_party/vst3sdk/public.sdk": "a3911a4615dabbfdfd9d181ee26b05c70c289a95",
    "RVC-Official/RVCRealtimeVST/third_party/vst3sdk/tutorials": "33b73dfbb87f3fde3bce8c0a10cae934dc66ad34",
    "RVC-Official/RVCRealtimeVST/third_party/vst3sdk/vstgui4": "76823bdbe286e4bdb9f79ab8986af5ce7202336c",
    "httplib-original": "22a57ffeba9f319d529ae8a1380773eaee591678",
    "echo-original": "f9cf97d5c2498011d6d8986cd2b0e0db96bfd86c",
}

def git(repo, *args):
    return subprocess.check_output(["git", "-C", str(repo), *args])

def blob_hash(data):
    return hashlib.sha1(b"blob " + str(len(data)).encode() + b"\0" + data).hexdigest()

errors = []
summary = {}
with (EVIDENCE / "all-source-blobs.tsv").open("w", encoding="utf-8") as report:
    report.write("repository\tpath\toriginal_blob\tcheckout_blob\tresult\n")
    for name, revision in PINNED.items():
        repo = ROOT / name
        if git(repo, "rev-parse", "HEAD").decode().strip() != revision:
            errors.append(name + ": wrong commit")
            continue
        subprocess.run(["git", "-C", str(repo), "fsck", "--full", "--no-dangling"], check=True)
        counts = {"raw_match": 0, "declared_checkout_filter_match": 0, "mismatch": 0}
        for record in git(repo, "ls-tree", "-rz", "HEAD").split(b"\0"):
            if not record:
                continue
            meta, path = record.split(b"\t", 1)
            mode, kind, oid = meta.decode().split()
            if kind != "blob":
                continue
            rel = os.fsdecode(path)
            f = repo / rel
            try:
                data = os.fsencode(os.readlink(f)) if mode == "120000" else f.read_bytes()
                actual = blob_hash(data)
                if actual == oid:
                    result = "raw_match"
                elif mode != "120000" and data == git(repo, "cat-file", "--filters", "HEAD:" + rel):
                    result = "declared_checkout_filter_match"
                else:
                    result = "mismatch"
            except (OSError, subprocess.CalledProcessError) as exc:
                actual = "-"
                result = "mismatch"
                errors.append(str(exc))
            counts[result] += 1
            report.write(f"{name}\t{rel}\t{oid}\t{actual}\t{result}\n")
            if result == "mismatch":
                errors.append(name + "/" + rel)
        summary[name] = counts
        print(name, revision, json.dumps(counts), flush=True)

for name in ("Delay.cpp", "Delay.h", "LICENSE"):
    if (ROOT / "integration/src/echo" / name).read_bytes() != (ROOT / "echo-original" / name).read_bytes():
        errors.append("Echo candidate differs: " + name)
for name, expected in {
    "httplib.h": "91b7beec7969c4789085d789aee4d513e2f715b7",
    "LICENSE": "3e5ed359a2bb16f52c383745c25f14bb7a81c9e4",
}.items():
    if blob_hash((ROOT / "httplib-original" / name).read_bytes()) != expected:
        errors.append("HTTP original differs: " + name)
result = {"repositories": summary, "errors": errors,
          "scope": "Pinned original checkout only; no build or package generation. Candidate differences are separately inventoried."}
(EVIDENCE / "source-report.json").write_text(json.dumps(result, indent=2), encoding="utf-8")
if errors:
    raise SystemExit("Source origin audit failed: " + str(len(errors)))
print("SOURCE_ORIGIN_PASS", sum(sum(x.values()) for x in summary.values()), "blobs")
