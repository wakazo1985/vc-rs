import collections, csv, hashlib, json, pathlib, re, subprocess, sys
OLD, NEW = sys.argv[1:3]
OUT=pathlib.Path("audit-results"); OUT.mkdir(exist_ok=True)
def git(*a): return subprocess.check_output(["git",*a])
def load(ref):
    files={}
    for entry in git("ls-tree","-rz",ref).split(b"\0"):
        if not entry: continue
        meta,path=entry.split(b"\t",1)
        mode,typ,sha=meta.decode().split()
        if typ!="blob": continue
        path=path.decode("utf-8")
        b=git("cat-file","blob",sha)
        try:
            if b"\0" in b: raise UnicodeError()
            s=b.decode("utf-8-sig")
        except UnicodeError: s=None
        files[path]=(sha,b,s)
    return files
old,new=load(OLD),load(NEW)
# Verify the pinned retired inventory, and enumerate the entire candidate tree
# independently of a fixed candidate count (new workflows are also audited).
assert len(old)==259,("retired inventory",len(old))
for ref, files in ((OLD,old),(NEW,new)):
    expected=set(git("ls-tree","-rz","--name-only",ref).decode("utf-8").rstrip("\0").split("\0"))
    assert expected and set(files)==expected,("incomplete blob inventory",ref,sorted(expected-set(files)))
    print("AUDIT_INVENTORY",ref,len(files))
def lines(f,normalize=False):
    if f[2] is None:return []
    return [(i, re.sub(r"\s+","",s) if normalize else s) for i,s in enumerate(f[2].splitlines(),1) if s.strip()]
def index(fs,normalize=False):
    d=collections.defaultdict(list)
    for p,f in fs.items():
        for i,s in lines(f,normalize):d[s].append((p,i))
    return d
def runs(old,new,n,normalize):
    idx=collections.defaultdict(list)
    oldl={p:lines(f,normalize) for p,f in old.items()}
    newl={p:lines(f,normalize) for p,f in new.items()}
    for p,l in oldl.items():
        for i in range(len(l)-n+1):
            k=tuple(v for _,v in l[i:i+n])
            idx[k].append((p,i))
    matches=[]
    for p,l in newl.items():
        for i in range(len(l)-n+1):
            k=tuple(v for _,v in l[i:i+n])
            for op,j in idx.get(k,[]):
                ol=oldl[op]
                if i and j and l[i-1][1]==ol[j-1][1]:continue
                count=n
                while i+count<len(l) and j+count<len(ol) and l[i+count][1]==ol[j+count][1]:count+=1
                matches.append(dict(old_path=op,old_start=ol[j][0],old_end=ol[j+count-1][0],new_path=p,new_start=l[i][0],new_end=l[i+count-1][0],nonblank_lines=count,text="\n".join(v for _,v in l[i:i+count])))
    return sorted(matches,key=lambda r:-r["nonblank_lines"])
# Compare all nonblank text lines, including ordinary boilerplate. Exact and
# whitespace-normalized reports retain every matching line/location.
summ={}
for norm in (False,True):
    d=index(old,norm); count=0; pairs=0; name="normalized" if norm else "exact"
    with (OUT/(name+"-lines.tsv")).open("w",encoding="utf-8",newline="") as fp:
        writer=csv.writer(fp,delimiter="\t");writer.writerow(["new_path","new_line","old_path","old_line","line"])
        for p,f in new.items():
            for i,s in lines(f,norm):
                found=d.get(s,[])
                if found:count+=1
                pairs+=len(found)
                for op,j in found:writer.writerow([p,i,op,j,s])
    m=runs(old,new,5,norm)
    (OUT/(name+"-runs.json")).write_text(json.dumps(m,ensure_ascii=False,indent=2),encoding="utf-8")
    summ[name]={"matching_new_lines":count,"line_pairs":pairs,"runs_of_5_or_more_nonblank_lines":len(m),"longest":m[:12]}
# Token windows ignore whitespace and line breaks. Preserve literal values
# and identifiers; do not normalize different algorithms into the same code.
rx=re.compile(r'"(?:\\.|[^"\\])*"|[A-Za-z_][A-Za-z_0-9]*|\d+(?:\.\d+)?|[^\s]')
def tokens(f):
    return [] if f[2] is None else [(m.group(),f[2].count("\n",0,m.start())+1) for m in rx.finditer(f[2])]
# Efficient line numbers for larger files.
def tokens(f):
    if f[2] is None:return []
    out=[]
    for i,l in enumerate(f[2].splitlines(),1):
        out.extend((m.group(),i) for m in rx.finditer(l))
    return out
n=40
ot={p:tokens(f) for p,f in old.items()}
nt={p:tokens(f) for p,f in new.items()}
# Index the smaller current tree and scan all old source, not just VST code.
idx=collections.defaultdict(list)
for p,l in nt.items():
    vals=[v for v,i in l]
    for i in range(len(l)-n+1):idx[tuple(vals[i:i+n])].append((p,i))
matches=[]
for op,l in ot.items():
    vals=[v for v,i in l]
    for j in range(len(l)-n+1):
        for p,i in idx.get(tuple(vals[j:j+n]),[]):
            nl=nt[p]
            if i and j and nl[i-1][0]==l[j-1][0]:continue
            k=n
            while i+k<len(nl) and j+k<len(l) and nl[i+k][0]==l[j+k][0]:k+=1
            matches.append(dict(old_path=op,old_start=l[j][1],old_end=l[j+k-1][1],new_path=p,new_start=nl[i][1],new_end=nl[i+k-1][1],tokens=k,text=" ".join(v for v,_ in nl[i:i+k])))
matches.sort(key=lambda x:-x["tokens"])
(OUT/"token-runs.json").write_text(json.dumps(matches,ensure_ascii=False,indent=2),encoding="utf-8")
report={"old_commit":OLD,"candidate_commit":NEW,"old_files":len(old),"new_files":len(new),"old_text":sum(f[2] is not None for f in old.values()),"new_text":sum(f[2] is not None for f in new.values()),"old_binary":[p for p,f in old.items() if f[2] is None],"path_matches":sorted(set(old)&set(new)),"blob_matches":[[p,q] for p,f in new.items() for q,g in old.items() if f[0]==g[0]],"line_comparison":summ,"token_runs_count":len(matches),"longest_token_runs":matches[:15]}
(OUT/"summary.json").write_text(json.dumps(report,ensure_ascii=False,indent=2),encoding="utf-8")
print(json.dumps(report,ensure_ascii=False,indent=2))
# Matches need review: common syntax/licensing does not prove copying.
assert not report["path_matches"] and not report["blob_matches"]
