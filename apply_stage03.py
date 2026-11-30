"""Apply only the VoiceBank selection integration to a clean official checkout."""
import ast
from pathlib import Path
import shutil
import sys

project = Path(__file__).resolve().parent
root = Path(sys.argv[1]).resolve()
vst = root / "RVCRealtimeVST"
def change(path, old, new):
    p = vst / path
    s = p.read_text(encoding="utf-8")
    if s.count(old) != 1:
        raise RuntimeError(f"Unexpected upstream context: {path}: {old[:100]!r}")
    p.write_text(s.replace(old,new,1),encoding="utf-8")

worker = vst/"worker/rvc_worker.py"
def process_ast(s):
    tree=ast.parse(s)
    cls=next(x for x in tree.body if isinstance(x,ast.ClassDef) and x.name=="RVCStreamEngine")
    return ast.dump(next(x for x in cls.body if isinstance(x,ast.FunctionDef) and x.name=="process"),include_attributes=False)
original=process_ast(worker.read_text(encoding="utf-8"))
change("worker/rvc_worker.py","    def __init__(self, cfg: dict):","    def __init__(self, cfg: dict, last_rvc=None):")
change("worker/rvc_worker.py","            self.config,\n            None,\n","            self.config,\n            last_rvc,\n")
# Extract the exact upstream prewarm history reset into a reusable method.
change("worker/rvc_worker.py","        self.input_wav.zero_()\n        self.input_wav_res.zero_()","        self.clear_history()\n\n    def clear_history(self):\n        self.input_wav.zero_()\n        self.input_wav_res.zero_()")
change("worker/rvc_worker.py",'''        engine = RVCStreamEngine(cfg)
        write_status(shared, STATUS_LOADING, "Prewarming CUDA and F0")
        engine.prewarm()''','''        bank_mode = cfg.get("voicebank", False)
        if bank_mode:
            sys.path.insert(0, str(Path(__file__).resolve().parent))
            from voicebank_bank import VoiceBank
            engine = VoiceBank(cfg, RVCStreamEngine)
        else:
            engine = RVCStreamEngine(cfg)
            write_status(shared, STATUS_LOADING, "Prewarming CUDA and F0")
            engine.prewarm()''')
change("worker/rvc_worker.py",'''            processed = engine.process(
                input_view[:frames],
                read_value(shared, 32, "f"),
                read_value(shared, 36, "f"),
                read_value(shared, 40, "f"),
                read_value(shared, 44, "f"),
                read_value(shared, 48, "f"),
                read_value(shared, 64, "I"),
            )''','''            if bank_mode:
                processed = engine.process(read_value(shared, 68, "I"), input_view[:frames])
            else:
                processed = engine.process(
                    input_view[:frames],
                    read_value(shared, 32, "f"),
                    read_value(shared, 36, "f"),
                    read_value(shared, 40, "f"),
                    read_value(shared, 44, "f"),
                    read_value(shared, 48, "f"),
                    read_value(shared, 64, "I"),
                )''')
assert process_ast(worker.read_text(encoding="utf-8"))==original
# Voice selection is independent of the 12 official host parameters.
change("src/WorkerClient.hpp","    void setEnabled(bool enabled) noexcept;","    void setEnabled(bool enabled) noexcept;\n    void selectVoice(unsigned slot) noexcept { if (slot < 5) voiceSlot_.store(slot, std::memory_order_release); }\n    unsigned selectedVoice() const noexcept { return voiceSlot_.load(std::memory_order_acquire); }")
change("src/WorkerClient.hpp","    std::array<std::atomic<float>, kParameterCount> parameters_ {};","    std::array<std::atomic<float>, kParameterCount> parameters_ {};\n    std::atomic<unsigned> voiceSlot_ {0};")
change("src/WorkerClient.cpp",'    writeAt<uint32_t>(ipc_->view, 64, static_cast<uint32_t>(std::round(parameters_[kParamF0Method].load(std::memory_order_relaxed))));','    writeAt<uint32_t>(ipc_->view, 64, static_cast<uint32_t>(std::round(parameters_[kParamF0Method].load(std::memory_order_relaxed))));\n    writeAt<uint32_t>(ipc_->view, 68, selectedVoice());')
# Explicit bank mode is optional; official protocol v1 and its single-model
# path remain usable by the official smoke harness.
change("src/WorkerClient.cpp", '    json << "{\\n"', '    json << "{\\n"\n         << "  \\"voicebank\\": true,\\n"')
# Original selection routes the official stereo dry-delay path; the other
# four slots retain the official Mix parameter and transition behavior.
change("src/RVCRealtime.cpp","  const float mix = static_cast<float>(GetParam(kDryWet)->Value() / 100.0);","  const float mix = mWorker.selectedVoice() == 0 ? 0.0f : static_cast<float>(GetParam(kDryWet)->Value() / 100.0);")
# No temporary UI, plugin renaming, parameter changes, or test changes.
for name in ("voicebank_bank.py","voicebank_profiles.py","VoiceBank_02_Profiles.json"):
    shutil.copy2(project/name,vst/"worker"/name)
print("Official RVCStreamEngine.process AST unchanged")
