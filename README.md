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

## Stage 01 — requirements record (2026-11-30)

User requirements, not invented implementation settings:
- Windows 11, RTX 5070 Ti, Wave Link 3, VST3, original PTH/INDEX.
- F7 original, F8 toddler, F9 girl, F10 low male, F11 robot, F12 echo while physically held. All six independently assignable single keys, no modifier requirement. No reload for repeated selection of same character. No unintended alternation with original.
- Start in original, start with Wave Link, stop related processing when Wave Link exits; no confirmation dialog, no orphan process. No administrator rights for ordinary use.
- Clear converted speech without unwanted electronic distortion, noise, clipping or gaps; converted output identical on L/R. Longer echo only while held. Original must not receive unintended processing.
- Embedded control.html, visible URL, character selection, editable persistent shortcuts, external HTTP control, current character state, instructions.
- End-to-end audio latency target <=20 ms; separately measure selection-to-applied-audio time. No invented switching deadline.
- Deliver complete Windows VST3 package, not WAV.
- Roo - Nikita Hopkins, Female +12 is the later user choice; older Maxwell Young +20 does not supersede it. Roo Index/RMS/Protect are not known from the author or confirmed by user. D, Russell Archey, Joyca High and recorded profiles are preserved as data, not claimed final audio approval. Do not change or fill undocumented values silently.

### Verified external constraints and stage gates
- Official RVC VST guide (current public documentation, separately compare pinned code): https://github.com/RVC-Project/Retrieval-based-Voice-Conversion-WebUI/blob/main/RVCRealtimeVST/README.en.md — Block 20–1000 ms, reported latency twice Block, hence minimum reported 40 ms at current documented range. This is a source constraint, not a selected setting or measured latency. Stage 02 must assess architecture conflict; stage 12 must measure actual latency. No relaxation of 20 ms target without user authorization.
- The same guide lists runtime Pitch/Formant/Index/RMS Mix/Gate/F0, not Protect. Stage 02 compare official realtime and offline paths, no silent removal of recorded Protect, no custom algorithm.
- Roo model author: https://huggingface.co/VofVoices/roo-nikita-hopkins-winnie-the-pooh-RVC-v2 — 48 kHz, HiFi-GAN, RMVPE; no audition Index/RMS/Protect specified on model card. Stage 04 verify original file fingerprints, stage 06 compare voice settings using actual models and reference recordings before approval.
- Microsoft keyboard hook https://learn.microsoft.com/en-us/windows/win32/winmsg/lowlevelkeyboardproc — event-driven down/up, message loop, callback must return promptly; no monitoring-period constant required by API. Candidate only, not adopted. Stage 08 compare options and host compatibility.
- Microsoft Winsock https://learn.microsoft.com/ja-jp/windows/win32/api/winsock/nf-winsock-bind — assigned port can be obtained after bind; fixed port not required by API. Stage 10 choose based on external integration requirements, no port selected now.
- Elgato Windows Wave Link 3 VST configuration https://help.elgato.com/hc/en-us/articles/46621898448017-Elgato-Wave-Link-3-1-1-Windows-Release-Notes — supported VST effects; no actual VoiceBank host test.
- Steinberg https://steinbergmedia.github.io/vst3_dev_portal/pages/FAQ/Processing.html — latency reporting and audio processing lifecycle. Stage 02 compare interfaces; stage 13 verify in actual host.
- Baseline CI https://github.com/wakazo1985/vc-rs/actions/runs/46361569725 passed original-source and VST-format tests; not GPU or audio verification.

Stage 01 requirements recorded. Unknown model values, implementation choices and measured performance are explicitly deferred acceptance gates, not defaults or passes. Roadmap: 02 architecture comparison; 03 runtime; 04 source/model verification; 05 basic conversion; 06 profiles and sound; 07 switching; 08 shortcuts; 09 echo; 10 HTML/HTTP; 11 routing/lifecycle; 12 performance; 13 integration; 14 package. No implementation changes in this stage.
