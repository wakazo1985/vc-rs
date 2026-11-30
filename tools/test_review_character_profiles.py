import copy
import json
from pathlib import Path
import unittest
from review_character_profiles import review

class Profiles(unittest.TestCase):
    def setUp(self):
        self.record=json.loads((Path(__file__).resolve().parents[1]/"VoiceBank_Model_Originals.json").read_text(encoding="utf-8"))
    def test_records_not_modified(self):
        old=copy.deepcopy(self.record)
        rows={r["slot"]:r for r in review(self.record)}
        self.assertEqual(self.record,old)
        self.assertEqual(set(rows),{"toddler","girl","male_low","robot"})
        for slot,row in rows.items():
            self.assertFalse(row["audio_verified"])
            self.assertFalse(row["unexpected_fields"])
            for key in ("Pitch","Index","RMS Mix","F0 Method","Speaker ID"):
                self.assertNotEqual(row["fields"][key]["status"],"INVALID")
        self.assertIsNone(rows["toddler"]["fields"]["Index"]["value"])
        self.assertIsNone(rows["toddler"]["fields"]["RMS Mix"]["value"])
        self.assertEqual(rows["toddler"]["fields"]["Index"]["status"],"UNCONFIRMED")
    def test_invalid_and_unexpected(self):
        p=self.record["models"]["girl"]["parameters"]
        p["pitch_shift_semitones"]=25
        p["protect"]=0.33
        row=next(r for r in review(self.record) if r["slot"]=="girl")
        self.assertEqual(row["fields"]["Pitch"]["status"],"INVALID")
        self.assertEqual(row["unexpected_fields"],["protect"])

if __name__=="__main__":
    unittest.main()
