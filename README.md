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
