"""Connect selection to official WorkerClient paths and IPC parameters only."""
from pathlib import Path
import json, shutil, sys

repo=Path(__file__).resolve().parent
vst=Path(sys.argv[1]).resolve()/"RVCRealtimeVST"
spec=json.loads((repo/"VoiceBank_Model_Originals.json").read_text(encoding="utf-8"))
# Null is not replaced with a guessed setting. Existing host parameters remain the fallback.
def optional(value):
    return "std::nullopt" if value is None else f"std::optional<float>{{{float(value):.8g}f}}" if "." in f"{float(value):.8g}" else f"std::optional<float>{{{float(value):.8g}.0f}}"
rows=[]
for name in ("toddler","girl","male_low","robot"):
    model=spec["models"][name]
    params=model["parameters"]
    assert params["f0_method"]=="rmvpe" and params["speaker_id"]==0
    rows.append("    {"+json.dumps(model["folder"])+", "+", ".join(optional(params[key]) for key in ("pitch_shift_semitones","index_rate","rms_mix_rate"))+"}")
(vst/"src"/"VoiceProfiles.hpp").write_text(
    "#pragma once\n#include <array>\n#include <optional>\nnamespace voicebank {\n"
    "struct Profile {const char* folder;std::optional<float> pitch,index,rms;};\n"
    "inline constexpr std::array<Profile,4> profiles{{\n"+",\n".join(rows)+"\n}};\n}\n",
    encoding="utf-8")
shutil.copy2(repo/"VoiceSelection.hpp",vst/"src"/"VoiceSelection.hpp")
def change(path,before,after):
    p=vst/path
    s=p.read_text(encoding="utf-8")
    if s.count(before)!=1:raise RuntimeError(f"Unexpected original context: {path}: {before[:80]}")
    p.write_text(s.replace(before,after,1),encoding="utf-8")
h="src/WorkerClient.hpp"
c="src/WorkerClient.cpp"
change(h,'#include "SpscRing.hpp"','#include "SpscRing.hpp"\n#include "VoiceSelection.hpp"')
change(h,"    void setPath(StateId id, const char* value);","    void setPath(StateId id, const char* value);\n    // Call from a control thread, not ProcessBlock. Uses existing models/ directory.\n    bool selectVoice(unsigned slot);\n    unsigned selectedVoice() const noexcept {return selectedVoice_.load(std::memory_order_acquire);}")
change(h,"    Paths paths_;","    Paths paths_;\n    voicebank::SelectionState selection_;\n    std::atomic<unsigned> selectedVoice_{0};\n    std::atomic<unsigned> modelVoice_{0};")
# Keep the existing single-worker lifecycle and path version mechanism.
change(c,"    case kStateModelPath: paths_.model = value; break;\n    case kStateIndexPath: paths_.index = value; break;","    case kStateModelPath: paths_.model = value; selection_.invalidateModel(); modelVoice_.store(0); break;\n    case kStateIndexPath: paths_.index = value; selection_.invalidateModel(); modelVoice_.store(0); break;")
anchor="std::size_t WorkerClient::pushInput("
change(c,anchor,'''bool WorkerClient::selectVoice(unsigned slot)
{
    if(slot>voicebank::profiles.size())return false;
    std::lock_guard<std::mutex> lock(pathsMutex_);
    if(slot==0 || !selection_.needsModel(slot)){
        selection_.commit(slot);
        selectedVoice_.store(slot,std::memory_order_release);
        return true;
    }
    // Derive the existing model root from the official configured PTH path.
    const auto model=std::filesystem::u8path(paths_.model);
    const auto models=model.parent_path().parent_path();
    if(models.filename()!=L"models"){
        setStatus(kStatusError,"Select a PTH inside models/<character> first");
        return false;
    }
    std::string error;
    const auto files=voicebank::resolveModel(models.parent_path(),slot,error);
    if(!files){setStatus(kStatusError,error);return false;}
    paths_.model=files->pth;
    paths_.index=files->index;
    selection_.commit(slot);
    modelVoice_.store(slot,std::memory_order_release);
    selectedVoice_.store(slot,std::memory_order_release);
    configVersion_.fetch_add(1,std::memory_order_release);
    return true;
}

'''+anchor)
# Overlay confirmed per-voice values at the existing IPC parameter write. Do not alter host parameters.
change(c,"    writeAt<float>(ipc_->view, 32, parameters_[kParamPitch].load(std::memory_order_relaxed));","    const auto voice=modelVoice_.load(std::memory_order_acquire);\n    const auto* profile=voice?&voicebank::profiles[voice-1]:nullptr;\n    writeAt<float>(ipc_->view, 32, profile?profile->pitch.value_or(parameters_[kParamPitch].load(std::memory_order_relaxed)):parameters_[kParamPitch].load(std::memory_order_relaxed));")
change(c,"    writeAt<float>(ipc_->view, 40, parameters_[kParamIndexRate].load(std::memory_order_relaxed));","    writeAt<float>(ipc_->view, 40, profile?profile->index.value_or(parameters_[kParamIndexRate].load(std::memory_order_relaxed)):parameters_[kParamIndexRate].load(std::memory_order_relaxed));")
change(c,"    writeAt<float>(ipc_->view, 44, parameters_[kParamRmsMix].load(std::memory_order_relaxed));","    writeAt<float>(ipc_->view, 44, profile?profile->rms.value_or(parameters_[kParamRmsMix].load(std::memory_order_relaxed)):parameters_[kParamRmsMix].load(std::memory_order_relaxed));")
change(c,"    writeAt<uint32_t>(ipc_->view, 64, static_cast<uint32_t>(std::round(parameters_[kParamF0Method].load(std::memory_order_relaxed))));","    writeAt<uint32_t>(ipc_->view, 64, profile?0u:static_cast<uint32_t>(std::round(parameters_[kParamF0Method].load(std::memory_order_relaxed))));")
# Original slot uses the existing passthrough implementation; do not alter DSP/mix/latency.
change("src/RVCRealtime.cpp","  if (nFrames > static_cast<int>(mMonoInput.size())) {","  #if defined(VST3_API)\n  if (mWorker.selectedVoice()==0) {passthrough();return;}\n  #endif\n  if (nFrames > static_cast<int>(mMonoInput.size())) {")
print("Official model path/IPC selection connected; official worker, buffers, processing, parameters and build scripts remain unchanged.")
