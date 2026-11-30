"""Generation-tagged routing and original-only bypass; preserve upstream inference and echo."""
from pathlib import Path
import shutil, sys
root=Path(sys.argv[1]).resolve()/"RVCRealtimeVST"
project=Path(__file__).resolve().parent
def change(path,old,new):
    f=root/path
    s=f.read_text(encoding="utf-8")
    if s.count(old)!=1:raise RuntimeError(f"Source mismatch: {path}: {old[:120]}")
    f.write_text(s.replace(old,new,1),encoding="utf-8")
shutil.copy2(project/"TaggedRing.hpp",root/"src"/"TaggedRing.hpp")
h="src/WorkerClient.hpp"
c="src/WorkerClient.cpp"
change(h,'#include "SpscRing.hpp"','#include "SpscRing.hpp"\n#include "TaggedRing.hpp"')
change(h,'''    void selectVoice(uint32_t slot) noexcept { if (slot <= 4) selectedSlot_.store(slot, std::memory_order_release); }
    uint32_t selectedVoice() const noexcept { return selectedSlot_.load(std::memory_order_acquire); }''','''    void selectVoice(uint32_t slot) noexcept;
    uint64_t voiceToken() const noexcept { return voiceToken_.load(std::memory_order_acquire); }
    uint32_t selectedVoice() const noexcept { return static_cast<uint32_t>(voiceToken() & 7); }''')
