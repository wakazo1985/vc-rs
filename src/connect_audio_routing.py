"""Stage 06 rebuild on the stage 05 baseline, using pinned iPlug2 queue directly."""
from pathlib import Path
import shutil
import sys
vst=Path(sys.argv[1]).resolve()/"RVCRealtimeVST"
src=Path(__file__).resolve().parent
def edit(path,before,after):
    p=vst/path
    s=p.read_text(encoding="utf-8")
    if s.count(before)!=1:raise RuntimeError(f"Unexpected upstream context: {path}: {before[:80]}")
    p.write_text(s.replace(before,after,1),encoding="utf-8")
shutil.copy2(src/"AudioPackets.hpp",vst/"src"/"AudioPackets.hpp")
h="src/WorkerClient.hpp"
c="src/WorkerClient.cpp"
edit(h,'#include "SpscRing.hpp"','#include "SpscRing.hpp"\n#include "AudioPackets.hpp"')
edit(h,'''    void selectVoice(uint32_t slot) noexcept { if (slot <= 4) selectedSlot_.store(slot, std::memory_order_release); }
    uint32_t selectedVoice() const noexcept { return selectedSlot_.load(std::memory_order_acquire); }''','''    void selectVoice(uint32_t slot) noexcept {selection_.select(slot);}
    uint64_t selectionEpoch() const noexcept {return selection_.get();}
    uint32_t selectedVoice() const noexcept {return voicebank::SelectionEpoch::slot(selectionEpoch());}''')
edit(h,"    std::atomic<uint32_t> selectedSlot_ {0};","    voicebank::SelectionEpoch selection_;")
edit(h,"    SpscFloatRing inputRing_ {kRingCapacity};\n    SpscFloatRing outputRing_ {kRingCapacity};","    voicebank::AudioPackets incoming_ {static_cast<int>(kRingCapacity/voicebank::Packet::frames)};\n    voicebank::AudioPackets outgoing_ {static_cast<int>(kRingCapacity/voicebank::Packet::frames)};\n    uint64_t pendingEpoch_=0;\n    size_t pendingFrames_=0;")
edit(h,"    std::size_t pushInput(const float* samples, std::size_t count) noexcept;\n    std::size_t popOutput(float* samples, std::size_t count) noexcept;","    std::size_t pushInput(const float* samples, std::size_t count, uint64_t epoch=0) noexcept;\n    std::size_t popOutput(float* samples, std::size_t count, uint64_t epoch=0) noexcept;")
edit(c,'''std::size_t WorkerClient::pushInput(const float* const samples, const std::size_t count) noexcept
{
    if (!isReady())
        return 0;
    const std::size_t pushed = inputRing_.push(samples, count);
    if (pushed != count)
        droppedBlocks_.fetch_add(1, std::memory_order_relaxed);
    return pushed;
}''','''std::size_t WorkerClient::pushInput(const float* samples, std::size_t count, uint64_t epoch) noexcept
{
    if(!epoch)epoch=selectionEpoch();
    if(!isReady()||epoch!=selectionEpoch())return 0;
    const auto n=incoming_.publish(samples,count,epoch);
    if(n!=count){
        droppedBlocks_.fetch_add(1,std::memory_order_relaxed);
        selection_.discontinuity(epoch);
    }
    return n;
}''')
edit(c,'''std::size_t WorkerClient::popOutput(float* const samples, const std::size_t count) noexcept
{
    if (!isReady())
        return 0;
    return outputRing_.pop(samples, count);
}''','''std::size_t WorkerClient::popOutput(float* samples, std::size_t count, uint64_t epoch) noexcept
{
    if(!epoch)epoch=selectionEpoch();
    // Bound callback cleanup: at most 64 stale packets per call.
    // Never consume a newer epoch on behalf of an older callback.
    const bool valid=isReady()&&epoch==selectionEpoch();
    return outgoing_.take(samples,valid?count:0,epoch,64);
}''')
edit(c,"    ready_.store(false, std::memory_order_release);\n    if (ipc_ && ipc_->view","    ready_.store(false, std::memory_order_release);\n    selection_.restart();\n    pendingFrames_=0;\n    if (ipc_ && ipc_->view")
edit(c,'''    const uint32_t frames = blockFrames_.load(std::memory_order_relaxed);
    if (inputRing_.readable() < frames)
        return true;
    if (requestBuffer_.size() < frames) {
        requestBuffer_.resize(frames);
        responseBuffer_.resize(frames);
    }
    if (inputRing_.pop(requestBuffer_.data(), frames) != frames)
        return true;''','''    const auto epoch=selectionEpoch();
    const uint32_t frames=blockFrames_.load(std::memory_order_relaxed);
    if(pendingEpoch_!=epoch){pendingEpoch_=epoch;pendingFrames_=0;}
    if(requestBuffer_.size()<frames){requestBuffer_.resize(frames);responseBuffer_.resize(frames);}
    pendingFrames_+=incoming_.take(requestBuffer_.data()+pendingFrames_,frames-pendingFrames_,epoch,8192);
    if(pendingFrames_!=frames)return true;
    pendingFrames_=0;
    if(epoch!=selectionEpoch())return true;''')
