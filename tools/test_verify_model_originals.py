import hashlib
from pathlib import Path
import tempfile
import unittest
from verify_model_originals import inspect

class VerifyTest(unittest.TestCase):
    def test_read_only_and_independent(self):
        with tempfile.TemporaryDirectory() as temp:
            base=Path(temp)
            folder=base/"package"/"models"/"test"
            original=base/"original"/"models"/"test"
            folder.mkdir(parents=True)
            original.mkdir(parents=True)
            data=b"fixture only"
            (folder/"a.pth").write_bytes(data)
            (folder/"a.index").write_bytes(data)
            (original/"source.pth").write_bytes(data)
            (original/"source.index").write_bytes(data)
            record={"models":{"test":{"folder":"models/test","fingerprints":{
                "pth_sha256":hashlib.sha256(data).hexdigest(),"index_sha256":None}}}}
            rows=inspect(base/"package",record,base/"original")
            self.assertEqual([r["status"] for r in rows],["RECORDED_HASH_MATCH","UNVERIFIED"])
            self.assertEqual([r["original_comparison"] for r in rows],["MATCH","MATCH"])
            self.assertEqual(inspect(base/"package",record,base/"package")[0]["original_comparison"],"SAME_FILE_NOT_INDEPENDENT")
            (folder/"a.pth").write_bytes(b"different")
            self.assertEqual(inspect(base/"package",record,base/"original")[0]["status"],"MISMATCH")
            (folder/"b.pth").write_bytes(data)
            self.assertEqual(inspect(base/"package",record)[0]["status"],"AMBIGUOUS")
            (folder/"a.index").unlink()
            self.assertEqual(inspect(base/"package",record)[1]["status"],"MISSING")
            self.assertEqual((original/"source.pth").read_bytes(),data)

if __name__=="__main__":
    unittest.main()
