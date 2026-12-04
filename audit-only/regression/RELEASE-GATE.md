# Release gate — 2026-12-05
Baseline: bb2449bd2b61f775a21fc64d3679e022133bb77a; full package run 47315125928, artifact 15831362660.
This branch is audit-only. No product code changes or distribution.

## Dependency and coverage matrix
| Module / interface | Dependencies | Required regression | Coverage and limits |
|---|---|---|---|
| Stereo input / original | host callback, mono scratch, output | unequal L/R, L-only, R-only, both channels identical, no signal, callback deadline | SDK host asymmetric inputs; assert actual dry output separately from echo / converted modes |
| Model selection | hotkeys, HTTP queue, idle, slot, model/config generation | F7-F11, all HTML routes, repeat selection, quick A-B-A, failed model, pause / resume | actual SDK and browser, compiled condition R01; successful wet switch needs GPU |
| Worker | pinned RVC, CUDA, PTH/index, ring, IPC, process supervisor | priming, partial read, invalid generation, retry, timeout, exit, reload | existing compiled stability tests; actual CUDA successful inference requires GPU |
| Echo | F12 level, source, Delay upstream | hold/release, repeat, source change, stale echo | existing echo tests + SDK/OS-key tests |
| HTML | fixed port, command ID, status, settings INI | conflicting command, engine off, stalled output, startup, persistence | real loopback and Chromium plus R06 stalled response |
| Diagnostics | audio callback, log queue, disk | asymmetric peak, stale status, disk error/retry, retention, overflow | R07/R09/R10; existing real disk recovery tests |
| Packaging | pinned original source and full artifact manifest | no unintended source diff, every file SHA256, exact VST3/worker | previous manifest; repeat on candidate before release |
| User environment | Wave Link 3, RTX 5070 Ti, Tanuesa3 | real conversion all four models, noise, audible gaps, latency, restart, F7-F12 and HTTP | NOT TESTED on standard CI; must not label production-ready |

## Fixed constraints
- Stereo downmix (L+R)/2 and identical L/R output, original during conversion readiness, one persistent Worker using official last_rvc.
- F7 original, F8 child, F9 girl, F10 low male, F11 robot, F12 hold echo; configurable independent keys.
- No terminal for user operation; HTML controls and diagnostics, fixed loopback port. No raw audio recording.
- Do not change official inference or model assets without separate approved change. Test-only additions stay out of distribution.

## Baseline failures and candidate gate
R01 stale generation, R06 stalled HTML, R07 stereo peak, R09 original status, R10 shutdown retry. Baseline must expose failures, not pass by treating known defects as expected successes. Candidate must pass the same cases and all previous regressions. Extracted-source probes are not complete plugin tests; if a production expression changes, update the probe with an equivalent behavior test, never skip it. 
CI must verify both static and compiled gates, then exercise the actual candidate artifact in the SDK host/browser BEFORE packaging for distribution. No GPU/Wave Link claim unless measured on the real environment. Candidate package must not be published as a completed release when a required gate fails. 
