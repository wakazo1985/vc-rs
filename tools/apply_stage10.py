"""Stage 10: embed HTML and attach a loopback HTTP control service."""
import sys
from pathlib import Path
src=Path(sys.argv[1]).resolve()/"RVCRealtimeVST/src"
tools=Path(__file__).parent
def edit(name,pairs):
    p=src/name
    s=p.read_text(encoding="utf-8")
    for old,new in pairs:
        if s.count(old)!=1: raise RuntimeError(name+": context mismatch "+old)
        s=s.replace(old,new,1)
    p.write_text(s,encoding="utf-8")
edit("RVCRealtime.h",[
    ("#pragma once","#pragma once\n#include \"ControlPanel.hpp\""),
    ("  voicebank::ShortcutController mShortcuts;","  voicebank::ShortcutController mShortcuts;\n  voicebank::ControlPanel mControl;\n  bool StartControlPanel();")
])
edit("RVCRealtime.cpp",[
    ("    // Runtime and model paths",'''    graphics->AttachControl(new IVButtonControl(IRECT(428, 12, 550, 44),
      [this](IControl*) { StartControlPanel(); }, "CONTROL", style, true));
    graphics->AttachControl(new ITextControl(IRECT(30, 66, 750, 85), "CONTROL: not started",
      IText(12.f, kText, "Roboto-Regular", EAlign::Near)), 901);
    // Runtime and model paths'''),
    ("void RVCRealtime::OnIdle()","""bool RVCRealtime::StartControlPanel()
{
  try {
    const auto file=std::filesystem::path(SettingsFilePath(true)).parent_path()/L"voicebank-control.txt";
    return mControl.start(file,
      [this](unsigned slot,const std::optional<voicebank::ControlPanel::Profile>& p) {
        if(slot==0)return SelectCharacter(0);
        if(!p)return false;
        return SelectCharacter(slot,p->model,p->index,
          rvc::WorkerClient::CharacterProfile{p->pitch,p->indexRate,p->rmsMix,p->f0});
      },
      [this](const voicebank::ControlPanel::Keys& keys) {
        if(!voicebank::KeyEdges::valid(keys)){mShortcuts.stop();return false;}
        return mShortcuts.start(keys,[this](unsigned slot){return mControl.choose(slot);});
      },
      [this] { return voicebank::ControlPanel::Status{SelectedCharacter(),CharacterWorkerReady(),ShortcutsActive(),ShortcutError()}; });
  } catch (...) { return false; }
}

void RVCRealtime::OnIdle()"""),
    ("  std::string validationMessage;","""  if (auto* url = GetUI()->GetControlWithTag(901)) {
    const auto address=mControl.url();
    url->As<ITextControl>()->SetStr(address.empty() ? "CONTROL: not started / failed" : (address+"/control.html").c_str());
  }
  std::string validationMessage;""")
])
# Control must stop before shortcut dispatcher; explicit destructor order.
edit("RVCRealtime.h",[
    ("  RVCRealtime(const InstanceInfo& info);","  RVCRealtime(const InstanceInfo& info);\n  ~RVCRealtime() override { mControl.stop(); mShortcuts.stop(); }")
])
(src/"ControlPanel.hpp").write_bytes((tools/"ControlPanel.hpp").read_bytes())
html=(tools/"control.html").read_text(encoding="utf-8")
assert ')VOICEBANKHTML"' not in html
(src/"ControlHtml.hpp").write_text('#pragma once\nnamespace voicebank { inline constexpr const char* kControlHtml=R"VOICEBANKHTML('+html+')VOICEBANKHTML"; }\n',encoding="utf-8")
(src/"httplib.h").write_bytes((Path(sys.argv[2])/"httplib.h").read_bytes())
print("Stage 10 applied: HTTP service, embedded HTML and control-side adapter.")
