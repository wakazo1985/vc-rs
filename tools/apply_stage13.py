"""Stage 13: integration corrections after all previous adapters."""
from pathlib import Path
import sys
src=Path(sys.argv[1]).resolve()/"RVCRealtimeVST/src"
def edit(name,pairs):
    p=src/name
    s=p.read_text(encoding="utf-8")
    for old,new in pairs:
        if s.count(old)!=1: raise RuntimeError(name+": context mismatch "+old)
        s=s.replace(old,new,1)
    p.write_text(s,encoding="utf-8")

# A failed generation remains selected and reports ERROR, rather than repeatedly
# launching the same invalid model. Existing worker delay values unchanged.
edit("WorkerClient.cpp",[
    ("    uint64_t activeVersion = 0;","    uint64_t activeVersion = 0;\n    uint64_t failedVersion = 0;"),
    ("        if (!ipc_ || activeVersion != requestedVersion) {",'''        if (failedVersion == requestedVersion) {
            std::this_thread::sleep_for(std::chrono::milliseconds(40));
            continue;
        }
        if (!ipc_ || activeVersion != requestedVersion) {'''),
    ('                setStatus(kStatusError, "Select a model and RVC runtime");',
     '                setStatus(kStatusError, "Select a model and RVC runtime");\n                failedVersion = requestedVersion;'),
    ("            if (!launchWorker(paths, activeVersion)) {","            if (!launchWorker(paths, activeVersion)) {\n                failedVersion = activeVersion;"),
    ('                setStatus(kStatusError, workerText[0] != \'\\0\' ? workerText : "Model load failed");',
     '                setStatus(kStatusError, workerText[0] != \'\\0\' ? workerText : "Model load failed");\n                failedVersion = activeVersion;'),
    ("            if (WaitForSingleObject(ipc_->process, 0) == WAIT_OBJECT_0) {",
     "            if (WaitForSingleObject(ipc_->process, 0) == WAIT_OBJECT_0) {\n                failedVersion = activeVersion;"),
    ("        if (!processOneBlock(activeVersion, activeProfile)) {",
     "        if (!processOneBlock(activeVersion, activeProfile)) {\n            failedVersion = activeVersion;")
])
# A release serial survives a release+press occurring between two audio blocks.
p=src/"ShortcutController.hpp"
s=p.read_text(encoding="utf-8")
s=s.replace("#include <array>","#include <array>\n#include <cstdint>",1)
s=s.replace("echo_.store(false);","setEcho(false);")
s=s.replace("self->echo_.store(self->edges_.echoHeld());","self->setEcho(self->edges_.echoHeld());")
s=s.replace("    bool active() const noexcept", "    uint64_t echoReleaseSerial() const noexcept { return echoRelease_.load(); }\n    bool active() const noexcept",1)
s=s.replace("    void stopLocked() {","    void setEcho(bool held) noexcept {\n        if (echo_.exchange(held) && !held) echoRelease_.fetch_add(1);\n    }\n    void stopLocked() {",1)
s=s.replace("    std::atomic<bool> active_{false}, echo_{false}, failed_{false};","    std::atomic<bool> active_{false}, echo_{false}, failed_{false};\n    std::atomic<uint64_t> echoRelease_{0};",1)
assert "self->setEcho" in s and "echoReleaseSerial()" in s
p.write_text(s,encoding="utf-8")
edit("HeldEcho.hpp",[
    ("#include <cstddef>","#include <cstddef>\n#include <cstdint>"),
    ("    void process(Sample** out,int channels,int frames,bool held) noexcept {",
     """    void process(Sample** out,int channels,int frames,bool held,uint64_t releaseSerial=0) noexcept {
        if (releaseSerial!=lastRelease_) {clear();lastRelease_=releaseSerial;}"""),
    ("    bool prepared_=false,wasHeld_=false;","    bool prepared_=false,wasHeld_=false;\n    uint64_t lastRelease_=0;")
])
edit("RVCRealtime.cpp",[
    ("  mHeldEcho.process(outputs, NOutChansConnected(), nFrames, EchoKeyHeld() && NInChansConnected()>0);",
     "  mHeldEcho.process(outputs, NOutChansConnected(), nFrames, EchoKeyHeld() && NInChansConnected()>0, mShortcuts.echoReleaseSerial());"),
    ("        return voicebank::ControlPanel::Status{SelectedCharacter(),CharacterWorkerReady(),ShortcutsActive(),ShortcutError(),metrics};",
     "        return voicebank::ControlPanel::Status{SelectedCharacter(),CharacterWorkerReady(),ShortcutsActive(),ShortcutError(),metrics,mWorker.statusText()};")
])
edit("ControlPanel.hpp",[
    ('std::string metrics="{}"; };','std::string metrics="{}"; std::string workerMessage; };'),
    ('+",\\"metrics\\":"+s.metrics+', '+",\\"worker_message\\":"+quote(s.workerMessage)+",\\"metrics\\":"+s.metrics+')
])
edit("ControlHtml.hpp",[
    ("(s.error?' / キーエラー':'');","(s.error?' / キーエラー':'')+' / '+(s.worker_message??'');")
])
print("Stage 13 integration corrections applied; no changes to inference or audio parameter values.")
