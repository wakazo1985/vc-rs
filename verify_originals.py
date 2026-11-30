"""Read-only offline SHA-256 report. Never used as a runtime gate."""
import argparse
import hashlib
import json
from pathlib import Path

def inspect(root, spec):
    report = {}
    for name, model in spec["models"].items():
        folder = root / model["folder"]
        assets = {}
        for suffix in ("pth", "index"):
            files = sorted(p for p in folder.glob("*." + suffix) if p.is_file())
            expected = model["fingerprints"][suffix + "_sha256"]
            if len(files) != 1:
                assets[suffix] = {"status": "missing" if not files else "ambiguous", "files": [p.name for p in files]}
                continue
            with files[0].open("rb") as stream:
                actual = hashlib.file_digest(stream, "sha256").hexdigest()
            assets[suffix] = {
                "file": files[0].name, "actual_sha256": actual, "reference_sha256": expected,
                "status": "reference_unverified" if expected is None else "match" if actual.lower() == expected.lower() else "mismatch",
            }
        report[name] = assets
    return report

if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("root", type=Path, help="Existing Windows directory containing models/")
    args = parser.parse_args()
    spec = json.loads(Path(__file__).with_name("VoiceBank_Model_Originals.json").read_text(encoding="utf-8"))
    print(json.dumps(inspect(args.root, spec), ensure_ascii=False, indent=2))
