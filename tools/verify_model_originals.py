"""Read-only SHA-256 verification of models already on the user's machine.

No download, extraction, conversion, model loading or runtime requirement.
"""
import argparse
import hashlib
import json
from pathlib import Path

def digest(path):
    with path.open("rb") as f:
        return hashlib.file_digest(f, "sha256").hexdigest()

def inspect(root, record, originals=None):
    result = []
    for slot, model in record["models"].items():
        for ext in ("pth", "index"):
            expected = model["fingerprints"].get(ext + "_sha256")
            folder = root / model["folder"]
            files = sorted(p for p in folder.glob("*." + ext) if p.is_file())
            row = {"slot": slot, "format": ext, "recorded_sha256": expected}
            if len(files) != 1:
                row.update(status="MISSING" if not files else "AMBIGUOUS",
                           candidates=[p.name for p in files])
            else:
                path = files[0]
                actual = digest(path)
                row.update(file=path.name, sha256=actual)
                row["record_comparison"] = ("UNKNOWN" if expected is None else
                    "MATCH" if actual == expected else "MISMATCH")
                row["status"] = ("RECORDED_HASH_MATCH" if actual == expected
                    else "UNVERIFIED" if expected is None else "MISMATCH")
                if originals is not None:
                    sources = sorted(p for p in (originals / model["folder"]).glob("*." + ext)
                                     if p.is_file())
                    if len(sources) == 1:
                        src = sources[0]
                        if src.samefile(path):
                            row["original_comparison"] = "SAME_FILE_NOT_INDEPENDENT"
                        else:
                            original_hash = digest(src)
                            row["original_sha256"] = original_hash
                            row["original_comparison"] = "MATCH" if actual == original_hash else "MISMATCH"
                    else:
                        row["original_comparison"] = "MISSING" if not sources else "AMBIGUOUS"
            result.append(row)
    return result

def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("root", type=Path, help="Directory containing the existing models/ tree")
    ap.add_argument("--originals", type=Path, help="Optional independently retained originals, same folder layout")
    ap.add_argument("--manifest", type=Path, default=Path(__file__).resolve().parents[1] / "VoiceBank_Model_Originals.json")
    args = ap.parse_args()
    record = json.loads(args.manifest.read_text(encoding="utf-8"))
    rows = inspect(args.root, record, args.originals)
    print(json.dumps(rows, indent=2, ensure_ascii=False))
    # Match to a historical record is not independent provenance validation.
    # Nonzero means at least one file cannot be verified against a recorded or independent hash.
    if any(r["status"] in ("MISSING", "AMBIGUOUS", "MISMATCH") or
           r.get("original_comparison") == "MISMATCH" or
           (r["status"] == "UNVERIFIED" and r.get("original_comparison") != "MATCH")
           for r in rows):
        return 1
    return 0

if __name__ == "__main__":
    raise SystemExit(main())
