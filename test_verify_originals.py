import hashlib
import json
import tempfile
import unittest
from pathlib import Path
from verify_originals import inspect

class OriginalAudit(unittest.TestCase):
    def test_read_only(self):
        spec = {"models": {"voice": {"folder": "models/voice", "fingerprints": {
            "pth_sha256": hashlib.sha256(b"original").hexdigest(), "index_sha256": None}}}}
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            folder = root / "models/voice"
            folder.mkdir(parents=True)
            (folder / "original.pth").write_bytes(b"original")
            (folder / "original.index").write_bytes(b"index")
            before = {p.name: p.read_bytes() for p in folder.iterdir()}
            result = inspect(root, spec)["voice"]
            self.assertEqual(result["pth"]["status"], "match")
            self.assertEqual(result["index"]["status"], "reference_unverified")
            self.assertEqual(before, {p.name: p.read_bytes() for p in folder.iterdir()})
            (folder / "original.pth").write_bytes(b"different")
            self.assertEqual(inspect(root, spec)["voice"]["pth"]["status"], "mismatch")
            (folder / "other.pth").write_bytes(b"other")
            self.assertEqual(inspect(root, spec)["voice"]["pth"]["status"], "ambiguous")
            (folder / "original.index").unlink()
            self.assertEqual(inspect(root, spec)["voice"]["index"]["status"], "missing")
    def test_preserved_records(self):
        d = json.loads(Path("VoiceBank_Model_Originals.json").read_text(encoding="utf-8"))
        self.assertEqual(set(d["models"]), {"toddler", "girl", "male_low", "robot"})
        self.assertEqual(d["models"]["toddler"]["parameters"]["pitch_shift_semitones"], 12)
        self.assertIsNone(d["models"]["toddler"]["parameters"]["index_rate"])
        self.assertIsNone(d["models"]["toddler"]["parameters"]["rms_mix_rate"])
        self.assertEqual(d["models"]["girl"]["model_name"], "D")
        self.assertEqual(d["models"]["male_low"]["model_name"], "Russell Archey")
        self.assertEqual(d["models"]["robot"]["model_name"], "Joyca High")

if __name__ == "__main__":
    unittest.main()
