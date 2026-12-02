import json,pathlib,re,collections
root=pathlib.Path("audit-results")
matches=json.loads((root/"token-runs.json").read_text(encoding="utf-8"))
def license(p):
    return "license" in p.lower() or "third_party" in p.lower() or "third-party" in p.lower()
counts=collections.Counter()
meaningful=[]
for m in matches:
    if license(m["new_path"]) and license(m["old_path"]):
        counts["license"]+=1
        continue
    words=re.findall(r"[A-Za-z_][A-Za-z_0-9]*|\d+",m["text"])
    if len(words)<10 or len(set(words))<6:
        counts["low_information_punctuation_or_repetition"]+=1
        continue
    counts["requires_review"]+=1
    meaningful.append(m)
(root/"filtered-token-runs.json").write_text(json.dumps(meaningful,ensure_ascii=False,indent=2),encoding="utf-8")
print("FILTER_RESULT",json.dumps(counts))
for m in meaningful:
    print("REVIEW",json.dumps(m,ensure_ascii=False))

if counts['requires_review']:
    raise SystemExit('Substantive matches require review before packaging')
