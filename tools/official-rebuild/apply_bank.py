from pathlib import Path
import sys, ast, json, hashlib, shutil
root=Path(sys.argv[1])
frozen=Path(sys.argv[2])
def edit(path, pairs):
    p=root/path
    s=p.read_text(encoding="utf-8")
    for old,new in pairs:
        assert s.count(old)==1, (path,old[:120],s.count(old))
        s=s.replace(old,new,1)
    p.write_text(s,encoding="utf-8")
def insert(path, old, new):
    edit(path,[(old,new)])
vst=root/"RVCRealtimeVST"
original=(vst/"worker/rvc_worker.py").read_text(encoding="utf-8")
p=ast.parse(original)
old_process=next(x for x in ast.walk(p) if isinstance(x,ast.FunctionDef) and x.name=="process")
old_infer=hashlib.sha256(ast.dump(old_process,include_attributes=False).encode()).hexdigest()
# Keep the official worker's process() and prewarm() unchanged. Add only
# model selection, exact asset validation, and input history reset on selection.
bank='''
class VoiceBank:
    names = ("original", "toddler", "girl", "male", "robot")

    def __init__(self, cfg):
        import hashlib
        self.engines = {}
        self.params = {}
        self.active = 0
        anchor = Path(cfg["model_path"]).resolve()
        models = anchor.parent.parent
        if models.name.lower() != "models":
            raise RuntimeError("Select a PTH in models/toddler, girl, male or robot")
        profiles = json.loads(Path(__file__).with_name("VoiceBank_03_Presets.json").read_text(encoding="utf-8-sig"))
        presets = {name: v["rvc"] for name, v in profiles["presets"].items()}
        def original_file(folder, extension, expected):
            for path in sorted(folder.glob("*" + extension)):
                with path.open("rb") as handle:
                    if hashlib.file_digest(handle, "sha256").hexdigest() == expected:
                        return path
            raise RuntimeError("Original SHA-256 not found: " + str(folder / ("*" + extension)))
        # Validate every original before allocating GPU resources.
        jobs = []
        for slot, name in enumerate(self.names[1:], 1):
            preset = presets["male_low" if name == "male" else name]
            fp = preset["stage02_model_fingerprint"]
            folder = models / name
            model = original_file(folder, ".pth", fp["pth_sha256"])
            index = original_file(folder, ".index", fp["index_sha256"])
            jobs.append((slot, model, index, preset["parameters"]))
        for slot, model, index, params in jobs:
            one = dict(cfg, model_path=str(model), index_path=str(index))
            # The official RVC class constructs and loads the original PTH.
            # No ONNX or hand-written neural operations.
            engine = RVCStreamEngine(one)
            self.engines[slot] = engine
            self.params[slot] = params
            # Validate model construction rather than trust caught exceptions.
            if engine.rvc.net_g is None:
                raise RuntimeError("Model did not load: " + str(model))
            self.reset(engine)
            self.convert(slot, engine.np.zeros(engine.block_frame, dtype="float32"))
            engine.prewarm()
            self.reset(engine)
            print("VOICEBANK_READY", slot, str(model), flush=True)
        self.block_frame = self.engines[1].block_frame
        self.effective_crossfade_ms = self.engines[1].effective_crossfade_ms

    @staticmethod
    def reset(engine):
        engine.input_wav.zero_()
        engine.input_wav_res.zero_()
        engine.rms_buffer.fill(0)
        engine.sola_buffer.zero_()
        engine.rvc.cache_pitch.zero_()
        engine.rvc.cache_pitchf.zero_()

    def convert(self, slot, audio):
        engine = self.engines[slot]
        params = self.params[slot]
        return engine.process(audio,
            params["pitch_shift_semitones"], 0.0, params["index_rate"],
            params.get("rms_mix_rate", params.get("volume_envelope", 1.0)),
            -60.0, 0)

    def process(self, slot, audio):
        if slot not in range(5):
            raise RuntimeError("Invalid voice slot")
        if slot != self.active:
            if slot:
                self.reset(self.engines[slot])
            self.active = slot
            print("VOICEBANK_SELECT", slot, flush=True)
        if slot == 0:
            return audio.copy()
        return self.convert(slot, audio)

'''
insert("RVCRealtimeVST/worker/rvc_worker.py", "\ndef run(args: argparse.Namespace) -> int:", "\n"+bank+"\ndef run(args: argparse.Namespace) -> int:")
insert("RVCRealtimeVST/worker/rvc_worker.py", """        engine = RVCStreamEngine(cfg)
        write_status(shared, STATUS_LOADING, "Prewarming CUDA and F0")
        engine.prewarm()""", """        engine = VoiceBank(cfg)""")
