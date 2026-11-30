"""Add held echo adapter after stage 07/08 without modifying the original voice algorithm."""
from pathlib import Path
import sys
src=Path(sys.argv[1]).resolve()/"RVCRealtimeVST/src"
def edit(name,pairs):
    p=src/name
    text=p.read_text(encoding="utf-8")
    for old,new in pairs:
        if text.count(old)!=1: raise RuntimeError(name+": context mismatch "+old)
        text=text.replace(old,new,1)
    p.write_text(text,encoding="utf-8")
edit("RVCRealtime.h",[
    ('#include "ShortcutController.hpp"','#include "ShortcutController.hpp"\n#include "HeldEcho.hpp"'),
    ("  void ProcessBlock(sample** inputs, sample** outputs, int nFrames) override;",
     "  void ProcessBlock(sample** inputs, sample** outputs, int nFrames) override;\n  void ProcessVoiceBlock(sample** inputs, sample** outputs, int nFrames);"),
    ("  voicebank::ShortcutController mShortcuts;","  voicebank::HeldEcho mHeldEcho;\n  voicebank::ShortcutController mShortcuts;")
])
edit("RVCRealtime.cpp",[
    ("  mWorker.setSampleRate(sampleRate);","  mWorker.setSampleRate(sampleRate);\n  mHeldEcho.prepare(sampleRate);"),
    ("void RVCRealtime::ProcessBlock(sample** inputs, sample** outputs, const int nFrames)\n{",
     """void RVCRealtime::ProcessBlock(sample** inputs, sample** outputs, const int nFrames)
{
  ProcessVoiceBlock(inputs, outputs, nFrames);
  mHeldEcho.process(outputs, NOutChansConnected(), nFrames, EchoKeyHeld() && NInChansConnected()>0);
}

void RVCRealtime::ProcessVoiceBlock(sample** inputs, sample** outputs, const int nFrames)
{""")
])
(src/"HeldEcho.hpp").write_bytes((Path(__file__).parent/"HeldEcho.hpp").read_bytes())
print("Stage 09 echo adapter applied; voice conversion body unchanged.")
