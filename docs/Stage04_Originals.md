# Stage 04 — original verification
Upstream reference: 81eed5e8f68b6bed1789f682fe78cdd324495afc. Git tree API returned 334 entries, not truncated, and confirmed iPlug2/VST2/VST3 gitlinks. Stage 03 CI passed the existing source/format and runtime checks. New CI checks tracked source and recursive submodule status and diffs without modifications. It uses fixtures only for the SHA-256 tool.

Model metadata: VoiceBank_Model_Originals.json remains unchanged. D, Russell Archey and Joyca High have previously recorded PTH/INDEX digests, not newly verified original hashes. Roo has only a previously recorded archive digest, no individual member digest. Hugging Face revision API requests for all three recorded public repositories were inaccessible during this review. An archive SHA-256 cannot serve as its extracted member's SHA-256. No values invented, no model transfer or conversion.

Source references:
https://docs.python.org/3.12/library/hashlib.html#hashlib.file_digest
https://huggingface.co/docs/huggingface_hub/main/package_reference/hf_api

Windows read-only verifier (using the existing Python 3.12 runtime):
python tools/verify_model_originals.py "PATH_TO_EXISTING_PACKAGE"
Optional independent originals: --originals "PATH_TO_ORIGINAL_FILES" (same models/slot folder layout).
This diagnostic is not a runtime gate. ZIPs are not required. It reads existing individual PTH/INDEX files, compares historical digests if present, and can compare independent originals if present. No files copied, downloaded, extracted or loaded. Ambiguous multiple files are reported, never selected automatically. Match against a recorded hash or a second local copy does not independently authenticate distributor provenance. Real models remain unverified until Windows file results and original provenance are available. Common assets are separate: pinned infer/hubert.py references assets/hubert_base; infer/rtrvc.py references assets/rmvpe/rmvpe.pt. Their actual files and digests are not available here, and no replacement is selected. Stage 05 must verify real inference with existing assets. No runtime changes.
