"""Verify the existing candidate archive, without rebuilding or altering the product."""
import hashlib
import json
import pathlib
import sys
import zipfile

root = pathlib.Path.cwd()
archive = pathlib.Path(sys.argv[1])
original = pathlib.Path(sys.argv[2])
report = pathlib.Path(sys.argv[3])
def sha(stream):
    h = hashlib.sha256()
    for chunk in iter(lambda: stream.read(1024 * 1024), b""):
        h.update(chunk)
    return h.hexdigest()
def same_text(a, b):
    if b'\x00' in a or b'\x00' in b:
        return False
    try:
        return a.decode('utf-8').replace('\r\n','\n') == b.decode('utf-8').replace('\r\n','\n')
    except UnicodeDecodeError:
        return False

def require(condition, message):
    if not condition:
        raise RuntimeError(message)
with archive.open("rb") as f:
    digest = sha(f)
expected = pathlib.Path(str(archive) + ".sha256").read_text(encoding="ascii").split()[0].lower()
require(digest == expected, "Inner ZIP SHA-256 mismatch")
print("INNER_ZIP_SHA256", digest, flush=True)
assets = {
    "RVC/models/Roo/model.pth":"d04640a69cf0d9f868044c7b4f758403c99557b07945f02b4f17f6255fb98015",
    "RVC/models/Roo/model.index":"94001083790305013917952e089c171f977cf8f7dba1d947669bbadd9462098d",
    "RVC/models/D/model.pth":"bc0191b5447a8a1e884198b9465db54fb4da91b07f25a684d43f39688a6c8343",
    "RVC/models/D/model.index":"a7912aa4f47471a3d133425416dcb157541f5b68473644589be7f5207ba12cbd",
    "RVC/models/Russell/model.pth":"df8f49d094e57b0abe726d8650de5d865546bce4d893ec59841c51ee0777a08b",
    "RVC/models/Russell/model.index":"c5949511df6ae940dd1919c0fb2847e2a50aa2e40a64af6f047393ab42720112",
    "RVC/models/Joyca/model.pth":"d0ea3825eeebaef3531a8eb928ab001908ab7147499f818cfac820bd35074d86",
    "RVC/models/Joyca/model.index":"7fec5ee43d97e4688895de25bc265e2d9429770329c2141f203fc82f52bc19ed",
    "RVC/assets/hubert_base/pytorch_model.bin":"cc8c20f4b90a520757260197a3ff2505705a7adbd20ad9eeaa4e1a9b38442ef5",
    "RVC/assets/rmvpe/rmvpe.pt":"6d62215f4306e3ca278246188607209f09af3dc77ed4232efdd069798c4ec193",
}
overlay = {"RVC/RVCRealtimeVST/config.h": root/"integration/config.h",
           "RVC/RVCRealtimeVST/worker/rvc_worker.py": root/"integration/worker/rvc_worker.py",
           "RVC/RVCRealtimeVST/tools/vst2_smoke.cpp": root/"integration/tools/vst2_smoke.cpp",
           "VST3/RVCRealtime.vst3/Contents/Resources/worker/rvc_worker.py": root/"integration/worker/rvc_worker.py",
           "RVC/RVCRealtimeVST/src/http/httplib.h": root/"httplib-original/httplib.h",
           "RVC/RVCRealtimeVST/src/http/httplib-LICENSE": root/"httplib-original/LICENSE",
           "README-JA.md": root/"integration/package/README-JA.md",
           "Control.url": root/"integration/package/Control.url"}
for f in (root/"integration/src").rglob("*"):
    if f.is_file():
        overlay["RVC/RVCRealtimeVST/src/"+f.relative_to(root/"integration/src").as_posix()] = f
