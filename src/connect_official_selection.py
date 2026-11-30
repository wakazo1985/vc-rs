"""Integrate routing at official worker entry points; no replacement inference."""
from pathlib import Path
import ast
import shutil
import sys

source = Path(sys.argv[1]).resolve()
project = Path(__file__).resolve().parent.parent
vst = source / "RVCRealtimeVST"

def replace(path, before, after):
    f = source / path
    text = f.read_text(encoding="utf-8")
    if text.count(before) != 1:
        raise RuntimeError(f"Official source changed: {path}: {before[:80]}")
    f.write_text(text.replace(before, after, 1), encoding="utf-8")

worker = "RVCRealtimeVST/worker/rvc_worker.py"
def processing_ast():
    tree = ast.parse((source / worker).read_text(encoding="utf-8"))
    cls = next(n for n in tree.body if isinstance(n, ast.ClassDef) and n.name == "RVCStreamEngine")
    return ast.dump(next(n for n in cls.body if isinstance(n, ast.FunctionDef) and n.name == "process"), include_attributes=False)
original_process = processing_ast()

# Explicit optional path, not a global path override or a substituted checkpoint.
replace("infer/hubert.py", "def load_hubert_model(device, is_half=False):", "def load_hubert_model(device, is_half=False, model_path=None):")
p=source/"infer/hubert.py"
s=p.read_text(encoding="utf-8")
start=s.index("def load_hubert_model(")
end=s.index("@lru_cache",start)
fn=s[start:end]
fn=fn.replace('    if not (HUBERT_MODEL_PATH / "config.json").is_file():', '    path = Path(model_path).resolve() if model_path is not None else HUBERT_MODEL_PATH\n    if not (path / "config.json").is_file():')
fn=fn.replace("{HUBERT_MODEL_PATH}","{path}").replace("        HUBERT_MODEL_PATH,","        path,").replace("str(HUBERT_MODEL_PATH), **load_options","str(path), **load_options")
if "path = Path(model_path)" not in fn: raise RuntimeError("Loader context mismatch")
p.write_text(s[:start]+fn+s[end:],encoding="utf-8")
replace("infer/rtrvc.py", "        last_rvc=None,\n", "        last_rvc=None,\n        hubert_model_path=None,\n")
replace("infer/rtrvc.py", "self.model = load_hubert_model(self.device, self.is_half)", "self.model = load_hubert_model(self.device, self.is_half, hubert_model_path)")
replace(worker, "            self.config,\n            None,\n", "            self.config,\n            None,\n            hubert_model_path=cfg.get(\"hubert_model_path\"),\n")
# Reuse precisely the existing prewarm reset statements.
replace(worker, "        self.input_wav.zero_()\n        self.input_wav_res.zero_()", "        self.reset_stream_history()\n\n    def reset_stream_history(self):\n        self.input_wav.zero_()\n        self.input_wav_res.zero_()")
replace(worker, '''        engine = RVCStreamEngine(cfg)
        write_status(shared, STATUS_LOADING, "Prewarming CUDA and F0")
        engine.prewarm()
        write_status(shared, STATUS_READY, f"Ready (actual CF {engine.effective_crossfade_ms:.0f} ms)")''', '''        selection = None
        if cfg.get("voicebank_selection"):
            resource = Path(__file__).resolve().parent
            sys.path.insert(0, str(resource))
            from voice_session import Selection, read_registered_models, open_sessions
            registered = read_registered_models(cfg, resource)
            root = Path(cfg["model_path"]).resolve().parents[2]
            write_status(shared, STATUS_LOADING, "Opening original voice sessions")
            selection = Selection(open_sessions(cfg, registered, RVCStreamEngine, root))
            write_status(shared, STATUS_READY, "Four voice sessions ready")
        else:
            engine = RVCStreamEngine(cfg)
            write_status(shared, STATUS_LOADING, "Prewarming CUDA and F0")
            engine.prewarm()
            write_status(shared, STATUS_READY, f"Ready (actual CF {engine.effective_crossfade_ms:.0f} ms)")''')
before='''            processed = engine.process(
                input_view[:frames],
                read_value(shared, 32, "f"),
                read_value(shared, 36, "f"),
                read_value(shared, 40, "f"),
                read_value(shared, 44, "f"),
                read_value(shared, 48, "f"),
                read_value(shared, 64, "I"),
            )'''
replace(worker,before,'''            if selection is not None:
                processed = selection.render(read_value(shared, 68, "I"), input_view[:frames])
            else:
'''+ "\n".join("    "+line for line in before.splitlines()))
assert processing_ast() == original_process, "Official waveform processing changed"
replace("RVCRealtimeVST/src/WorkerClient.hpp","    void setEnabled(bool enabled) noexcept;","    void setEnabled(bool enabled) noexcept;\n    void selectVoice(uint32_t slot) noexcept { if (slot <= 4) selectedSlot_.store(slot, std::memory_order_release); }\n    uint32_t selectedVoice() const noexcept { return selectedSlot_.load(std::memory_order_acquire); }")
replace("RVCRealtimeVST/src/WorkerClient.hpp","    std::atomic<bool> enabled_ {false};","    std::atomic<uint32_t> selectedSlot_ {0};\n    std::atomic<bool> enabled_ {false};")
replace("RVCRealtimeVST/src/WorkerClient.cpp", '    json << "{\\n"', '    json << "{\\n"\n         << "  \\"voicebank_selection\\": true,\\n"')
replace("RVCRealtimeVST/src/WorkerClient.cpp","    std::memcpy(static_cast<unsigned char*>(ipc_->view) + kInputOffset, requestBuffer_.data(), frames * sizeof(float));","    writeAt<uint32_t>(ipc_->view, 68, selectedVoice()); // optional routing metadata, unused in upstream v1\n    std::memcpy(static_cast<unsigned char*>(ipc_->view) + kInputOffset, requestBuffer_.data(), frames * sizeof(float));")
# Original uses the existing dry path. No raw samples are sent to the wet stream.
replace("RVCRealtimeVST/src/RVCRealtime.cpp","  const float mix = static_cast<float>(GetParam(kDryWet)->Value() / 100.0);","  const float mix = mWorker.selectedVoice() == 0 ? 0.0f : static_cast<float>(GetParam(kDryWet)->Value() / 100.0);")
for file in ("voice_session.py","Export-VoiceRegistration.ps1","Register-VoiceModels.ps1"):
    shutil.copy2(project/"src"/file,vst/"worker"/file)
shutil.copy2(project/"VoiceBank_Model_Originals.json",vst/"worker"/"VoiceBank_Model_Originals.json")
shutil.copy2(project/"Official_Inference_Assets.json",vst/"worker"/"Official_Inference_Assets.json")
print("Unchanged official process AST; only declared routing and explicit embedder-path interfaces added.")