change(h,"    std::atomic<uint32_t> selectedSlot_ {0};","    std::atomic<uint64_t> voiceToken_ {8};\n    void invalidateVoice() noexcept;")
change(h,"    SpscFloatRing inputRing_ {kRingCapacity};\n    SpscFloatRing outputRing_ {kRingCapacity};","    voicebank::TaggedRing inputRing_ {kRingCapacity};\n    voicebank::TaggedRing outputRing_ {kRingCapacity};")
change(h,"    std::size_t pushInput(const float* samples, std::size_t count) noexcept;\n    std::size_t popOutput(float* samples, std::size_t count) noexcept;","    std::size_t pushInput(const float* samples, std::size_t count, uint64_t token=0) noexcept;\n    std::size_t popOutput(float* samples, std::size_t count, uint64_t token=0) noexcept;")
change(c,"void WorkerClient::setEnabled(const bool enabled) noexcept",'''void WorkerClient::selectVoice(uint32_t slot) noexcept
{
    if(slot>4)return;
    auto old=voiceToken();
    while((old&7)!=slot){
        const auto next=((old&~uint64_t{7})+8)|slot;
        if(voiceToken_.compare_exchange_weak(old,next,std::memory_order_acq_rel))return;
    }
}

void WorkerClient::invalidateVoice() noexcept
{
    voiceToken_.fetch_add(8,std::memory_order_acq_rel);
}

void WorkerClient::setEnabled(const bool enabled) noexcept''')
change(c,"std::size_t WorkerClient::pushInput(const float* const samples, const std::size_t count) noexcept\n{\n    if (!isReady())\n        return 0;\n    const std::size_t pushed = inputRing_.push(samples, count);","std::size_t WorkerClient::pushInput(const float* const samples, const std::size_t count, uint64_t token) noexcept\n{\n    if (!isReady())return 0;\n    if (!token)token=voiceToken();\n    if (token!=voiceToken())return 0;\n    const std::size_t pushed = inputRing_.push(samples, count, token);")
change(c,"std::size_t WorkerClient::popOutput(float* const samples, const std::size_t count) noexcept\n{\n    if (!isReady())\n        return 0;\n    return outputRing_.pop(samples, count);\n}","std::size_t WorkerClient::popOutput(float* const samples, const std::size_t count, uint64_t token) noexcept\n{\n    if(!token)token=voiceToken();\n    outputRing_.discardBefore(token);\n    if (!isReady()||token!=voiceToken())return 0;\n    return outputRing_.popMatching(samples,count,token);\n}")
change(c,"void WorkerClient::stopWorker()\n{\n    ready_.store(false, std::memory_order_release);","void WorkerClient::stopWorker()\n{\n    ready_.store(false, std::memory_order_release);\n    invalidateVoice();")
change(c,"    const uint32_t frames = blockFrames_.load(std::memory_order_relaxed);\n    if (inputRing_.readable() < frames)","    const uint64_t token=voiceToken();\n    inputRing_.discardBefore(token);\n    const uint32_t frames = blockFrames_.load(std::memory_order_relaxed);\n    if (inputRing_.readable() < frames)")
change(c,"    if (inputRing_.pop(requestBuffer_.data(), frames) != frames)\n        return true;","    if (inputRing_.popMatching(requestBuffer_.data(), frames, token, true) != frames)\n        return true;\n    if(token!=voiceToken())return true;")
change(c,"    writeAt<uint32_t>(ipc_->view, 68, selectedVoice()); // optional routing metadata, unused in upstream v1","    writeAt<uint32_t>(ipc_->view, 68, static_cast<uint32_t>(token&7));\n    writeAt<uint64_t>(ipc_->view, 72, token);")
change(c,"    if (outputRing_.push(responseBuffer_.data(), frames) != frames)","    if(token!=voiceToken()||!isReady())return true;\n    if (outputRing_.push(responseBuffer_.data(), frames, token) != frames)")
change(c,"                inputRing_.resetUnsafe();\n                outputRing_.resetUnsafe();\n                outputRing_.pushZeros(latencyFrames_.load(std::memory_order_relaxed));","                // Old generations are drained only by their respective consumers.\n                inputRing_.discardBefore(voiceToken());")
change("worker/rvc_worker.py",'selection.render(read_value(shared, 68, "I"), input_view[:frames])','selection.render(read_value(shared, 68, "I"), input_view[:frames], read_value(shared, 72, "Q"))')
# Stage 04 echo scope guard stays outside the voice branch.
p=root/"src/RVCRealtime.cpp"
s=p.read_text(encoding="utf-8")
start=s.index("  // Mono-safe passthrough:")
end=s.index("\n}\n#endif",start)
old=s[start:end]
new=r'''#if defined(VST3_API)
  const uint64_t token=mWorker.voiceToken();
  if((token&7)==0){
    // Original is immediate, untouched, and never enters the conversion queue.
    for(int ch=0;ch<nOut;++ch){
      const sample* src=inputs[std::min(ch,nIn-1)];
      if(outputs[ch]!=src)std::memcpy(outputs[ch],src,static_cast<size_t>(nFrames)*sizeof(sample));
    }
    return;
  }
  if(nFrames>static_cast<int>(mMonoInput.size())||!mWorker.isReady()){
    for(int ch=0;ch<nOut;++ch)std::fill_n(outputs[ch],nFrames,sample{0});
    return;
  }
  const sample* inL=inputs[0];
  const sample* inR=inputs[nIn>1?1:0];
  for(int i=0;i<nFrames;++i)mMonoInput[i]=static_cast<float>(0.5*(inL[i]+inR[i]));
  mWorker.pushInput(mMonoInput.data(),static_cast<size_t>(nFrames),token);
  const auto got=mWorker.popOutput(mWetOutput.data(),static_cast<size_t>(nFrames),token);
  std::fill(mWetOutput.begin()+static_cast<ptrdiff_t>(got),mWetOutput.begin()+nFrames,0.0f);
  if(token!=mWorker.voiceToken()||!mWorker.isReady())std::fill_n(mWetOutput.data(),nFrames,0.0f);
  const float gain=static_cast<float>(std::pow(10.0,GetParam(kOutputGain)->Value()/20.0));
  for(int ch=0;ch<nOut;++ch)for(int i=0;i<nFrames;++i)outputs[ch][i]=static_cast<sample>(mWetOutput[i]*gain);
#else
'''+old+"\n#endif"
p.write_text(s[:start]+new+s[end:],encoding="utf-8")
# Set engine on when saved paths are valid, including restored host state. Selection starts at original.
change("src/RVCRealtime.cpp","  mWorker.setPath(rvc::kStatePythonPath, mPythonPath.Get());\n  SyncParametersToWorker();","  mWorker.setPath(rvc::kStatePythonPath, mPythonPath.Get());\n#if defined(VST3_API)\n  GetParam(kEngine)->Set(1.0);\n#endif\n  SyncParametersToWorker();")
change("src/RVCRealtime.cpp","  startPos = UnserializeParams(chunk, startPos);\n  SyncParametersToWorker();","  startPos = UnserializeParams(chunk, startPos);\n#if defined(VST3_API)\n  GetParam(kEngine)->Set(1.0);\n#endif\n  SyncParametersToWorker();")
change("src/RVCRealtime.cpp","void RVCRealtime::StopEngineForPathChange()\n{\n  mWorker.setEnabled(false);","void RVCRealtime::StopEngineForPathChange()\n{\n#if defined(VST3_API)\n  GetParam(kEngine)->Set(1.0);\n  OnParamChange(kEngine);\n  SendParameterValueFromAPI(kEngine,GetParam(kEngine)->Value(),false);\n  SaveUserConfiguration();\n  return;\n#endif\n  mWorker.setEnabled(false);")
print("Generation routing and automatic engine enablement integrated; no inference or echo algorithm changes.")
