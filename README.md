# VoiceBank — unmodified source baseline

This tree starts again from the locked upstream RVC revision 81eed5e8f68b6bed1789f682fe78cdd324495afc. No previous VoiceBank application code is included. The model record is retained only as data, not runtime settings or a loader. Unverified values are not defaults.

## User requirements retained
- Wave Link 3 on Windows, VST3.
- Original, toddler, girl, low male, robot, and held echo; six individually assignable single keys.
- Original selected at startup. Repeated selection of the same character must not trigger a reload.
- Existing PTH/INDEX files on Windows; no conversion or large model transfer.
- Local HTML/HTTP controls. Converted voice is mono on both channels. Echo is a separate function.
- No unapproved substitutions of algorithms, parameters, or timing constants.

## Source verification
- https://github.com/RVC-Project/Retrieval-based-Voice-Conversion-WebUI/tree/81eed5e8f68b6bed1789f682fe78cdd324495afc
- https://github.com/RVC-Project/Retrieval-based-Voice-Conversion-WebUI/blob/81eed5e8f68b6bed1789f682fe78cdd324495afc/RVCRealtimeVST/CMakeLists.txt
- https://github.com/RVC-Project/Retrieval-based-Voice-Conversion-WebUI/blob/81eed5e8f68b6bed1789f682fe78cdd324495afc/requirments_cu128_py312.txt

The source is pinned, not patched. The reference build uses its original build scripts. A passing format test is not a GPU, model or Wave Link verification.

No shortcut monitoring interval, queue replacement, echo implementation, model preload strategy, HTTP port or new runtime policy is selected here. Before adding each function, record the precise source reference, changes required, known limitations and any decision not specified by the user; do not silently introduce those choices.

## Stage 01 — current requirements (2026-11-30 restart)

This section supersedes the earlier Stage 01 requirements record. Old implementation choices, performance targets and unverified model settings are not current requirements.

- Windows 11 / RTX 5070 Ti / Wave Link 3 / VST3 / RVC with original PTH and INDEX files read on Windows.
- Original, toddler, girl, low male, robot, and echo only while its key is held. Six independently configurable single-key shortcuts. Existing key mapping is a reference (F7–F12 respectively), not a reason to override user settings. No reload on repeated selection of the same character; no unintended alternation with original.
- Original on startup; launch with Wave Link; no administrator rights for ordinary operation. Converted voice must be identical on both channels, with intelligible speech and no unwanted electronic distortion, noise or gaps. Original must not receive unintended processing.
- Embedded control.html, visible local URL, character switching, persistent editable shortcuts, HTTP control and instructions.
- Measure end-to-end audio latency and selection-to-applied-audio time separately. No numerical performance target is established for this restart.
- Deliver complete Windows VST3 package, not WAV.
- Preserve the supplied original model files. Model records, including recorded pitch and other parameters, are historical reference data. Do not load unverified or superseded settings as new defaults. Confirm current model and parameter choices against the user's latest explicit instructions and original sources in the model-verification/profile stages.
- No independent ONNX conversion, large model transfer to the build environment, or reuse of broken application code. No unapproved changes to algorithms, queues, timing, buffer sizes, parameters, frameworks or dependencies.

### Protect correction
The pinned official realtime VST3 worker and parameter definitions do not expose Protect (RVCRealtimeVST/worker/rvc_worker.py and RVCRealtimeVST/src/RvcParameters.hpp). Historical offline Protect values are separated from model parameter records; they are not VST3 requirements. No Protect algorithm or substitute is to be added on the basis of these historical records. Historical measurements remain unchanged. This correction does not establish voice quality equivalence; that must be verified with actual audio.

### Engineering choices not yet established
The pinned official upstream is a reference baseline, not approval to adopt every part of its architecture. Stage 02 must examine its actual source and alternatives against the current requirements. No new keyboard polling interval, echo DSP, switch strategy, port, framework or runtime policy is selected here.

### Verification gates
Stage 02: compare official implementations and document evidence and exact adoption decisions before implementation.
Stage 03: runtime; 04: source/model verification; 05: basic conversion; 06: profiles and sound; 07: switching; 08: shortcuts; 09: echo; 10: HTML/HTTP; 11: routing/lifecycle; 12: measured performance; 13: integration; 14: package.
The previously passing baseline CI is not proof of GPU audio conversion or Wave Link host operation. Unpublished model-specific settings and actual audio performance are not verified. No claim of completed application functionality.

This correction changes requirements documentation and model metadata only. Official source and runtime code are unchanged.