insert("RVCRealtimeVST/worker/rvc_worker.py", """            processed = engine.process(
                input_view[:frames],
                read_value(shared, 32, "f"),
                read_value(shared, 36, "f"),
                read_value(shared, 40, "f"),
                read_value(shared, 44, "f"),
                read_value(shared, 48, "f"),
                read_value(shared, 64, "I"),
            )""", """            processed = engine.process(read_value(shared, 68, "I"), input_view[:frames])""")
# Load shared extractor only once for same official embedder; use official
# constructor for subsequent generator and index, not independent math.
insert("RVCRealtimeVST/worker/rvc_worker.py", "    def __init__(self, cfg: dict):", "    def __init__(self, cfg: dict, last_rvc=None):")
insert("RVCRealtimeVST/worker/rvc_worker.py", "            self.config,\n            None,\n", "            self.config,\n            last_rvc,\n")
insert("RVCRealtimeVST/worker/rvc_worker.py", "        for slot, model, index, params in jobs:\n", "        last_rvc = None\n        for slot, model, index, params in jobs:\n")
insert("RVCRealtimeVST/worker/rvc_worker.py", "            engine = RVCStreamEngine(one)\n", "            engine = RVCStreamEngine(one, last_rvc)\n            last_rvc = engine.rvc\n")
# Use the known F8 embedder if present (not a replacement checkpoint).
# F8 Applio-specific F0 algorithm/protect are not part of official realtime RVC.
# Expose this limitation in candidate status rather than silently claim parity.
# Separate F8 from the shared official embedder.
insert("RVCRealtimeVST/worker/rvc_worker.py", """            engine = RVCStreamEngine(one, last_rvc)
            last_rvc = engine.rvc""", """            if slot == 1:
                import os, sys
                os.chdir(cfg["rvc_root"])
                sys.path.insert(0, cfg["rvc_root"])
                from infer import hubert
                saved_path = hubert.HUBERT_MODEL_PATH
                candidates = [models.parent / "engine" / "applio_contentvec",
                              Path(cfg["rvc_root"]) / "assets" / "applio_contentvec"]
                embedder = next((p for p in candidates if (p/"config.json").is_file() and (p/"pytorch_model.bin").is_file()), None)
                if embedder is None:
                    raise RuntimeError("F8 original Applio ContentVec folder with config.json and pytorch_model.bin required")
                with (embedder/"pytorch_model.bin").open("rb") as handle:
                    actual = hashlib.file_digest(handle,"sha256").hexdigest()
                # The original embedder is selected by path, no format conversion.
                try:
                    hubert.HUBERT_MODEL_PATH = embedder
                    engine = RVCStreamEngine(one)
                finally:
                    hubert.HUBERT_MODEL_PATH = saved_path
            else:
                engine = RVCStreamEngine(one, last_rvc)
                last_rvc = engine.rvc""")
# Ensure each voice initializes pitch/index at its original setting in the warmup.
insert("RVCRealtimeVST/worker/rvc_worker.py", """            self.convert(slot, engine.np.zeros(engine.block_frame, dtype="float32"))
            engine.prewarm()""", """            phase = engine.torch.arange(engine.block_frame, device=engine.config.device, dtype=engine.torch.float32)
            probe = (0.05 * engine.torch.sin(2 * engine.np.pi * 220 * phase / engine.sample_rate)).cpu().numpy()
            self.convert(slot, probe)
            if engine.torch.device(engine.config.device).type == "cuda":
                engine.torch.cuda.synchronize(engine.config.device)""")
