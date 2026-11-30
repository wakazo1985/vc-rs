"""Validate the installed official runtime; never fetch or load model weights."""
import argparse
import importlib
import json
import os
from pathlib import Path
import struct
import sys

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("rvc_root", type=Path)
    ap.add_argument("--require-cuda", action="store_true")
    args = ap.parse_args()
    root = args.rvc_root.resolve(strict=True)
    if sys.platform != "win32" or sys.version_info[:2] != (3, 12) or struct.calcsize("P") != 8:
        raise RuntimeError("Expected Windows x64 Python 3.12")
    os.chdir(root)
    sys.path.insert(0, str(root))
    import torch
    import torchaudio
    if (torch.__version__, torchaudio.__version__, torch.version.cuda) != ("2.7.1+cu128", "2.7.1+cu128", "12.8"):
        raise RuntimeError("Unexpected Torch/Torchaudio/CUDA versions")
    modules = ["numpy", "librosa", "faiss", "parselmouth", "configs.config",
               "infer.rtrvc", "tools.cuda_graph"]
    for name in modules:
        mod = importlib.import_module(name)
        print("IMPORT_OK", name, getattr(mod, "__version__", ""), flush=True)
    # No Config instance, model constructors or inference calls: no weights required.
    report = dict(python=sys.version, torch=torch.__version__, torchaudio=torchaudio.__version__,
                  cuda_runtime=torch.version.cuda, cuda_available=torch.cuda.is_available())
    if report["cuda_available"]:
        report["gpu"] = torch.cuda.get_device_name(0)
        report["capability"] = torch.cuda.get_device_capability(0)
        report["compiled_architectures"] = torch.cuda.get_arch_list()
        x = torch.ones(8, device="cuda:0")
        assert (x + x).sum().item() == 16
        torch.cuda.synchronize()
        report["cuda_tensor_smoke"] = "PASS"
    else:
        report["cuda_tensor_smoke"] = "NOT_RUN_NO_GPU"
    print(json.dumps(report, indent=2), flush=True)
    if args.require_cuda and not report["cuda_available"]:
        raise RuntimeError("CUDA GPU required but unavailable")

if __name__ == "__main__":
    main()
