# VoiceBank — clean restart
Stage 01 pinned official source and runtime record retained byte-for-byte. New tree contains no previous application implementation. Stage 02 consists only of preserved model data and a read-only optional original-file audit. No prior application adapters, ring replacements, HTTP implementation, echo wrapper, model conversion or runtime restrictions are included.

## Before implementation
- Official RVC worker: https://github.com/RVC-Project/Retrieval-based-Voice-Conversion-WebUI/blob/81eed5e8f68b6bed1789f682fe78cdd324495afc/RVCRealtimeVST/worker/rvc_worker.py (129–130: PTH and INDEX paths; 172–187: official process and settings)
- Official inference: https://github.com/RVC-Project/Retrieval-based-Voice-Conversion-WebUI/blob/81eed5e8f68b6bed1789f682fe78cdd324495afc/infer/rtrvc.py (34: torch.load; 85,143: FAISS index loading)
- Python 3.12 hashlib: https://docs.python.org/3.12/library/hashlib.html (file_digest)
- Microsoft Get-FileHash: https://learn.microsoft.com/ja-jp/powershell/module/microsoft.powershell.utility/get-filehash
- Hugging Face file metadata: https://huggingface.co/docs/huggingface_hub/package_reference/file_download

The original files are read on Windows only. The read-only audit does not run in the plugin and never downloads, renames, extracts, modifies or rejects models at runtime. To inspect existing files, run python verify_originals.py PATH_TO_EXISTING_MODEL_ROOT. The report differentiates recorded hash matches, mismatches, missing/ambiguous files and missing reference hashes. Actual model hashes, Roo audition Index and RMS values remain unverified; no default is invented. Original protect values are retained as records; the official realtime API does not accept a protect argument. Do not claim audio parity.

Stage 03–06 old application code is not carried forward. Do not change upstream code, parameters or dependencies without separately identifying the exact change, rationale, evidence, and user authorization. Implementation not complete; fixture audit is not Wave Link or GPU verification.

## Stage 03 pre-implementation source review
- Pinned WorkerClient.cpp: https://github.com/RVC-Project/Retrieval-based-Voice-Conversion-WebUI/blob/81eed5e8f68b6bed1789f682fe78cdd324495afc/RVCRealtimeVST/src/WorkerClient.cpp — setPath/configVersion and threadMain perform the existing model restart; do not replace it or preload four engines.
- Pinned rtrvc.py: https://github.com/RVC-Project/Retrieval-based-Voice-Conversion-WebUI/blob/81eed5e8f68b6bed1789f682fe78cdd324495afc/infer/rtrvc.py — model constructor, change_key and change_index_rate are existing interfaces; no new inference.
- Official realtime GUI: https://github.com/RVC-Project/Retrieval-based-Voice-Conversion-WebUI/blob/81eed5e8f68b6bed1789f682fe78cdd324495afc/realtime_gui.py — original parameter semantics.
- PyTorch torch.load: https://docs.pytorch.org/docs/stable/generated/torch.load.html — model loading allocates tensor storage; no simultaneous four-engine preload without evidence.
- Design scope: select existing PTH/INDEX pair as one path update, reuse original worker restart for different model; original slot does not change model; repeated selection does not restart. Existing selected PTH identifies the models/<character> directory; ambiguous files report failure instead of choosing arbitrarily. Confirmed profile values overlay existing IPC controls; unconfirmed values are left to the existing host settings (no new value assigned). Formant, Gate, Mix, Active Blend, delay, official worker, official buffer, dependency versions and existing parameter IDs unchanged. Protect remains unsupported in this official realtime path. Stage 03 only, not final audio switching safety: worker readiness, old queued audio, and runtime transition verification belong to stage 06. No keys or HTTP caller yet.
