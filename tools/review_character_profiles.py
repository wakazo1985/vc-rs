"""Review character profile records against the pinned realtime VST source.
Read-only; not a runtime loader, no model download, no default substitution.
"""
import argparse
import json
import math
from pathlib import Path

# RVCRealtime.cpp 144–159; rvc_worker.py 172–244; infer/rtrvc.py 300–301.
FIELDS = {
    "pitch_shift_semitones": ("Pitch", -24, 24),
    "index_rate": ("Index", 0, 1),
    "rms_mix_rate": ("RMS Mix", 0, 1),
}

def review(record):
    rows = []
    for slot, model in record["models"].items():
        p = model["parameters"]
        fields = {}
        for key, (name, lo, hi) in FIELDS.items():
            value = p.get(key)
            if value is None:
                state = "UNCONFIRMED"
            elif (isinstance(value, (int,float)) and not isinstance(value,bool)
                  and math.isfinite(value) and lo <= value <= hi
                  and (key != "pitch_shift_semitones" or int(value) == value)):
                state = "RECORDED_IN_RANGE"
            else:
                state = "INVALID"
            fields[name] = {"value": value, "status": state}
        f0 = p.get("f0_method")
        fields["F0 Method"] = {"value":f0, "status":"UNCONFIRMED" if f0 is None else
            "RECORDED_IN_RANGE" if f0 in ("rmvpe","fcpe","pm") else "INVALID"}
        speaker = p.get("speaker_id")
        fields["Speaker ID"] = {"value":speaker, "status":"UNCONFIRMED" if speaker is None else
            "RECORDED_IN_RANGE" if type(speaker) is int and speaker == 0 else "INVALID"}
        unexpected = sorted(set(p) - set(FIELDS) - {"f0_method","speaker_id"})
        rows.append({"slot":slot, "model":model["model_name"], "fields":fields,
            "unexpected_fields":unexpected, "audio_verified":False})
    return rows

def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--manifest",type=Path,default=Path(__file__).resolve().parents[1]/"VoiceBank_Model_Originals.json")
    args=parser.parse_args()
    rows=review(json.loads(args.manifest.read_text(encoding="utf-8")))
    print(json.dumps(rows,ensure_ascii=False,indent=2))
    return int(any(r["unexpected_fields"] or any(f["status"]=="INVALID" for f in r["fields"].values()) for r in rows))

if __name__=="__main__":
    raise SystemExit(main())