with zipfile.ZipFile(archive) as z, zipfile.ZipFile(original) as o:
    names = [i.filename for i in z.infolist() if not i.is_dir()]
    actual = set(names)
    require(len(names) == len(actual), "Duplicate ZIP names")
    require(len(set(n.casefold() for n in names)) == len(names), "Case-insensitive name collision")
    for n in names:
        p = pathlib.PurePosixPath(n)
        require(not p.is_absolute() and ".." not in p.parts and "\\" not in n and ":" not in n, "Unsafe ZIP path: "+n)
    require(z.testzip() is None, "ZIP CRC failure")
    checked = {}
    newline_only = []
    official_names = set()
    for i in o.infolist():
        if i.is_dir():
            continue
        n = "RVC/"+i.filename
        official_names.add(n)
        if n in overlay or n in assets:
            continue
        require(n in actual, "Missing official file: "+n)
        with o.open(i) as f, z.open(n) as g:
            a,b = sha(f),sha(g)
        if a != b:
            require(i.file_size < 16*1024**2 and z.getinfo(n).file_size < 16*1024**2 and same_text(o.read(i), z.read(n)), "Official archive file differs: "+n)
            newline_only.append(n)
            print("OFFICIAL_NEWLINE_ONLY", n, flush=True)
        checked[n] = b
    print("OFFICIAL_ARCHIVE_FILES",len(checked),flush=True)
    for n,p in overlay.items():
        require(n in actual, "Missing candidate overlay: "+n)
        a,b = p.read_bytes(),z.read(n)
        require(a==b or same_text(a,b), "Overlay differs: "+n)
        if a!=b:
            newline_only.append(n)
            print("OVERLAY_NEWLINE_ONLY",n,flush=True)
        checked[n]=hashlib.sha256(b).hexdigest()
    print("CANDIDATE_OVERLAY_FILES",len(overlay),flush=True)
    for n,h in assets.items():
        with z.open(n) as f:
            found=sha(f)
        require(found==h, "Model asset mismatch: "+n)
        checked[n]=found
    print("MODEL_ASSET_SHA256_PASS",len(assets),flush=True)
    extra = sorted(actual - official_names - set(overlay) - set(assets))
    allowed_prefixes = ("RVC/runtime/","RVC/assets/hubert_base/","VST3/RVCRealtime.vst3/","Licenses/")
    unexpected = [n for n in extra if not n.startswith(allowed_prefixes)]
    require(not unexpected, "Unexpected non-runtime files: "+str(unexpected))
    for n in names:
        if n.startswith("RVC/runtime/") and n.endswith("/METADATA") and ("torch-2.7.1+cu128.dist-info/" in n or "torchaudio-2.7.1+cu128.dist-info/" in n):
            print("RUNTIME_METADATA",n,flush=True)
    for name in ("torch","torchaudio"):
        p = "RVC/runtime/Lib/site-packages/"+name+"-2.7.1+cu128.dist-info/METADATA"
        require(p in actual, "Missing CUDA runtime metadata: "+p)
        require(b"Version: 2.7.1+cu128" in z.read(p), "Runtime version mismatch")
    for n in ("RVC/runtime/python.exe","VST3/RVCRealtime.vst3/Contents/x86_64-win/RVCRealtime.vst3"):
        with z.open(n) as f:
            checked[n]=sha(f)
        require(z.read(n)[:2]==b"MZ", "Missing Windows PE signature: "+n)
    # Every entry is decompressed and hashed. Independent references exist for
    # the official source, overlays and original model assets; other hashes
    # are inventory evidence, not proof of third-party origin.
    manifest = {}
    for n in sorted(names):
        with z.open(n) as f:
            h=sha(f)
        require(n not in checked or checked[n]==h, "Hash changed during audit: "+n)
        manifest[n]={"sha256":h,"bytes":z.getinfo(n).file_size}
    print("STAGE17_ALL_FILES_HASHED",len(manifest),flush=True)
    require(len(manifest)==33928, "Stage14 file count changed")
    result={"inner_sha256":digest,"zip_files":len(names),"verified_file_hashes":checked,"newline_only_differences":newline_only,"additional_files":extra,"all_file_manifest":manifest,"gpu_audio_test":"not performed","runtime_files_independently_verified":False}
    report.write_text(json.dumps(result,indent=2,ensure_ascii=False),encoding="utf-8")
print("CANDIDATE_ARCHIVE_AUDIT_PASS",flush=True)
