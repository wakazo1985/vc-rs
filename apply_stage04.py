"""Stage 04: connect Windows key state and SDK delay; leave upstream DSP and tests intact."""
import sys, shutil
from pathlib import Path
project=Path(__file__).resolve().parent
vst=Path(sys.argv[1]).resolve()/"RVCRealtimeVST"
def change(path,old,new):
    p=vst/path
    s=p.read_text(encoding="utf-8")
    if s.count(old)!=1: raise RuntimeError(f"Unexpected context {path}: {old[:100]!r}")
    p.write_text(s.replace(old,new,1),encoding="utf-8")
for name in ("VoiceKeys.hpp","OfficialMdaDelay.hpp"):
    shutil.copy2(project/name,vst/"src"/name)
change("src/WorkerClient.hpp",'#include "SpscRing.hpp"','#include "SpscRing.hpp"\n#include "VoiceKeys.hpp"')
change("src/WorkerClient.hpp","    unsigned selectedVoice() const noexcept { return voiceSlot_.load(std::memory_order_acquire); }","""    unsigned selectedVoice() const noexcept { return voiceSlot_.load(std::memory_order_acquire); }
    bool echoHeld() const noexcept { return echoHeld_.load(std::memory_order_acquire); }
    void setShortcutActive(bool active) noexcept { shortcutsActive_.store(active, std::memory_order_release); }
    bool setVoiceKeys(const VoiceKeys& keys) {
        if (!keys.valid()) return false;
        std::lock_guard<std::mutex> lock(keysMutex_); keys_=keys; return true;
    }""")
change("src/WorkerClient.hpp","    std::atomic<unsigned> voiceSlot_ {0};","""    std::atomic<unsigned> voiceSlot_ {0};
    std::atomic<bool> echoHeld_ {false};
    std::atomic<bool> shortcutsActive_ {false};
    std::mutex keysMutex_;
    VoiceKeys keys_;
    std::thread hotkeyThread_;
    void hotkeyMain();""")
change("src/WorkerClient.cpp","    thread_ = std::thread(&WorkerClient::threadMain, this);","""    thread_ = std::thread(&WorkerClient::threadMain, this);
    try { hotkeyThread_ = std::thread(&WorkerClient::hotkeyMain, this); }
    catch (...) {
        stopRequested_.store(true, std::memory_order_release);
        thread_.join();
        throw;
    }""")
change("src/WorkerClient.cpp","    if (thread_.joinable())\n        thread_.join();","    if (hotkeyThread_.joinable()) hotkeyThread_.join();\n    if (thread_.joinable())\n        thread_.join();")
change("src/WorkerClient.cpp","void WorkerClient::setEnabled(const bool enabled) noexcept","""void WorkerClient::hotkeyMain()
{
    VoiceKeyTracker tracker;
    auto down=[](uint16_t k) { return GetAsyncKeyState(k) < 0; };
    while (!stopRequested_.load(std::memory_order_acquire)) {
        VoiceKeys cfg;
        { std::lock_guard<std::mutex> lock(keysMutex_); cfg=keys_; }
        if (!shortcutsActive_.load(std::memory_order_acquire)) cfg.enabled=false;
        const uint8_t mods=static_cast<uint8_t>(down(0x11) | (down(0x12)<<1) |
            (down(0x10)<<2) | ((down(0x5b)||down(0x5c))<<3));
        const auto e=tracker.update(cfg, mods, down);
        if(e.voice>=0) selectVoice(static_cast<unsigned>(e.voice));
        echoHeld_.store(e.echo,std::memory_order_release);
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    echoHeld_.store(false,std::memory_order_release);
}

void WorkerClient::setEnabled(const bool enabled) noexcept""")
change("src/RVCRealtime.h",'#include "WorkerClient.hpp"','#include "WorkerClient.hpp"\n#include "OfficialMdaDelay.hpp"')
change("src/RVCRealtime.h","  rvc::WorkerClient mWorker;","  rvc::WorkerClient mWorker;\n  rvc::OfficialMdaDelay mOfficialDelay;")
change("src/RVCRealtime.cpp","  mWorker.setSampleRate(sampleRate);","  mWorker.setSampleRate(sampleRate);\n  mOfficialDelay.reset(static_cast<unsigned>(sampleRate));\n  mWorker.setShortcutActive(true);")
change("src/RVCRealtime.cpp","      if (outputs[channel] != source)\n        std::memcpy(outputs[channel], source, static_cast<size_t>(nFrames) * sizeof(sample));\n    }\n  };","      if (outputs[channel] != source)\n        std::memcpy(outputs[channel], source, static_cast<size_t>(nFrames) * sizeof(sample));\n    }\n    mOfficialDelay.process(outputs, nOut, nFrames, mWorker.echoHeld());\n  };")
change("src/RVCRealtime.cpp","  // Copy to any extra connected outputs beyond stereo.","  mOfficialDelay.process(outputs, nOut, nFrames, mWorker.echoHeld());\n  // Copy to any extra connected outputs beyond stereo.")
print("Stage 04: no new VST host parameters, official SDK delay defaults")
