"""Select already loaded official RVCStreamEngine instances; no inference implementation."""
import hashlib
from pathlib import Path
from voicebank_profiles import resolve_profile

CHARACTERS = ("original", "toddler", "girl", "male_low", "robot")

class VoiceBank:
    def __init__(self, cfg, engine_type):
        anchor = Path(cfg["model_path"]).resolve()
        if anchor.parent.parent.name.lower() != "models":
            raise ValueError("Select an original PTH under models/toddler, girl, male or robot")
        base = anchor.parent.parent.parent
        runtime = Path(cfg["rvc_root"]).resolve()
        self.engines = {}
        self.arguments = {}
        self.active = 0
        # Resolve all original files before allocating any model.
        profiles = {i: resolve_profile(name, base)
                    for i, name in enumerate(CHARACTERS) if i}
        import os, sys
        os.chdir(runtime)
        sys.path.insert(0, str(runtime))
        from infer import hubert
        # Retain the original toddler embedder; use the existing official loader.
        embedder = base / "engine" / "applio_contentvec"
        expected = "d8dd400e054ddf4e6be75dab5a2549db748cc99e756a097c496c099f65a4854e"
        def digest(p):
            with p.open("rb") as f:
                return hashlib.file_digest(f, "sha256").hexdigest()
        if not (embedder/"config.json").is_file() or not (embedder/"pytorch_model.bin").is_file() or digest(embedder/"pytorch_model.bin") != expected:
            raise RuntimeError("Original toddler ContentVec config.json and pytorch_model.bin required; no substitute used")
        last_rvc = None
        for slot, profile in profiles.items():
            one = dict(cfg, model_path=profile["model_path"], index_path=profile["index_path"])
            args = profile["worker_arguments"]
            # Official RVC's existing last_rvc argument reuses shared models for
            # the three profiles with the same original official embedder.
            if slot == 1:
                old_path = hubert.HUBERT_MODEL_PATH
                try:
                    hubert.HUBERT_MODEL_PATH = embedder
                    engine = engine_type(one)
                    engine.prewarm()
                finally:
                    hubert.HUBERT_MODEL_PATH = old_path
            else:
                engine = engine_type(one, last_rvc)
                engine.prewarm()
                last_rvc = engine.rvc
            if getattr(engine.rvc, "net_g", None) is None:
                raise RuntimeError("Official RVC failed to construct " + profile["character_id"])
            engine.rvc.change_key(args["pitch"])
            engine.rvc.change_formant(args["formant"])
            engine.rvc.change_index_rate(args["index_rate"])
            engine.last_pitch = args["pitch"]
            engine.last_formant = args["formant"]
            engine.last_index_rate = args["index_rate"]
            if args["index_rate"] and not hasattr(engine.rvc, "index"):
                raise RuntimeError("Official FAISS index load failed: " + profile["character_id"])
            engine.clear_history()
            self.engines[slot] = engine
            self.arguments[slot] = args
            print("VOICEBANK_READY", profile["character_id"], flush=True)
        self.effective_crossfade_ms = self.engines[1].effective_crossfade_ms
        self.block_frame = self.engines[1].block_frame

    def process(self, slot, audio):
        if slot not in range(len(CHARACTERS)):
            raise ValueError("Unknown voice selection")
        if slot != self.active:
            if slot:
                self.engines[slot].clear_history()
            self.active = slot
            print("VOICEBANK_SELECT", CHARACTERS[slot], flush=True)
        if not slot:
            # The host already emits the original stereo dry signal. Never
            # enqueue raw audio into the converted-output stream.
            silent = audio.copy()
            silent.fill(0)
            return silent
        a = self.arguments[slot]
        return self.engines[slot].process(audio, a["pitch"], a["formant"],
            a["index_rate"], a["rms_mix"], a["threshold"], a["f0_method"])
