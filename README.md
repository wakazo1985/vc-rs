# VoiceBank — official-only restart

## Source policy
- RVC is an unmodified Git submodule pinned to 81eed5e8f68b6bed1789f682fe78cdd324495afc.
- Do not import, translate, or patch previous VoiceBank application code. Existing requirements, original models and saved preset data are retained as data only.
- No invented DSP, ONNX conversion, new host parameters, or weakened upstream tests.
- Additional source changes must be enumerated against the pinned upstream before acceptance.

## Required behavior
F7 original; F8 toddler; F9 girl; F10 low male; F11 robot; F12 echo while held. All six keys individually assignable. Same character selection does not reload weights. Local HTTP and UI share selected state. Normal use without administrator privileges. Only original PTH/INDEX; no large model transfer. Wave Link 3 VST3 target.

## Official reference interfaces
- RVCRealtimeVST/worker/rvc_worker.py: RVCStreamEngine, process, prewarm; retain official implementation.
- RVCRealtimeVST/src/WorkerClient.cpp: existing IPC, worker lifecycle, block handling; do not use earlier VoiceBank patches.
- infer/rtrvc.py: official RVC constructor and change_key/change_formant/change_index_rate/infer. The official last_rvc sharing interface exists; sharing is not automatically approved for all models.
- infer/hubert.py: official local embedder loader. Roo - Nikita Hopkins is the selected toddler model (Female reference, +12). Use the unmodified official loader; the original ZIP is verified against the published SHA256 on Windows, and its member hashes are compared with the original PTH/INDEX in models/toddler. Keep the ZIP alongside those two original files. Unpublished audition settings use the official VST defaults (Index 0, RMS Mix 0.5, speaker 0), not the old model settings; sample parity is unverified. Protect is not exposed by official realtime worker. Do not discard original settings or claim voice parity.
- SDK source: pinned RVC submodule contains iPlug2 and Steinberg VST3 SDK; public.sdk commit a3911a4615dabbfdfd9d181ee26b05c70c289a95 includes samples/vst/mda-vst3/source/mdaDelayProcessor.cpp. Use original processor and defaults rather than copying old echo equations. Host integration and held/release behavior still require implementation.
- Microsoft GetAsyncKeyState docs: https://learn.microsoft.com/ja-jp/windows/win32/api/winuser/nf-winuser-getasynckeystate ; use documented current-key state for held behavior. No old shortcut code.
- Steinberg examples: https://steinbergmedia.github.io/vst3_dev_portal/pages/What%2Bis%2Bthe%2BVST%2B3%2BSDK/Plug-in%2BExamples.html

## Status
Clean source baseline and preserved preset data only. No new functional integration is claimed. Existing upstream reference build passed VST format tests (run 46297363394); not a model or Wave Link runtime test. No repetition of that build is required to establish this source pin. Prior integration branches are excluded.

## Stage 05 local controls
Open http://127.0.0.1:17845/control.html while the VST3 instance is loaded. POST /api/voice/0 through /api/voice/4 with X-VoiceBank: 1; GET /api/state. Key changes persist in %LOCALAPPDATA%/VoiceBank/keys.txt. Fixed loopback port, one server instance; port conflict is displayed. UI shows requested voice, not confirmed converted audio. No admin privileges or separate control program. Worker automatic enablement and audio transition verification remain stage 06. Models are not bundled.
