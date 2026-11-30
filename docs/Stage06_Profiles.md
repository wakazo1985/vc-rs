# Stage 06 — character records and sound review
Current record: VoiceBank_Model_Originals.json (unchanged). Values below are historical reference settings, not newly approved realtime presets.

| Slot | Model | Recorded pitch | Recorded index | Recorded RMS mix | Recorded F0 |
|---|---|---:|---:|---:|---|
| toddler | Roo - Nikita Hopkins | +12 | unknown | unknown | RMVPE |
| girl | D | +15 | 1 | 0.25 | RMVPE |
| male_low | Russell Archey | -12 | 0 | 1 | RMVPE |
| robot | Joyca High | -16 | 0 | 1 | RMVPE |

Official source revision 81eed5e8f68b6bed1789f682fe78cdd324495afc:
- RVCRealtimeVST/src/RVCRealtime.cpp 144–159: ranges for Pitch, Index, RMS Mix, F0.
- RVCRealtimeVST/worker/rvc_worker.py 156–255: official prewarm uses its own initial values; actual process receives pitch, formant, index rate, RMS mix, gate, F0 on each request. Do not treat prewarm values as per-character settings. RMS mix 1 skips envelope adjustment.
- infer/rtrvc.py 141–146: transition from index 0 to nonzero loads index. 251–273: retrieval only when index nonzero; invalid index results can skip retrieval. 301: speaker fixed 0. A model being ready after prewarm is not proof that its requested index has been loaded.
- Official FAQ: https://github.com/RVC-Project/Retrieval-based-Voice-Conversion-WebUI/blob/main/docs/en/faq_en.md
- Author catalog: https://voice-models.com/creator/VofVoices?tab=popular
- Roo source: https://huggingface.co/VofVoices/roo-nikita-hopkins-winnie-the-pooh-RVC-v2
- Joyca source: https://huggingface.co/rayzox57/Joyca_High_RVC/tree/main

Roo author's catalog confirms model training description, not inference Index/RMS mix. The recorded Female +12 demo is not proof of equivalent sound from the user's own input. No verified author profile for D, Russell or Joyca has been established. The old offline Protect values are not part of the realtime profile. No pitch, index, RMS, formant, gate, gain, timing or F0 changes are introduced here. Unknown values remain unknown; do not inherit from the prior selected character or assign a new default silently.

The read-only review tool checks whether recorded fields are representable within the official realtime source ranges; it neither loads models nor assigns runtime values. Stage 07 must use distinct selection/profile state and must not expose a profile as active merely because a model is ready: check intended PTH/INDEX and actual applied parameters. Actual audio testing requires the original models and Windows runtime; use identical input for comparisons, inspect voiced/unvoiced portions, noise, clipping, dropouts, pronunciation, pitch and character likeness. No numerical quality thresholds invented. Stage 05 format/build passed but actual model inference and stage 04 original asset verification remain outstanding. Do not treat the record review as sound verification or a final VST3.
