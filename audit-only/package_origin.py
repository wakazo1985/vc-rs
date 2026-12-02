"""Audit only: no plugin or runtime logic. Compare package against original Git archive and installed RECORD hashes."""
import base64
import csv
import hashlib
import io
import json
import pathlib
import posixpath
import sys
import zipfile

evidence = pathlib.Path("evidence")
evidence.mkdir(exist_ok=True)
errors = []
newline_only = []
unhashed = []
recorded = set()
hashes = {}
counts = {}
with zipfile.ZipFile(sys.argv[1]) as pkg, zipfile.ZipFile(sys.argv[2]) as official:
    names = [i.filename for i in pkg.infolist() if not i.is_dir()]
    if len(set(names)) != len(names):
        raise SystemExit("Duplicate archive names")
    nameset = set(names)
    with (evidence / "all-package-sha256.tsv").open("w", encoding="utf-8") as out:
        for name in sorted(names):
            digest = hashlib.sha256()
            with pkg.open(name) as stream:
                for block in iter(lambda: stream.read(1024 * 1024), b""):
                    digest.update(block)
            hashes[name] = digest.hexdigest()
            out.write(f"{hashes[name]}\t{name}\n")
    overlay = {"RVC/RVCRealtimeVST/" + str(p.relative_to("integration")).replace("\\", "/"): p
               for p in pathlib.Path("integration/src").rglob("*") if p.is_file()}
    for rel in ("config.h", "worker/rvc_worker.py", "tools/vst2_smoke.cpp"):
        overlay["RVC/RVCRealtimeVST/" + rel] = pathlib.Path("integration") / rel
    for rel in ("Configure-Paths.ps1", "README-JA.md"):
        overlay[rel] = pathlib.Path("integration/package") / rel
    for name, path in overlay.items():
        if name not in nameset:
            errors.append("Missing overlay: " + name)
            continue
        expected = path.read_bytes()
        actual = pkg.read(name)
        if actual != expected:
            if actual.replace(b"\r\n", b"\n") == expected.replace(b"\r\n", b"\n"):
                newline_only.append(name)
            else:
                errors.append("Overlay differs: " + name)
    original_count = 0
    for i in official.infolist():
        if i.is_dir():
            continue
        name = "RVC/" + i.filename
        if name in overlay:
            continue
        original_count += 1
        if name not in nameset or hashlib.sha256(official.read(i)).hexdigest() != hashes[name]:
            errors.append("Original source missing or differs: " + name)
    counts["unchanged_original_archive_files_checked"] = original_count
    counts["candidate_overlays_checked"] = len(overlay)
    for rel, expected in {
        "httplib.h": "91b7beec7969c4789085d789aee4d513e2f715b7",
        "httplib-LICENSE": "3e5ed359a2bb16f52c383745c25f14bb7a81c9e4",
    }.items():
        name = "RVC/RVCRealtimeVST/src/http/" + rel
        if name not in nameset:
            errors.append("Missing HTTP original: " + name)
        else:
            b = pkg.read(name)
            if hashlib.sha1(f"blob {len(b)}\0".encode() + b).hexdigest() != expected:
                errors.append("HTTP original differs: " + name)
    for name, expected in {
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
    }.items():
        if hashes.get(name) != expected:
            errors.append("Model/asset mismatch: " + name)
    resource = "VST3/RVCRealtime.vst3/Contents/Resources/worker/rvc_worker.py"
    if hashes.get(resource) != hashes.get("RVC/RVCRealtimeVST/worker/rvc_worker.py"):
        errors.append("VST3 packaged worker differs")
    runtime = "RVC/runtime/"
    records = [n for n in names if n.startswith(runtime) and n.endswith(".dist-info/RECORD")]
    counts["python_distribution_records"] = len(records)
    versions = []
    for record in records:
        base = posixpath.dirname(posixpath.dirname(record))
        versions.append(posixpath.basename(posixpath.dirname(record)))
        for path, digest, size in csv.reader(io.StringIO(pkg.read(record).decode("utf-8"))):
            target = posixpath.normpath(posixpath.join(base, path.replace("\\", "/")))
            if not target.startswith(runtime):
                unhashed.append("Outside portable runtime: " + record + ": " + path)
                continue
            if not digest:
                unhashed.append(target)
                continue
            if not digest.startswith("sha256="):
                unhashed.append("Unsupported RECORD hash: " + target + ": " + digest)
                continue
            recorded.add(target)
            expected = base64.urlsafe_b64decode(digest[7:] + "=" * (-len(digest[7:]) % 4)).hex()
            if hashes.get(target) != expected:
                errors.append("Installed RECORD hash mismatch or missing: " + target)
    runtime_files = {n for n in names if n.startswith(runtime)}
    unrecorded = sorted(runtime_files - recorded)
    counts.update(package_files=len(names), runtime_files=len(runtime_files),
                  runtime_files_with_record_hash=len(recorded), runtime_files_not_record_verified=len(unrecorded))
    (evidence / "python-distributions.txt").write_text("\n".join(sorted(versions)), encoding="utf-8")
    (evidence / "runtime-unrecorded.txt").write_text("\n".join(unrecorded), encoding="utf-8")
    (evidence / "record-unhashed.txt").write_text("\n".join(sorted(set(unhashed))), encoding="utf-8")
    report = {"counts":counts, "newline_only_overlays":newline_only, "errors":errors,
              "limitations":["Installed RECORD is not an independently downloaded original wheel.",
                             "Python core/runtime files without RECORD hashes are inventoried, not origin-verified.",
                             "VST3 binary is hashed, not independently reproducibly rebuilt."]}
    (evidence / "package-audit.json").write_text(json.dumps(report, indent=2), encoding="utf-8")
    print(json.dumps(report, indent=2))
    if errors:
        raise SystemExit("Package origin audit found differences")
