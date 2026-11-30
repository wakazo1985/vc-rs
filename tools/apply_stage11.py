"""Stage 11: host activation, restore-to-original, and mono routing."""
import sys
from pathlib import Path
src=Path(sys.argv[1]).resolve()/"RVCRealtimeVST/src"
def edit(name,pairs):
    p=src/name
    s=p.read_text(encoding="utf-8")
    for old,new in pairs:
        if s.count(old)!=1: raise RuntimeError(name+": context mismatch "+old)
        s=s.replace(old,new,1)
    p.write_text(s,encoding="utf-8")
edit("RVCRealtime.h",[
    ('#include "HeldEcho.hpp"','#include "HeldEcho.hpp"\n#include "VoiceRouting.hpp"'),
    ("  ~RVCRealtime() override { mControl.stop(); mShortcuts.stop(); }",
     "  ~RVCRealtime() override { StopControlPanel(); }"),
    ("  void OnReset() override;","  void OnReset() override;\n  void OnActivate(bool active) override;"),
    ("  bool StartControlPanel();",'''  bool StartControlPanel();
  void StopControlPanel();
  std::mutex mControlLifecycle;
  std::mutex mSelectionMutex;
  std::atomic<bool> mHostActive{false};
  std::atomic<bool> mRestoring{false};
  HANDLE mControlInstance=nullptr;'''),
    ("  { return mWorker.selectCharacter(slot, model, index, profile); }",'''  {
    std::lock_guard<std::mutex> lock(mSelectionMutex);
    if (mRestoring.load() || !mHostActive.load()) return false;
    return mWorker.selectCharacter(slot, model, index, profile);
  }''')
])
edit("RVCRealtime.cpp",[
    ("  SyncParametersToWorker();\n\n#if IPLUG_EDITOR","  SyncParametersToWorker();\n  mWorker.selectCharacter(0);\n\n#if IPLUG_EDITOR"),
    ('''    graphics->AttachControl(new IVToggleControl(IRECT(600, bottomY, 750, bottomY + bottomHeight), kEngine,
                                                "ENGINE", style));''',
     '''    graphics->AttachControl(new ITextControl(IRECT(600, bottomY, 750, bottomY + bottomHeight),
      "USE CONTROL", IText(12.f, kText, "Roboto-Regular", EAlign::Center)));'''),
    ("void RVCRealtime::OnReset()\n{",'''void RVCRealtime::OnActivate(bool active)
{
  if (mHostActive.exchange(active)==active) return;
  if (active) {
    {
      std::lock_guard<std::mutex> lock(mSelectionMutex);
      mWorker.selectCharacter(0);
    }
    StartControlPanel();
  } else {
    StopControlPanel();
    std::lock_guard<std::mutex> lock(mSelectionMutex);
    mWorker.selectCharacter(0);
  }
}

void RVCRealtime::OnReset()
{'''),
    ("  if (paramIdx < 0 || paramIdx >= kNumParams)\n    return;","  if (paramIdx < 0 || paramIdx >= kNumParams || paramIdx == kEngine)\n    return;"),
    ("  ProcessVoiceBlock(inputs, outputs, nFrames);\n  mHeldEcho.process",'''  const int selected=mWorker.characterSlot();
  ProcessVoiceBlock(inputs, outputs, nFrames);
  voicebank::convertedMono(outputs, NOutChansConnected(), nFrames, selected>0);
  mHeldEcho.process'''),
    ("  const bool requested = character < 0 ? GetParam(kEngine)->Bool() : character > 0;","  const bool requested = character > 0;"),
    ("bool RVCRealtime::StartControlPanel()\n{\n  try {",'''bool RVCRealtime::StartControlPanel()
{
  std::lock_guard<std::mutex> lifecycle(mControlLifecycle);
  if (!mHostActive.load()) return false;
  if (!mControl.url().empty()) return true;
  // One control owner per Windows session: prevents duplicate global shortcuts
  // and simultaneous writes to the same saved control file.
  if (!mControlInstance) {
    HANDLE h=CreateMutexW(nullptr,FALSE,L"Local\\\\VoiceBank-RVC-Control-Owner");
    if (!h) return false;
    if (GetLastError()==ERROR_ALREADY_EXISTS) {CloseHandle(h);return false;}
    mControlInstance=h;
  }
  try {'''),
    ("    return mControl.start(file,","    const bool started=mControl.start(file,"),
    ('''      [this] { return voicebank::ControlPanel::Status{SelectedCharacter(),CharacterWorkerReady(),ShortcutsActive(),ShortcutError()}; });
  } catch (...) { return false; }
}

void RVCRealtime::OnIdle()''','''      [this] { return voicebank::ControlPanel::Status{SelectedCharacter(),CharacterWorkerReady(),ShortcutsActive(),ShortcutError()}; });
    if (started) return true;
  } catch (...) {}
  mControl.stop();
  mShortcuts.stop();
  CloseHandle(mControlInstance);
  mControlInstance=nullptr;
  return false;
}

void RVCRealtime::StopControlPanel()
{
  std::lock_guard<std::mutex> lifecycle(mControlLifecycle);
  mControl.stop();
  mShortcuts.stop();
  if (mControlInstance) {CloseHandle(mControlInstance);mControlInstance=nullptr;}
}

void RVCRealtime::OnIdle()'''),
    ("  if (startPos < 0)\n    return startPos;\n  {","  if (startPos < 0)\n    return startPos;\n  std::lock_guard<std::mutex> selection(mSelectionMutex);\n  mRestoring.store(true);\n  mWorker.selectCharacter(0);\n  {"),
    ("  startPos = UnserializeParams(chunk, startPos);\n  SyncParametersToWorker();","  startPos = UnserializeParams(chunk, startPos);\n  GetParam(kEngine)->Set(0.0);\n  mWorker.selectCharacter(0);\n  SyncParametersToWorker();\n  mRestoring.store(false);"),
    ("  mWorker.setEnabled(false);\n  if (GetParam(kEngine)->Bool()) {","  mWorker.selectCharacter(0);\n  if (GetParam(kEngine)->Bool()) {"),
    ("  mWorker.setPath(rvc::kStateRvcRoot, root.c_str());","  std::lock_guard<std::mutex> selection(mSelectionMutex);\n  mWorker.setPath(rvc::kStateRvcRoot, root.c_str());"),
    ("  mWorker.setPath(rvc::kStatePythonPath, value);","  std::lock_guard<std::mutex> selection(mSelectionMutex);\n  mWorker.setPath(rvc::kStatePythonPath, value);"),
    ("  mWorker.setPath(rvc::kStateModelPath, path);","  std::lock_guard<std::mutex> selection(mSelectionMutex);\n  mWorker.setPath(rvc::kStateModelPath, path);"),
    ("  mWorker.setPath(rvc::kStateIndexPath, path);","  std::lock_guard<std::mutex> selection(mSelectionMutex);\n  mWorker.setPath(rvc::kStateIndexPath, path);")
])
# Persist explicit manual path edits even though the legacy engine toggle is no longer used.
edit("RVCRealtime.cpp",[
    ("  mWorker.setPath(rvc::kStatePythonPath, pythonDetected ? detectedPython.c_str() : \"\");\n  StopEngineForPathChange();",
     "  mWorker.setPath(rvc::kStatePythonPath, pythonDetected ? detectedPython.c_str() : \"\");\n  StopEngineForPathChange();\n  SaveUserConfiguration();"),
    ("  mWorker.setPath(rvc::kStatePythonPath, value);\n  StopEngineForPathChange();",
     "  mWorker.setPath(rvc::kStatePythonPath, value);\n  StopEngineForPathChange();\n  SaveUserConfiguration();"),
    ("  mWorker.setPath(rvc::kStateModelPath, path);\n  StopEngineForPathChange();",
     "  mWorker.setPath(rvc::kStateModelPath, path);\n  StopEngineForPathChange();\n  SaveUserConfiguration();"),
    ("  mWorker.setPath(rvc::kStateIndexPath, path);\n  StopEngineForPathChange();",
     "  mWorker.setPath(rvc::kStateIndexPath, path);\n  StopEngineForPathChange();\n  SaveUserConfiguration();")
])
(src/"VoiceRouting.hpp").write_bytes((Path(__file__).parent/"VoiceRouting.hpp").read_bytes())
print("Stage 11 applied. No RVC inference, audio timing, or model parameter changes.")
