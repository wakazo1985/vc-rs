"""Connect loopback control to the same WorkerClient and key state; no DSP changes."""
from pathlib import Path
import shutil
import sys
root=Path(sys.argv[1]).resolve()/"RVCRealtimeVST"
project=Path(__file__).resolve().parent
def change(path,old,new):
    f=root/path
    s=f.read_text(encoding="utf-8")
    if s.count(old)!=1:raise RuntimeError(f"Source mismatch: {path}: {old}")
    f.write_text(s.replace(old,new,1),encoding="utf-8")
for name in ("ControlServer.hpp","ControlServer.cpp"):
    shutil.copy2(project/name,root/"src"/name)
html=(project/"control.html").read_text(encoding="utf-8")
assert ')VBHTML"' not in html
(root/"src"/"ControlHtml.hpp").write_text('#pragma once\nstatic constexpr char kControlHtml[]=R"VBHTML('+html+')VBHTML";\n',encoding="utf-8")
shutil.copy2(project/"control.html",root/"worker"/"control.html")
change("src/RVCRealtime.h",'#include "HeldEcho.hpp"','#include "HeldEcho.hpp"\n#include "ControlServer.hpp"')
change("src/RVCRealtime.h","  voicebank::HeldEcho mEcho;","  voicebank::HeldEcho mEcho;\n  voicebank::ControlServer mControl{\n    [this]{return mWorker.selectedVoice();},[this](unsigned slot){mWorker.selectVoice(slot);},\n    [this]{return mKeys.echoHeld();},[this]{return mWorker.isReady();},\n    [this]{return mKeys.keyMap();},[this](const voicebank::KeyMap& keys){return mKeys.setKeys(keys);}};")
# Keep the official validation/error label intact; use the existing subtitle for the URL.
change("src/RVCRealtime.h","  kCtrlIndexName\n","  kCtrlIndexName,\n  kCtrlControlUrl\n")
change("src/RVCRealtime.cpp",'''    graphics->AttachControl(new ITextControl(IRECT(30, 50, 420, 76), "VOICE CONVERSION / CUDA BRIDGE",
                                              IText(12.f, IColor(255, 85, 89, 90), "Roboto-Regular", EAlign::Near)));''','''    graphics->AttachControl(new ITextControl(IRECT(30, 50, 540, 76),
#if defined(VST3_API)
                                              mControl.status(),
#else
                                              "VOICE CONVERSION / CUDA BRIDGE",
#endif
                                              IText(12.f, IColor(255, 85, 89, 90), "Roboto-Regular", EAlign::Near)), kCtrlControlUrl);''')
change("src/RVCRealtime.cpp","  if (auto* status = GetUI()->GetControlWithTag(kCtrlStatus))","  #if defined(VST3_API)\n  if (auto* url = GetUI()->GetControlWithTag(kCtrlControlUrl))\n    url->As<ITextControl>()->SetStr(mControl.status());\n  #endif\n  if (auto* status = GetUI()->GetControlWithTag(kCtrlStatus))")
with (root/"CMakeLists.txt").open("a",encoding="utf-8") as f:f.write('\nif(TARGET RVCRealtime-vst3)\n    target_sources(RVCRealtime-vst3 PRIVATE src/ControlServer.cpp)\n    target_link_libraries(RVCRealtime-vst3 PRIVATE ws2_32)\nendif()\n')
# Official packaging copies only one worker file. Add our resources without changing tests.
anchor='Copy-Item -Force (Join-Path $Root "worker\\rvc_worker.py") (Join-Path $LooseVst3Worker "rvc_worker.py")'
change("scripts/build.ps1",anchor,anchor+'\nforeach ($File in @("voice_session.py","Export-VoiceRegistration.ps1","Register-VoiceModels.ps1","VoiceBank_Model_Originals.json","Official_Inference_Assets.json","control.html")) {\n    Copy-Item -LiteralPath (Join-Path $Root "worker\\$File") -Destination (Join-Path $LooseVst3Worker $File) -Force\n}\n')
print("Loopback control and VST3 resources added.")
