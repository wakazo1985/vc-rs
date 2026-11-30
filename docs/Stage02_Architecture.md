# Stage 02 — source architecture review (2026-11-30)

## Scope and evidence
Current Stage 01 requirements in README.md, not historical settings. This document is design only. No executable code, dependencies, parameters or model records are changed.
Pinned upstream: https://github.com/RVC-Project/Retrieval-based-Voice-Conversion-WebUI/tree/81eed5e8f68b6bed1789f682fe78cdd324495afc
Source paths below are relative to this commit.

## Base and runtime
Retain pinned official VST3 + native WorkerClient + official Python realtime RVC as the baseline for stage 03–05. The official PTH/INDEX path avoids conversion. No new vc-rs backend, framework or DSP proposed. Wave Link Windows supports VST effects, but exact host compatibility remains a test:
https://help.elgato.com/hc/en-us/articles/4416040077069-Wave-Link-2-How-to-Set-Up-Audio-Effects
https://help.elgato.com/hc/en-us/articles/50957117157265-Elgato-Wave-Link-3-3-Windows-Release-Notes
CMakeLists.txt: C++17. scripts/prepare-dependencies.ps1: iPlug2 5c2df9dce3f5258acfeff3846a6a9563f382212c, VST3 SDK 58f8da7936800732561402d7936584ca4505de07, VST2 dependency 339d4f31590bf77c0d0d248e09a380ac6285e069 (original build dependency, no separate VST2 product requested).
requirments_cu128_py312.txt lines 1–11: Python 3.12 x64, torch/torchaudio 2.7.1+cu128; stage 03 validate installation and actual dependencies, no silent upgrades.
https://pytorch.org/get-started/previous-versions/
Preserve original dependency declarations, including those not needed for RVC model format; ONNX dependencies do not authorize converting user models.

## Original source defaults — evidence, not new character settings
RVCRealtimeVST/src/RVCRealtime.cpp 144–159 and WorkerClient.cpp 202–219:
Engine off, Pitch +12, Formant 0, Index 0, RMS Mix 0.5, Gate -60 dB, Block 130 ms (range 20–1000), Crossfade 80 ms (10–100), Context 2000 ms (500–3000), RMVPE, Mix 100%, Output 0 dB. Do not apply global pitch/index/RMS defaults over confirmed character-specific values. No Protect parameter. Worker effective SOLA overlap capped at 4*zc (40 ms) (rvc_worker.py 111–154). Original latency is 2*rounded block (RVCRealtime.cpp 462–468). No new latency target. Preserve for base tests; any later optimization requires measured evidence and explicit diff.

## Audio path and lifecycle
ProcessBlock (322–392) averages L/R, pushes mono input ring, reads mono output ring, zero fills missing wet, combines dry per channel and Active Blend. WorkerClient.cpp 459–509 sends sequence-numbered audio via shared memory and events; 511–588 controls worker readiness/restart and official ring prefill. rvc_worker.py 85–255 performs resampling, RVC, RMS mix and SOLA; infer/rtrvc.py performs model and pitch inference.
Keep original algorithms, IPC and ring implementation unchanged for baseline. Original callback passes dry when engine disabled/not ready. Existing host state restore may override engine off. Existing dry mix and blend can produce L/R differences with stereo input. Explicit stage 11 requirements: startup original despite restored selection; original unprocessed, converted L/R identical, no changes to echo stereo requirements. Distinguish channel routing from inference DSP. Verify 1-1, 1-2, 2-2 and no dropped/old frames. No assumption that VST UI is open or that process callbacks occur when stopped.
https://steinbergmedia.github.io/vst3_dev_portal/pages/FAQ/Processing.html

