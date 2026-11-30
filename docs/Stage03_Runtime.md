# Stage 03 — official Windows runtime

Upstream revision 81eed5e8f68b6bed1789f682fe78cdd324495afc. Read original RVCRealtimeVST/README.en.md, scripts/test-all.ps1, scripts/test-worker.ps1 and requirments_cu128_py312.txt. The README's historical cu118 test is NOT the RTX 50-series configuration. The official cu128 requirements file specifies Python 3.12 x64 and Torch/Torchaudio 2.7.1+cu128. CI uses Python 3.12.10 x64, the exact Python patch version in the official README verified-runtime list (CI choice, not a new product minimum). Use the two official pip commands and unchanged requirements, with --no-cache-dir for CI disk usage only. No runtime package redistribution yet.

References:
- https://pytorch.org/get-started/previous-versions/
- https://docs.nvidia.com/datacenter/tesla/drivers/latest/cuda-toolkit-driver-and-architecture-matrix.html
- https://www.python.org/downloads/release/python-31210/
- https://github.com/actions/setup-python
- https://docs.github.com/en/actions/reference/runners/github-hosted-runners

CI verifies installation, pip check, exact Torch pair, architecture, imports and dependency inventory. No assets are downloaded by the verifier. A CUDA tensor smoke test runs only if a GPU exists; standard Windows CI does not prove RTX 5070 Ti execution. On a Windows runtime with GPU use the same verifier with --require-cuda. Full worker/model test remains stage 05. No portable distribution decision, new dependency version, model transfer, audio changes, or new performance setting. Existing original baseline CI file allowlist is updated solely to include review documents and the new runtime test files (otherwise documentation alone fails the strict check). Original upstream and baseline test commands unchanged.
