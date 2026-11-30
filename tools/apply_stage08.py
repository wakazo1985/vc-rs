"""Apply Stage 08 only after Stage 07; source is a disposable pinned checkout."""
import sys
from pathlib import Path

root=Path(sys.argv[1]).resolve()
src=root/"RVCRealtimeVST/src"
p=src/"RVCRealtime.h"
s=p.read_text(encoding="utf-8")
if "bool SelectCharacter(unsigned slot" not in s:
    raise RuntimeError("Stage 07 not applied")
pairs=[
    ('#include "WorkerClient.hpp"', '#include "WorkerClient.hpp"\n#include "ShortcutController.hpp"'),
    ('  bool CharacterWorkerReady() const noexcept { return mWorker.characterReady(); }', '''  bool CharacterWorkerReady() const noexcept { return mWorker.characterReady(); }
  struct ShortcutProfile {
    std::string model, index;
    rvc::WorkerClient::CharacterProfile settings;
  };
  // Explicit caller configuration. No default keys or invented profile values.
  bool ConfigureShortcuts(const voicebank::Keys& keys, std::array<ShortcutProfile,4> profiles)
  {
    return mShortcuts.start(keys,[this,profiles=std::move(profiles)](unsigned slot) {
      if (slot==0) return SelectCharacter(0);
      const auto& p=profiles.at(slot-1);
      return SelectCharacter(slot,p.model,p.index,p.settings);
    });
  }
  void StopShortcuts() { mShortcuts.stop(); }
  bool EchoKeyHeld() const noexcept { return mShortcuts.echoHeld(); }
  bool ShortcutsActive() const noexcept { return mShortcuts.active(); }
  bool ShortcutError() const noexcept { return mShortcuts.failed(); }'''),
    ('  RVCRealtime(const RVCRealtime&) = delete;', '''  // Last member: stops keyboard threads before WorkerClient destruction.
  voicebank::ShortcutController mShortcuts;
  RVCRealtime(const RVCRealtime&) = delete;''')
]
for old,new in pairs:
    if s.count(old)!=1: raise RuntimeError("Patch context mismatch: "+old)
    s=s.replace(old,new,1)
p.write_text(s,encoding="utf-8")
(src/"ShortcutController.hpp").write_bytes((Path(__file__).parent/"ShortcutController.hpp").read_bytes())
print("Stage 08 shortcut event adapter added; no audio or timing changes.")
