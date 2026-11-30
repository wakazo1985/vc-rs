"""Apply narrowly scoped stage 07 adapter to a disposable pinned upstream checkout."""
from pathlib import Path
import subprocess
import sys

root=Path(sys.argv[1]).resolve()
assert subprocess.check_output(["git","-C",str(root),"rev-parse","HEAD"],text=True).strip()=="81eed5e8f68b6bed1789f682fe78cdd324495afc"
src=root/"RVCRealtimeVST/src"
def edit(name, replacements):
    p=src/name
    s=p.read_text(encoding="utf-8")
    for old,new in replacements:
        if s.count(old)!=1:
            raise RuntimeError(f"{name}: expected unique match: {old}")
        s=s.replace(old,new,1)
    p.write_text(s,encoding="utf-8")

edit("WorkerClient.hpp",[
("#include <mutex>","#include <mutex>\n#include <optional>"),
("    void setPath(StateId id, const char* value);",'''    void setPath(StateId id, const char* value);
    struct CharacterProfile {
        float pitch, indexRate, rmsMix;
        unsigned f0Method;
    };
    // Called from the control thread, never from ProcessBlock.
    // Slot 0 = original, 1–4 = distinct character selections.
    bool selectCharacter(unsigned slot, const std::string& model = {},
                         const std::string& index = {},
                         std::optional<CharacterProfile> profile = std::nullopt);
    int characterSlot() const noexcept { return characterSlot_.load(std::memory_order_acquire); }
    uint64_t requestedVersion() const noexcept { return configVersion_.load(std::memory_order_acquire); }
    bool characterReady() const noexcept { return characterSlot() > 0 && isReady(); }'''),
("return ready_.load(std::memory_order_acquire);","return ready_.load(std::memory_order_acquire) && readyVersion_.load(std::memory_order_acquire) == requestedVersion();"),
("    bool processOneBlock();","    bool processOneBlock(uint64_t version, const std::optional<CharacterProfile>& profile);"),
("    Paths paths_;",'''    Paths paths_;
    std::optional<CharacterProfile> characterProfile_;
    std::atomic<int> characterSlot_ {-1}; // -1: original manual plugin controls
    std::atomic<uint64_t> readyVersion_ {0};
    // Nonblocking exclusion only against the original resetUnsafe operation.
    std::atomic_flag ringAccess_ = ATOMIC_FLAG_INIT;''')
])
edit("WorkerClient.cpp",[
("    if (enabled_.exchange(enabled, std::memory_order_acq_rel) != enabled)",'''    const bool leftCharacterMode = characterSlot_.exchange(-1, std::memory_order_acq_rel) >= 0;
    if (enabled_.exchange(enabled, std::memory_order_acq_rel) != enabled || leftCharacterMode)'''),
("    configVersion_.fetch_add(1, std::memory_order_release);\n}\n\nstd::size_t WorkerClient::pushInput",'''    characterSlot_.store(-1, std::memory_order_release);
    configVersion_.fetch_add(1, std::memory_order_release);
}

bool WorkerClient::selectCharacter(unsigned slot, const std::string& model,
                                   const std::string& index,
                                   std::optional<CharacterProfile> profile)
{
    if (slot > 4) return false;
    // Official parameter ranges. Do not fill missing per-character values.
    if (slot && (!profile || model.empty() ||
        !std::isfinite(profile->pitch) || profile->pitch < -24 || profile->pitch > 24 ||
        std::floor(profile->pitch) != profile->pitch ||
        !std::isfinite(profile->indexRate) || profile->indexRate < 0 || profile->indexRate > 1 ||
        !std::isfinite(profile->rmsMix) || profile->rmsMix < 0 || profile->rmsMix > 1 ||
        profile->f0Method > 2 || (profile->indexRate != 0 && index.empty()))) return false;
    std::lock_guard<std::mutex> lock(pathsMutex_);
    const int previous = characterSlot_.load(std::memory_order_acquire);
    if (previous == static_cast<int>(slot)) {
        if (!slot) return true;
        if (paths_.model == model && paths_.index == index && characterProfile_ &&
            characterProfile_->pitch == profile->pitch &&
            characterProfile_->indexRate == profile->indexRate &&
            characterProfile_->rmsMix == profile->rmsMix &&
            characterProfile_->f0Method == profile->f0Method) return true;
    }
    // Invalidate old audio before publishing the new selection.
    ready_.store(false, std::memory_order_release);
    if (slot) {
        paths_.model = model;
        paths_.index = index;
        characterProfile_ = profile;
    } else {
        characterProfile_.reset();
    }
    characterSlot_.store(static_cast<int>(slot), std::memory_order_release);
    enabled_.store(slot != 0, std::memory_order_release);
    configVersion_.fetch_add(1, std::memory_order_release);
    return true;
}

std::size_t WorkerClient::pushInput'''),
("    if (!isReady())\n        return 0;\n    const std::size_t pushed = inputRing_.push(samples, count);",'''    const auto version = requestedVersion();
    if (ringAccess_.test_and_set(std::memory_order_acquire)) return 0;
    const std::size_t pushed = isReady() && version == requestedVersion() ? inputRing_.push(samples, count) : 0;
    ringAccess_.clear(std::memory_order_release);'''),
("    if (!isReady())\n        return 0;\n    return outputRing_.pop(samples, count);",'''    const auto version = requestedVersion();
    if (ringAccess_.test_and_set(std::memory_order_acquire)) return 0;
    const auto read = isReady() && version == requestedVersion() ? outputRing_.pop(samples, count) : 0;
    ringAccess_.clear(std::memory_order_release);
    return version == requestedVersion() && isReady() ? read : 0;'''),
("bool WorkerClient::processOneBlock()","bool WorkerClient::processOneBlock(uint64_t version, const std::optional<CharacterProfile>& profile)"),
("    if (!ipc_ || !ipc_->view)\n        return false;","    if (!ipc_ || !ipc_->view)\n        return false;\n    if (version != requestedVersion()) return true;"),
("parameters_[kParamPitch].load(std::memory_order_relaxed));","profile ? profile->pitch : parameters_[kParamPitch].load(std::memory_order_relaxed));"),
("parameters_[kParamIndexRate].load(std::memory_order_relaxed));","profile ? profile->indexRate : parameters_[kParamIndexRate].load(std::memory_order_relaxed));"),
("parameters_[kParamRmsMix].load(std::memory_order_relaxed));","profile ? profile->rmsMix : parameters_[kParamRmsMix].load(std::memory_order_relaxed));"),
("static_cast<uint32_t>(std::round(parameters_[kParamF0Method].load(std::memory_order_relaxed))));","profile ? static_cast<uint32_t>(profile->f0Method) : static_cast<uint32_t>(std::round(parameters_[kParamF0Method].load(std::memory_order_relaxed))));"),
("    inferMs_.store(readAt<float>(ipc_->view, 56), std::memory_order_relaxed);","    if (version != requestedVersion()) return true;\n    inferMs_.store(readAt<float>(ipc_->view, 56), std::memory_order_relaxed);"),
("    uint64_t activeVersion = 0;","    uint64_t activeVersion = 0;\n    std::optional<CharacterProfile> activeProfile;"),
("            const Paths paths = pathsSnapshot();",'''            Paths paths;
            {
                std::lock_guard<std::mutex> lock(pathsMutex_);
                if (requestedVersion != configVersion_.load(std::memory_order_acquire)) continue;
                paths = paths_;
                activeProfile = characterSlot_.load(std::memory_order_acquire) > 0 ? characterProfile_ : std::nullopt;
            }'''),
("            if (workerState == kStatusReady) {","            if (workerState == kStatusReady && !ringAccess_.test_and_set(std::memory_order_acquire)) {"),
("                ready_.store(true, std::memory_order_release);","                readyVersion_.store(activeVersion, std::memory_order_release);\n                ready_.store(true, std::memory_order_release);\n                ringAccess_.clear(std::memory_order_release);"),
("        if (!processOneBlock()) {","        if (!processOneBlock(activeVersion, activeProfile)) {")
])
edit("RVCRealtime.h",[
("  RVCRealtime(const InstanceInfo& info);",'''  RVCRealtime(const InstanceInfo& info);
  // Control-side entry point; key/HTTP callers will be connected separately.
  bool SelectCharacter(unsigned slot, const std::string& model = {},
                       const std::string& index = {},
                       std::optional<rvc::WorkerClient::CharacterProfile> profile = std::nullopt)
  { return mWorker.selectCharacter(slot, model, index, profile); }
  int SelectedCharacter() const noexcept { return mWorker.characterSlot(); }
  bool CharacterWorkerReady() const noexcept { return mWorker.characterReady(); }''')
])
edit("RVCRealtime.cpp",[
("  const bool requested = GetParam(kEngine)->Bool();","  const int character = mWorker.characterSlot();\n  const bool requested = character < 0 ? GetParam(kEngine)->Bool() : character > 0;")
])
print("Stage 07 adapter applied; no inference, ring implementation, buffer size or DSP coefficient changed.")