edit(c,"    writeAt<uint32_t>(ipc_->view, 68, selectedVoice()); // optional routing metadata, unused in upstream v1","    writeAt<uint32_t>(ipc_->view,68,voicebank::SelectionEpoch::slot(epoch));\n    writeAt<uint64_t>(ipc_->view,72,epoch);")
edit(c,'''    if (outputRing_.push(responseBuffer_.data(), frames) != frames)
        droppedBlocks_.fetch_add(1, std::memory_order_relaxed);''','''    if(epoch!=selectionEpoch()||!isReady())return true;
    if(outgoing_.publish(responseBuffer_.data(),frames,epoch)!=frames){
        droppedBlocks_.fetch_add(1,std::memory_order_relaxed);
        selection_.discontinuity(epoch);
    }''')
edit(c,'''                inputRing_.resetUnsafe();
                outputRing_.resetUnsafe();
                outputRing_.pushZeros(latencyFrames_.load(std::memory_order_relaxed));''','''                // No cross-thread reset: consumers reject older epochs.
                pendingFrames_=0;''')
edit(c,"        if (inputRing_.readable() < blockFrames_.load(std::memory_order_relaxed))\n            std::this_thread::sleep_for(std::chrono::milliseconds(1));","        std::this_thread::sleep_for(std::chrono::milliseconds(1));")
edit("worker/rvc_worker.py",'selection.render(read_value(shared, 68, "I"), input_view[:frames])','selection.render(read_value(shared, 68, "I"), input_view[:frames], read_value(shared, 72, "Q"))')
# Keep stage 05, official VST parameter identity and stage 04 echo unchanged.
p=vst/"src/RVCRealtime.cpp"
s=p.read_text(encoding="utf-8")
marker="  // Mono-safe passthrough:"
start=s.index(marker)
end=s.index("\n}\n#endif",start)
upstream=s[start:end]
route=r'''#if defined(VST3_API)
  const auto epoch=mWorker.selectionEpoch();
  if(voicebank::SelectionEpoch::slot(epoch)==0){
    mWorker.popOutput(nullptr,0,epoch);
    for(int channel=0;channel<nOut;++channel){
      const sample* input=inputs[std::min(channel,nIn-1)];
      if(outputs[channel]!=input)std::memcpy(outputs[channel],input,nFrames*sizeof(sample));
    }
    return;
  }
  if(nFrames>static_cast<int>(mMonoInput.size())||!mWorker.isReady()){
    mWorker.popOutput(nullptr,0,epoch);
    for(int channel=0;channel<nOut;++channel)std::fill_n(outputs[channel],nFrames,sample{});
    return;
  }
  for(int frame=0;frame<nFrames;++frame){
    mMonoInput[frame]=static_cast<float>(0.5*(inputs[0][frame]+inputs[nIn>1?1:0][frame]));
  }
  mWorker.pushInput(mMonoInput.data(),nFrames,epoch);
  const auto got=mWorker.popOutput(mWetOutput.data(),nFrames,epoch);
  std::fill_n(mWetOutput.data()+got,nFrames-got,0.0f);
  const auto gain=static_cast<float>(std::pow(10.0,GetParam(kOutputGain)->Value()/20.0));
  if(epoch!=mWorker.selectionEpoch()||!mWorker.isReady())std::fill_n(mWetOutput.data(),nFrames,0.0f);
  for(int channel=0;channel<nOut;++channel)
    for(int frame=0;frame<nFrames;++frame)outputs[channel][frame]=static_cast<sample>(mWetOutput[frame]*gain);
#else
'''+upstream+"\n#endif"
p.write_text(s[:start]+route+s[end:],encoding="utf-8")
# Enable existing validated upstream engine path automatically after loading saved configuration.
edit("src/RVCRealtime.cpp","  mWorker.setPath(rvc::kStatePythonPath, mPythonPath.Get());\n  SyncParametersToWorker();","  mWorker.setPath(rvc::kStatePythonPath, mPythonPath.Get());\n#if defined(VST3_API)\n  GetParam(kEngine)->Set(1.0);\n#endif\n  SyncParametersToWorker();")
edit("src/RVCRealtime.cpp","  startPos = UnserializeParams(chunk, startPos);\n  SyncParametersToWorker();","  startPos = UnserializeParams(chunk, startPos);\n#if defined(VST3_API)\n  GetParam(kEngine)->Set(1.0);\n#endif\n  SyncParametersToWorker();")
edit("src/RVCRealtime.cpp","void RVCRealtime::StopEngineForPathChange()\n{\n  mWorker.setEnabled(false);","void RVCRealtime::StopEngineForPathChange()\n{\n#if defined(VST3_API)\n  GetParam(kEngine)->Set(1.0);\n  OnParamChange(kEngine);\n  SendParameterValueFromAPI(kEngine,GetParam(kEngine)->Value(),false);\n  SaveUserConfiguration();\n  return;\n#endif\n  mWorker.setEnabled(false);")
# Standalone worker smoke also compiles WorkerClient. Add only SDK include paths.
with (vst/"CMakeLists.txt").open("a",encoding="utf-8") as f:
    f.write('\nforeach(t RVCRealtime-vst2 RVCRealtime-vst3 rvc-worker-smoke)\n    if(TARGET \${t})\n        target_include_directories(\${t} PRIVATE "\${IPLUG2_DIR}/IPlug" "\${IPLUG2_DIR}/WDL")\n    endif()\nendforeach()\n'.replace("\\$","$"))
print("Official iPlug2 queue connected; new packet/epoch adapter only.")
