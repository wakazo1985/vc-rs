# Candidate quality gate — 2026-12-07
Freeze product code per candidate commit. No speculative changes or new features while qualifying a candidate.
## Required sequence
1. Source inventory and pinned dependency checks; review cross-module contracts (host callback, state, IPC, HTTP, settings, package).
2. Reproduce each defect before editing. Preserve F7–F12, original during preparation, mono, portable installation, existing parameter IDs and HTML controls.
3. Run existing and new regression cases, Windows format validation, then actual packaged DLL in SDK host and browser. Do not remove failing tests or relax thresholds to obtain green.
4. Check evidence from this run: required regression IDs, scenario names, every audio report, complete file manifest and ZIP SHA-256. Publish only candidate ZIP after the gate; split that same digest, never an older artifact.
5. Real environment acceptance remains required: actual Wave Link 3, RTX 5070 Ti CUDA child/girl conversion, DSP male/robot, F12 hold/release, Tanuesa3 URLs, restart and download/restore on the user's PC. No production-ready label from hosted CI alone.
## Scope and limits
Tracked source hashes establish the revision, not exhaustive semantic inspection. Official pinned RVC inference and third-party dependencies are not declared bug-free. Retired workflows are historical and are not the active distribution route. The automatic gate rejects missing evidence and failures; candidate-only is explicit until real environment acceptance.