## Switching
RVCRealtime.cpp 564–594: SetModelPath and SetIndexPath each call StopEngineForPathChange, which disables engine. WorkerClient.cpp 252–264 increments configVersion even for unchanged paths; 525 onward stops/relaunches worker. Therefore repeated same selection can reload if naively wired; model change forces dry during not-ready. No evidence this is the exact cause of every historical bug.
Compare:
- Existing manual setters: reject as direct shortcut implementation; disable engine and separate model/index changes.
- Existing worker restart: lowest inference-code impact, but requires idempotent grouped selection, stale output handling and truthful ready/applied state; cannot claim seamless switching.
- infer/rtrvc.py 59–146 last_rvc: upstream reuse of HuBERT, pitch models and same-path synthesizer; VST worker currently passes None (rvc_worker.py 125–134). Reusing this official capability in one process is candidate for less reload, but sample-rate/resampler, SOLA/cache and CUDA graph ownership must be tested.
- All four preloaded: not adopted; VRAM/ownership/latency evidence absent. No new worker pool.
Preferred first candidate: grouped selection around official lifecycle, only after stage 05 validates baseline. Define selection and applied state separately; repeated same selection no config increment, keys/HTTP share one control state, model and index and profile coherent, old result not committed after a new selection. Exact transition behavior (dry vs previous converted vs silence during loading) must be validated before implementing; no claim of accepted strategy or seamlessness. Compare measured load/switch before approving a restart or reuse design at stage 07.

## Keys
Microsoft LowLevelKeyboardProc: https://learn.microsoft.com/en-us/windows/win32/winmsg/lowlevelkeyboardproc
Candidate WH_KEYBOARD_LL: receives down/up; message loop required, fast callback, CallNextHookEx; defer I/O outside hook. No polling interval needed. Host and hook lifetime/key conflict verification required.
RegisterHotKey https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-registerhotkey : press notification, not release. GetAsyncKeyState https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-getasynckeystate : sampling can miss a tap, low bit unreliable. Raw input https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-registerrawinputdevices : Microsoft warns libraries against registration because it interferes with host. Do not select a polling interval. Stage 08 test event-driven approach including auto-repeat, release, shutdown, rebinding, multiple instances; no event suppression without user direction.

## Echo
Official VST SDK example source (candidate, not RVC feature):
https://github.com/steinbergmedia/vst3_public_sdk/blob/a3911a4615dabbfdfd9d181ee26b05c70c289a95/samples/vst/mda-vst3/source/mdaDelayProcessor.cpp
initialize lines 56–61: normalized defaults 0.50,0.27,0.70,0.50,0.33,0.50; actual delay depends on formula, buffer and sample rate. Do not use these as approved user settings or silently change them. Stereo sample and BaseProcessor integration require validation. Separate held-state gating from DSP; confirm long echo and no audible echo after release, no stale tail after re-press. Stage 09 examine original SDK integration or alternative official example before adopting. No new DSP or echo constants now.

## HTML/HTTP
Existing cpp-httplib C++17 HTTP server candidate https://github.com/yhirose/cpp-httplib ; no new handwritten HTTP parser. Python http.server has basic-only security https://docs.python.org/3.12/library/http.server.html ; not preferred for production. Winsock bind https://learn.microsoft.com/en-us/windows/win32/api/winsock/nf-winsock-bind supports loopback and OS assigned ports. Fixed or dynamic port depends on external-control compatibility; no port, library version, polling interval or protocol route selected here. Embedded HTML served locally, same control state as shortcuts, bind loopback only; validate requests and prevent unintended remote browser commands, no path traversal. Start/stop with intended VST instance, display actual bound URL, surface failures. Stage 10 settle endpoint contract, settings persistence and security before adding code.

## Stage 02 status
Base source architecture and original defaults inspected. Candidate approaches for added functionality documented with constraints. Stage 03 can prepare unmodified runtime; stage 04–05 validate assets/basic conversion. Additional feature designs are not approved or implemented; remaining decisions are explicit gates before their respective implementation, especially switching transition, echo integration/settings and HTTP endpoint/port. No actual Windows/GPU/Wave Link execution or audio quality verification performed in this review. Do not claim all design decisions finalized.
