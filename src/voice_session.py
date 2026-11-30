"""Application routing only. All waveform processing is delegated to upstream RVC."""
from dataclasses import dataclass
from pathlib import Path
import json
import subprocess

@dataclass(frozen=True)
class Voice:
    slot: int
    settings: tuple
    engine: object

def read_registered_models(cfg, resource_dir):
    # Invoke the stage 02 Windows registration function once during startup.
    model = Path(cfg["model_path"]).resolve()
    if model.parent.parent.name.lower() != "models":
        raise ValueError("Choose an original PTH from models/<character>")
    command = ["powershell.exe", "-NoProfile", "-NonInteractive",
               "-File", str(resource_dir / "Export-VoiceRegistration.ps1"),
               "-Root", str(model.parent.parent.parent),
               "-Specification", str(resource_dir / "VoiceBank_Model_Originals.json")]
    result = subprocess.run(command, capture_output=True, check=False)
    if result.returncode:
        raise RuntimeError("Model registration failed: " + result.stderr.decode("utf-8", "replace"))
    return json.loads(result.stdout.decode("utf-8-sig"))

def open_sessions(cfg, registered, upstream_engine):
    # Validate the pinned official shared inference assets before opening any session.
    import hashlib
    runtime = Path(cfg["rvc_root"]).resolve()
    manifest = json.loads(Path(__file__).with_name("Official_Inference_Assets.json").read_text(encoding="utf-8"))
    for asset in manifest["assets"]:
        path = runtime / asset["path"]
        if not path.is_file():
            raise FileNotFoundError("Official inference asset missing: " + str(path))
        with path.open("rb") as stream:
            if asset.get("sha256") and hashlib.file_digest(stream, "sha256").hexdigest() != asset["sha256"]:
                raise ValueError("Official inference asset SHA256 mismatch: " + str(path))
        if path.suffix == ".json":
            json.loads(path.read_text(encoding="utf-8"))
    voices = {}
    for slot, identity in enumerate(("toddler", "girl", "male_low", "robot"), 1):
        entry = registered[identity]
        p = entry["parameters"]
        if p["f0_method"] != "rmvpe" or p["speaker_id"] != 0:
            raise ValueError("Unsupported saved model settings: " + identity)
        args = (p["pitch_shift_semitones"], 0.0, p["index_rate"],
                p.get("rms_mix_rate", p.get("volume_envelope")), -60.0, 0)
        local = dict(cfg, model_path=entry["model_path"], index_path=entry["index_path"])
        engine = upstream_engine(local)
        if getattr(engine.rvc, "net_g", None) is None:
            raise RuntimeError("Official RVC failed to initialize: " + identity)
        # Official prewarm, then official index/key setters; no custom DSP.
        engine.prewarm()
        engine.rvc.change_key(args[0])
        engine.rvc.change_index_rate(args[2])
        if args[2] and (getattr(engine.rvc, "index", None) is None or getattr(engine.rvc, "big_npy", None) is None):
            raise RuntimeError("Official index load failed: " + identity)
        voices[slot] = Voice(slot, args, engine)
    return voices

class Selection:
    def __init__(self, voices):
        if set(voices) != {1,2,3,4}:
            raise ValueError("Four registered models are required")
        self.voices = voices
        self.current = 0
        self.generation = None

    def render(self, slot, samples, generation=None):
        if slot not in (0,1,2,3,4):
            raise ValueError("Invalid voice slot")
        if slot != self.current or generation != self.generation:
            if slot:
                self.voices[slot].engine.reset_stream_history()
            self.current = slot
            self.generation = generation
        if slot == 0:
            # No original audio enters the converted stream.
            return samples * 0
        voice = self.voices[slot]
        return voice.engine.process(samples, *voice.settings)