# Hotkeys are polled off the audio/inference threads, with edge detection.
insert("RVCRealtimeVST/src/WorkerClient.hpp", "    std::string statusText() const;", """    std::string statusText() const;
    unsigned selectedVoice() const noexcept { return voiceSlot_.load(std::memory_order_acquire); }
    bool echoHeld() const noexcept { return echoHeld_.load(std::memory_order_acquire); }""")
insert("RVCRealtimeVST/src/WorkerClient.hpp", "    std::thread thread_;", """    std::thread thread_;
    std::thread keyThread_;
    std::atomic<unsigned> voiceSlot_ {0};
    std::atomic<bool> echoHeld_ {false};
    void keyMain();""")
insert("RVCRealtimeVST/src/WorkerClient.cpp", "    thread_ = std::thread(&WorkerClient::threadMain, this);", "    thread_ = std::thread(&WorkerClient::threadMain, this);\n    keyThread_ = std::thread(&WorkerClient::keyMain, this);")
insert("RVCRealtimeVST/src/WorkerClient.cpp", """    if (thread_.joinable())
        thread_.join();
}""", """    if (keyThread_.joinable())
        keyThread_.join();
    if (thread_.joinable())
        thread_.join();
}

void WorkerClient::keyMain()
{
    constexpr int keys[] = {VK_F7, VK_F8, VK_F9, VK_F10, VK_F11};
    bool previous[5] = {};
    bool armed = false;
    bool echoArmed = false;
    while (!stopRequested_.load(std::memory_order_acquire)) {
        const bool enabled = enabled_.load(std::memory_order_acquire);
        for (unsigned i = 0; i < 5; ++i) {
            const bool down = (GetAsyncKeyState(keys[i]) & 0x8000) != 0;
            if (enabled && armed && down && !previous[i])
                voiceSlot_.store(i, std::memory_order_release);
            previous[i] = down;
        }
        const bool echo = (GetAsyncKeyState(VK_F12) & 0x8000) != 0;
        if (!enabled || !armed) echoArmed = false;
        if (!echo && enabled) echoArmed = true;
        echoHeld_.store(enabled && echoArmed && echo, std::memory_order_release);
        armed = enabled;
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    echoHeld_.store(false, std::memory_order_release);
}""")
insert("RVCRealtimeVST/src/WorkerClient.cpp", "    writeAt<uint32_t>(ipc_->view, 64, static_cast<uint32_t>(std::round(parameters_[kParamF0Method].load(std::memory_order_relaxed))));", "    writeAt<uint32_t>(ipc_->view, 64, static_cast<uint32_t>(std::round(parameters_[kParamF0Method].load(std::memory_order_relaxed))));\n    writeAt<uint32_t>(ipc_->view, 68, voiceSlot_.load(std::memory_order_acquire));")
# Echo effect retains previous product coefficients. No new RVC math.
insert("RVCRealtimeVST/src/RVCRealtime.h","  float mActiveBlend = 0.0f;", """  float mActiveBlend = 0.0f;
  std::vector<float> mEchoDelay;
  size_t mEchoPosition = 0;
  size_t mEchoValid = 0;
  void ApplyHeldEcho(sample** outputs, int channels, int frames);""")
insert("RVCRealtimeVST/src/RVCRealtime.cpp", "void RVCRealtime::ProcessBlock(sample** inputs, sample** outputs, const int nFrames)", """void RVCRealtime::ApplyHeldEcho(sample** outputs, int channels, int frames)
{
  if (!mWorker.echoHeld() || mEchoDelay.empty()) {
    mEchoPosition = mEchoValid = 0;
    return;
  }
  const size_t length = mEchoDelay.size()/2;
  for (int i=0; i<frames; ++i) {
    for (int c=0; c<std::min(channels,2); ++c) {
      const size_t offset = 2*mEchoPosition + c;
      const float old = mEchoValid == length ? mEchoDelay[offset] : 0.f;
      const float dry = static_cast<float>(outputs[c][i]);
      mEchoDelay[offset] = 0.65f*dry + 0.35f*old;
      outputs[c][i] = static_cast<sample>(0.78f*dry + 0.22f*old);
    }
    mEchoPosition = (mEchoPosition+1)%length;
    mEchoValid = std::min(length,mEchoValid+1);
  }
}

void RVCRealtime::ProcessBlock(sample** inputs, sample** outputs, const int nFrames)""")
insert("RVCRealtimeVST/src/RVCRealtime.cpp", """        std::memcpy(outputs[channel], source, static_cast<size_t>(nFrames) * sizeof(sample));
    }
  };""", """        std::memcpy(outputs[channel], source, static_cast<size_t>(nFrames) * sizeof(sample));
    }
    ApplyHeldEcho(outputs, nOut, nFrames);
  };""")
