"""Audit-only launcher: validate original model hashes and source before CUDA benchmark."""
import hashlib
import json
from pathlib import Path
import runpy
import sys

HERE = Path(__file__).resolve().parent
SOURCE = {"configs/config.json":"eeb8456402e2c0b405cae61e982a92196b3f1dc8","configs/config.py":"525fec9dfca8830916dd0a13fad192e3ee2f945e","configs/v1/32k.json":"5cd5319d5becd26f1c25f4772fc720a8b5607cf0","configs/v1/40k.json":"ead661be7f121a91866163ecfca0ff00f0a8bf6e","configs/v1/48k.json":"47229273f0f18a4c5c408b1bb9b69919f7ecebe7","configs/v2/32k.json":"09788b030b575bbc812319d18af15ec2815187be","configs/v2/48k.json":"fbe734ef7432bd50bd3ad27deedbdbb1242fd83a","infer/audio.py":"552df366709acb2a372391be15b729af482b1be8","infer/cli.py":"190216d9c99b3ace708d614a0a6bb65dbed322f8","infer/fcpe.py":"1d4f34c9721141e72a64513169d8508e44a93201","infer/hubert.py":"6e2bd16f1577286753e5883aab955ff924c38a0a","infer/module/attentions.py":"377d7f04ad00f3a2ce0d76b055a9883943516a3e","infer/module/commons.py":"57ab7906511b6241bc2cd46c9b280cbe38eb29c2","infer/module/models.py":"d0e612452671f7188e8a13431ac6a9eab29b4ee0","infer/module/modules.py":"df73687949afb32c250e51885bb334ad3cf87885","infer/module/transforms.py":"6d07b3b12cee87869440feb1496dd634d334e96f","infer/rmvpe.py":"f0496bdba0042d97fe2dd8e18086d6aabb26e98b","infer/rtrvc.py":"ecd6b31699fa2600aa3b2c9338065ce3e263e0f8","infer/vc/__init__.py":"e69de29bb2d1d6434b8b29ae775ad8c2e48c5391","infer/vc/modules.py":"0fd9354857d350362890b4c7d005b29158c7f9e5","infer/vc/pipeline.py":"2aa3235d5464018b5017f60898264c4dd1b8bab8","infer/vc/utils.py":"338ccfc7ce2ab97e4bf57ad2ceacaeb87522edff","tools/cuda_graph.py":"992e7fb033d86ef601778cf90361eb577a79973a"}
MODELS = {
    "Roo": ("d04640a69cf0d9f868044c7b4f758403c99557b07945f02b4f17f6255fb98015", "94001083790305013917952e089C171F977CF8F7DBA1D947669BBADD9462098D".lower()),
    "D": ("bc0191b5447a8a1e884198b9465db54fb4da91b07f25a684d43f39688a6c8343", "a7912aa4f47471a3d133425416dcb157541f5b68473644589be7f5207ba12cbd"),
    "Russell": ("df8f49d094e57b0abe726d8650de5d865546bce4d893ec59841c51ee0777a08b", "c5949511df6ae940dd1919c0fb2847e2a50aa2e40a64af6f047393ab42720112"),
    "Joyca": ("d0ea3825eeebaef3531a8eb928ab001908ab7147499f818cfac820bd35074d86", "7fec5ee43d97e4688895de25bc265e2d9429770329c2141f203fc82f52bc19ed"),
}
def sha256(p):
    with p.open("rb") as f:
        return hashlib.file_digest(f, "sha256").hexdigest()
def blob(data):
    return hashlib.sha1(b"blob " + str(len(data)).encode() + b"\0" + data).hexdigest()
def verify(root, output):
    for path, expected in SOURCE.items():
        data = (root / path).read_bytes()
        if expected not in (blob(data), blob(data.replace(b"\r\n", b"\n"))):
            raise RuntimeError("Official source mismatch: " + path)
    for path, expected in [
        ("assets/hubert_base/pytorch_model.bin", "cc8c20f4b90a520757260197a3ff2505705a7adbd20ad9eeaa4e1a9b38442ef5"),
        ("assets/rmvpe/rmvpe.pt", "6d62215f4306e3ca278246188607209f09af3dc77ed4232efdd069798c4ec193")]:
        if sha256(root / path) != expected:
            raise RuntimeError("Original asset mismatch: " + path)
    models = []
    for name, hashes in MODELS.items():
        row = {"name": name}
        for ext, key, expected in zip(("pth","index"), ("pth","index"), hashes):
            candidates = list((root / "models" / name).rglob("*." + ext))
            found = [p for p in candidates if sha256(p) == expected]
            if len(found) != 1:
                raise RuntimeError("Missing or ambiguous original model: " + name + "." + ext)
            row[key] = str(found[0])
        models.append(row)
    print("ORIGINAL_SOURCE_AND_ASSET_HASH_PASS", flush=True)
    manifest = output / "manifest.json"
    manifest.write_text(json.dumps({"root":str(root), "worker":str(HERE / "rvc_worker.py"), "output":str(output / "inference-budget.json"), "models":models}, indent=2), encoding="utf-8")
    return manifest
if __name__ == "__main__":
    root = Path(sys.argv[1]).resolve()
    output = Path(sys.argv[2]).resolve()
    manifest = verify(root, output)
    sys.argv = [str(HERE / "inference_budget.py"), str(manifest)]
    runpy.run_path(sys.argv[0], run_name="__main__")
