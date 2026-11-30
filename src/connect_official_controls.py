"""Connect keys and original SDK delay to pinned VST source after stage 03."""
from pathlib import Path
import shutil
import sys
root=Path(sys.argv[1]).resolve()/ "RVCRealtimeVST"
project=Path(__file__).resolve().parent
def change(path,old,new):
    f=root/path
    s=f.read_text(encoding="utf-8")
    if s.count(old)!=1: raise RuntimeError(f"Source mismatch: {path}: {old}")
    f.write_text(s.replace(old,new,1),encoding="utf-8")
for name in ("VoiceKeys.hpp","HeldEcho.hpp"):
    shutil.copy2(project/name,root/"src"/name)
change("src/RVCRealtime.h",'#include "WorkerClient.hpp"','#include "WorkerClient.hpp"\n#if defined(VST3_API)\n#include "VoiceKeys.hpp"\n#include "HeldEcho.hpp"\n#endif')
change("src/RVCRealtime.h","  rvc::WorkerClient mWorker;","  rvc::WorkerClient mWorker;\n#if defined(VST3_API)\n  voicebank::VoiceKeys mKeys{mWorker};\n  voicebank::HeldEcho mEcho;\n#endif")
change("src/RVCRealtime.cpp","  ResizeBuffers(blockSize, sampleRate);","  ResizeBuffers(blockSize, sampleRate);\n#if defined(VST3_API)\n  mEcho.prepare(sampleRate, static_cast<int>(mMonoInput.size()));\n#endif")
# Apply held effect once at the output of every valid audio path, including F7.
change("src/RVCRealtime.cpp","  const int nOut = NOutChansConnected();\n  if (nFrames <= 0 || nOut <= 0)\n    return;","  const int nOut = NOutChansConnected();\n  if (nFrames <= 0 || nOut <= 0)\n    return;\n#if defined(VST3_API)\n  const bool held = mKeys.echoHeld();\n  struct EchoOnExit {\n    voicebank::HeldEcho& echo; sample** out; int channels,frames; bool held;\n    ~EchoOnExit(){echo.apply(out,channels,frames,held);}\n  } echoOnExit{mEcho,outputs,nOut,nFrames,held};\n#endif")
# Only the Wave Link VST3 target links SDK echo. VST2 compatibility remains unchanged.
cmake=r'''
if(TARGET RVCRealtime-vst3)
    set(VOICEBANK_SDK "\${CMAKE_CURRENT_SOURCE_DIR}/third_party/vst3sdk")
    set(VOICEBANK_MDA "\${VOICEBANK_SDK}/public.sdk/samples/vst/mda-vst3/source")
    target_include_directories(RVCRealtime-vst3 PRIVATE "\${VOICEBANK_MDA}")
    target_sources(RVCRealtime-vst3 PRIVATE
        "\${VOICEBANK_MDA}/mdaDelayProcessor.cpp"
        "\${VOICEBANK_MDA}/mdaBaseProcessor.cpp"
        "\${VOICEBANK_SDK}/public.sdk/source/vst/vstaudioeffect.cpp"
        "\${VOICEBANK_SDK}/public.sdk/source/vst/utility/vst2persistence.cpp"
        "\${VOICEBANK_SDK}/base/source/fstreamer.cpp"
        "\${VOICEBANK_SDK}/base/source/fbuffer.cpp")
endif()
'''.replace("\\$","$")
with (root/"CMakeLists.txt").open("a",encoding="utf-8") as f:f.write(cmake)
print("Added key-state adapter and original SDK DelayProcessor; no host parameters added.")