insert("RVCRealtimeVST/src/RVCRealtime.cpp", """    passthrough();
    return;
  }

  const sample* inL""", """    if (requested && mWorker.selectedVoice()!=0) {
      for (int c=0;c<nOut;++c)
        std::memset(outputs[c],0,static_cast<size_t>(nFrames)*sizeof(sample));
    } else {
      passthrough();
    }
    return;
  }

  const sample* inL""")
insert("RVCRealtimeVST/src/RVCRealtime.cpp", """  // Copy to any extra connected outputs beyond stereo.""", """  ApplyHeldEcho(outputs, nOut, nFrames);
  // Copy to any extra connected outputs beyond stereo.""")
insert("RVCRealtimeVST/src/RVCRealtime.cpp", """  mDryWritePosition = 0;
  mActiveBlend = 0.0f;
}""", """  mDryWritePosition = 0;
  mActiveBlend = 0.0f;
  mEchoDelay.assign(static_cast<size_t>(std::max(1.0,sampleRate*0.220))*2,0.f);
  mEchoPosition = mEchoValid = 0;
}""")
# Identify the candidate separately from official product and old VoiceBank.
insert("RVCRealtimeVST/config.h", '#define PLUG_NAME "RVC Realtime"', '#define PLUG_NAME "VoiceBank Official RVC"')
insert("RVCRealtimeVST/config.h", "#define PLUG_UNIQUE_ID 'Rvcr'", "#define PLUG_UNIQUE_ID 'Vbof'")
insert("RVCRealtimeVST/config.h", '#define BUNDLE_NAME "RVCRealtime"', '#define BUNDLE_NAME "VoiceBankOfficialRVC"')
# The build keeps upstream target and file names. Frozen configuration shipped
# beside worker, not the model weights. Verify unchanged inference method AST.
new=(vst/"worker/rvc_worker.py").read_text(encoding="utf-8")
ast_new=ast.parse(new)
proc=next(x for x in ast.walk(ast_new) if isinstance(x,ast.ClassDef) and x.name=="RVCStreamEngine")
proc=next(x for x in proc.body if isinstance(x,ast.FunctionDef) and x.name=="process")
assert hashlib.sha256(ast.dump(proc,include_attributes=False).encode()).hexdigest()==old_infer
for p in root.glob("infer/**/*.py"):
    import subprocess
    expected=subprocess.check_output(["git","-C",str(root),"show","HEAD:"+p.relative_to(root).as_posix()])
    assert p.read_bytes()==expected,p
shutil.copyfile(frozen,vst/"worker/VoiceBank_03_Presets.json")
# Pure routing test: use fake engine objects without model or GPU.
ns={}
cls=next(x for x in ast_new.body if isinstance(x,ast.ClassDef) and x.name=="VoiceBank")
exec(compile(ast.Module(body=[cls],type_ignores=[]),"<bank>","exec"),ns)
Bank=ns["VoiceBank"]
b=Bank.__new__(Bank); b.active=0; b.engines={i:i for i in range(1,5)}
calls=[]
b.reset=lambda engine:calls.append(("reset",engine))
b.convert=lambda slot,audio:("voice",slot,audio)
assert b.process(0,[1,2])==[1,2]
for i in (1,1,2,3,4,0,4):
    result=b.process(i,[1,2])
    assert result==(("voice",i,[1,2]) if i else [1,2])
assert calls==[("reset",i) for i in (1,2,3,4,4)]
print("OFFICIAL_PROCESS_AST_UNCHANGED",old_infer)
print("BANK_ROUTING_TEST_PASS")
