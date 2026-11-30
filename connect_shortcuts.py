"""Stage 04: connect keyboard control only. No changes to audio or model processing."""
from pathlib import Path
import hashlib
import shutil
import sys

project=Path(__file__).resolve().parent
vst=Path(sys.argv[1]).resolve()/"RVCRealtimeVST"
tracked=("src/WorkerClient.cpp","src/WorkerClient.hpp","src/RVCRealtime.cpp","src/SpscRing.hpp",
         "src/RvcParameters.hpp","worker/rvc_worker.py","CMakeLists.txt")
before={name:hashlib.sha256((vst/name).read_bytes()).hexdigest() for name in tracked}
for name in ("ShortcutState.hpp","ShortcutMonitor.hpp"):
    shutil.copy2(project/name,vst/"src"/name)
p=vst/"src/RVCRealtime.h"
s=p.read_text(encoding="utf-8")
def change(old,new):
    global s
    if s.count(old)!=1:raise RuntimeError("Unexpected original header: "+old)
    s=s.replace(old,new,1)
change('#include "WorkerClient.hpp"','#include "WorkerClient.hpp"\n#if defined(VST3_API)\n#include "ShortcutMonitor.hpp"\n#endif')
change("  rvc::WorkerClient mWorker;","  rvc::WorkerClient mWorker;\n#if defined(VST3_API)\n  voicebank::ShortcutMonitor mShortcuts{mWorker};\n#endif")
p.write_text(s,encoding="utf-8")
assert before=={name:hashlib.sha256((vst/name).read_bytes()).hexdigest() for name in tracked}
print("Shortcut state connected. No DSP, echo algorithm, model or buffer changed.")
