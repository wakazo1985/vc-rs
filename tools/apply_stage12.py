"""Stage 12: measurement only; no audio processing settings changed."""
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
edit("WorkerClient.hpp",[
    ('#include "SpscRing.hpp"','#include "SpscRing.hpp"\n#include "SwitchTiming.hpp"'),
    ("    bool characterReady() const noexcept { return characterSlot() > 0 && isReady(); }",
     """    bool characterReady() const noexcept { return characterSlot() > 0 && isReady(); }
    voicebank::SwitchTiming::Values switchTiming() const noexcept { return timing_.read(requestedVersion()); }
    double reportedDelayMs() const noexcept {
        const auto sr=sampleRate_.load(std::memory_order_relaxed);
        return sr>0?1000.0*latencyFrames()/sr:-1.0;
    }"""),
    ("    std::atomic_flag ringAccess_ = ATOMIC_FLAG_INIT;","    std::atomic_flag ringAccess_ = ATOMIC_FLAG_INIT;\n    voicebank::SwitchTiming timing_;")
])
edit("WorkerClient.cpp",[
    ("    enabled_.store(slot != 0, std::memory_order_release);\n    configVersion_.fetch_add(1, std::memory_order_release);",
     """    enabled_.store(slot != 0, std::memory_order_release);
    const auto acceptedAt=voicebank::clockTicks();
    const auto generation=configVersion_.fetch_add(1, std::memory_order_release)+1;
    timing_.accepted(generation,acceptedAt);"""),
    ("    const auto read = isReady() && version == requestedVersion() ? outputRing_.pop(samples, count) : 0;\n    ringAccess_.clear(std::memory_order_release);",
     """    const auto read = isReady() && version == requestedVersion() ? outputRing_.pop(samples, count) : 0;
    if (read && version == requestedVersion()) timing_.popped(version,read,voicebank::clockTicks());
    ringAccess_.clear(std::memory_order_release);"""),
    ("                outputRing_.pushZeros(latencyFrames_.load(std::memory_order_relaxed));",
     """                const auto prefill=outputRing_.pushZeros(latencyFrames_.load(std::memory_order_relaxed));
                timing_.ready(activeVersion,prefill,voicebank::clockTicks());"""),
    ("    if (outputRing_.push(responseBuffer_.data(), frames) != frames)\n        droppedBlocks_.fetch_add(1, std::memory_order_relaxed);",
     """    const auto written=outputRing_.push(responseBuffer_.data(), frames);
    if (written != frames) droppedBlocks_.fetch_add(1, std::memory_order_relaxed);
    if (written && version == requestedVersion()) timing_.result(version,voicebank::clockTicks());""")
])
edit("ControlPanel.hpp",[
    ("    struct Status { int selected; bool ready,keys,error; };",
     '    struct Status { int selected; bool ready,keys,error; std::string metrics="{}"; };'),
    ('+",\\"values\\":{";', '+",\\"metrics\\":"+s.metrics+",\\"values\\":{";')
])
edit("RVCRealtime.cpp",[
    ("      [this] { return voicebank::ControlPanel::Status{SelectedCharacter(),CharacterWorkerReady(),ShortcutsActive(),ShortcutError()}; });",
     """      [this] {
        const auto t=mWorker.switchTiming();
        auto num=[](double v){return std::isfinite(v)&&v>=0?std::to_string(v):std::string("null");};
        auto metrics=std::string("{\\"worker_block_ms\\":")+ (mWorker.isReady()?num(mWorker.inferMs()):"null")+
          ",\\"worker_reported_delay_ms\\":"+num(mWorker.reportedDelayMs())+
          ",\\"selection_to_ready_ms\\":"+num(t.readyMs)+
          ",\\"selection_to_first_result_ms\\":"+num(t.resultMs)+
          ",\\"selection_to_first_nonprefill_read_ms\\":"+num(t.deliveryMs)+
          ",\\"dropped_blocks\\":"+num(mWorker.droppedBlocks())+"}";
        return voicebank::ControlPanel::Status{SelectedCharacter(),CharacterWorkerReady(),ShortcutsActive(),ShortcutError(),metrics};
      });""")
])
edit("ControlHtml.hpp",[
    ('<p id="state"></p>', '<p id="state"></p><h3>処理時間（ms）</h3><pre id="metrics"></pre><p>内部計測値です。実際のマイクから出力までの遅延とは異なります。</p>'),
    ("token=s.token;if(fill)", "token=s.token;document.getElementById('metrics').textContent=JSON.stringify(s.metrics,null,2);if(fill)")
])
(src/"SwitchTiming.hpp").write_bytes((Path(__file__).parent/"SwitchTiming.hpp").read_bytes())
print("Stage 12 measurement adapter applied. No audio constants changed.")
