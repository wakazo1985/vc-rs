"""Resolve preserved character settings for the official worker; no inference."""
import hashlib
import json
from pathlib import Path

PROFILES = Path(__file__).with_name("VoiceBank_02_Profiles.json")

def read_profiles():
    return json.loads(PROFILES.read_text(encoding="utf-8"))

def _original(folder, ext, expected):
    matches = []
    for path in sorted(folder.glob("*" + ext)):
        if not path.is_file():
            continue
        with path.open("rb") as f:
            if hashlib.file_digest(f, "sha256").hexdigest() == expected:
                matches.append(path.resolve())
    if len(matches) != 1:
        raise ValueError(f"{folder}: expected exactly one original {ext} matching {expected}, found {len(matches)}")
    return str(matches[0])

def resolve_profile(character_id, model_root):
    """Return original model paths and official worker parameters, not a new engine."""
    data = read_profiles()
    profile = data["profiles"][character_id]
    fingerprint = profile["preset"]["rvc"]["stage02_model_fingerprint"]
    folder = Path(model_root) / profile["folder"]
    return {
        "character_id": character_id,
        "model_path": _original(folder, ".pth", fingerprint["pth_sha256"]),
        "index_path": _original(folder, ".index", fingerprint["index_sha256"]),
        "worker_config": dict(data["shared_defaults"]),
        "worker_arguments": dict(profile["official_arguments"]),
        "original_parameters": dict(profile["preset"]["rvc"]["parameters"]),
        "compatibility": dict(profile["compatibility"]),
    }
