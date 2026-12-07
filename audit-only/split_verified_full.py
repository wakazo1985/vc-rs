"""Split already tested ZIP; verify each part and the exact concatenated SHA-256."""
import hashlib,json,os,pathlib,sys
P=pathlib.Path("parts")
# Only the verified artifact from THIS workflow run is accepted.
audit=json.loads(pathlib.Path("audit/portable-audit.json").read_text(encoding="utf-8"))
SHA=audit["sha256"]
assert len(SHA)==64 and audit["files"]==len(audit["manifest"])
PART_COUNT=18
MAX_PART=300*1024*1024
TOTAL=None
SIZE=None
NAME="RVCRealtime-Portable-Windows-x64.zip"
def digest(p):
    with p.open("rb") as f:return hashlib.file_digest(f,"sha256").hexdigest()
if len(sys.argv)==1:
    candidates=[p for p in pathlib.Path("original").rglob("*") if p.is_file()]
    assert len(candidates)==1,candidates
    source=candidates[0]
    TOTAL=source.stat().st_size
    SIZE=(TOTAL+PART_COUNT-1)//PART_COUNT
    assert 0<SIZE<=MAX_PART and digest(source)==SHA
    print("CURRENT_BUILD_VERIFIED",os.environ["GITHUB_SHA"],TOTAL,SHA,flush=True)
    P.mkdir(exist_ok=True)
    parts=[]
    with source.open("rb") as f:
        for i in range(1,PART_COUNT+1):
            name=f"{NAME}.{i:02d}"
            data=f.read(SIZE)
            assert len(data)==min(SIZE,TOTAL-(i-1)*SIZE)>0
            p=P/name;p.write_bytes(data)
            h=hashlib.sha256(data).hexdigest()
            assert digest(p)==h
            parts.append(dict(name=name,size=len(data),sha256=h))
        assert not f.read(1)
    whole=hashlib.sha256()
    for entry in parts:
        with (P/entry["name"]).open("rb") as f:
            while b:=f.read(1024*1024):whole.update(b)
    assert whole.hexdigest()==SHA
    (P/"manifest.json").write_text(json.dumps(parts),encoding="utf-8")
    print("SPLIT_ROUNDTRIP_PASS",len(parts),TOTAL,SHA,flush=True)
else:
    parts=json.loads((P/"manifest.json").read_text(encoding="utf-8"))
    assert len(parts)==PART_COUNT
    TOTAL=sum(e['size'] for e in parts)
    base=f"https://github.com/{os.environ['GITHUB_REPOSITORY']}/actions/runs/{os.environ['GITHUB_RUN_ID']}/artifacts/"
    for i,e in enumerate(parts,1):
        n=f"{i:02d}"
        assert os.environ[f"PART_{n}_SHA"].lower().removeprefix("sha256:")==e["sha256"],e["name"]
        id=os.environ[f"PART_{n}_ID"];assert id.isdigit()
        e["url"]=base+id
    template=pathlib.Path("audit-only/join_full_template.html").read_text(encoding="utf-8")
    assert template.count("__PARTS_JSON__")==1
    html=template.replace("__PARTS_JSON__",json.dumps(parts))
    (P/"ZIP復元.html").write_text(html,encoding="utf-8")
    with open(os.environ["GITHUB_STEP_SUMMARY"],"a",encoding="utf-8") as f:
        f.write("## 今回の検査済み完全版・分割ダウンロード（各300MiB以下）\n")
        f.write("18個のファイルとZIP復元.htmlを同じPCへ保存してください。差分ではありません。\n\n")
        for e in parts:f.write(f"- [{e['name']}]({e['url']}) — {e['size']:,} bytes\n")
        f.write(f"\n完全版 SHA256: {SHA}\n")
    print("UPLOADED_PART_DIGESTS_PASS",len(parts),flush=True)
