"""Exercise production joiner in Chromium with real File objects, SHA256 and writable-stream contract.
Native OS save picker is replaced by a test double; UI, hashing and all bytes are exercised."""
import hashlib,json,pathlib,tempfile
from playwright.sync_api import sync_playwright
template=pathlib.Path("audit-only/join_full_template.html").read_text(encoding="utf-8")
with tempfile.TemporaryDirectory() as d:
    root=pathlib.Path(d)
    data=[bytes([i])*1024 for i in range(1,19)]
    parts=[dict(name=f"full.zip.{i+1:02d}",size=len(b),sha256=hashlib.sha256(b).hexdigest(),url="https://example.com/"+str(i)) for i,b in enumerate(data)]
    files=[]
    for p,b in zip(parts,data):
        f=root/p["name"];f.write_bytes(b);files.append(str(f))
    pagefile=root/"join.html";pagefile.write_text(template.replace("__PARTS_JSON__",json.dumps(parts)),encoding="utf-8")
    with sync_playwright() as p:
        browser=p.chromium.launch()
        page=browser.new_page()
        page.add_init_script("""window.written=[];window.committed=false;window.aborted=false;window.mode='ok';window.showSaveFilePicker=async()=>{if(window.mode==='cancel')throw new DOMException('cancel','AbortError');return {createWritable:async()=>({write:async b=>{if(window.mode==='disk')throw Error('disk full');window.written.push(...new Uint8Array(b));},close:async()=>{window.committed=true;},abort:async()=>{window.written=[];window.aborted=true;}})}};""")
        def start():
            page.goto(pagefile.as_uri())
            page.locator("#files").set_input_files(files)
            assert page.locator("#join").is_enabled()
        start()
        page.locator("#join").click()
        page.wait_for_function("window.committed")
        assert bytes(page.evaluate("window.written"))==b"".join(data)
        assert page.locator("#progress").get_attribute("value")=="18"
        print("JOIN_BYTES_PASS")
        start()
        page.locator("#files").set_input_files(files[:-1])
        assert page.locator("#join").is_disabled()
        assert "18" in page.locator("#status").inner_text()
        print("MISSING_PART_PASS")
        pathlib.Path(files[-1]).write_bytes(b"x"*1024)
        start()
        page.locator("#join").click()
        page.wait_for_function("window.aborted")
        assert not page.evaluate("window.committed") and page.evaluate("window.written.length") == 0
        assert "破損" in page.locator("#status").inner_text()
        print("CORRUPTED_PART_PASS")
        pathlib.Path(files[-1]).write_bytes(data[-1])
        for mode in ("cancel","disk"):
            start()
            page.evaluate("(mode)=>window.mode=mode",mode)
            page.locator("#join").click()
            page.wait_for_function("!document.getElementById('join').disabled")
            assert not page.evaluate("window.committed")
            assert ("キャンセル" if mode=="cancel" else "disk full") in page.locator("#status").inner_text()
            if mode=="disk":assert page.evaluate("window.aborted")
            print(mode.upper()+"_PASS")
        page=browser.new_page()
        page.add_init_script("window.showSaveFilePicker=undefined")
        page.goto(pagefile.as_uri())
        page.locator("#files").set_input_files(files)
        assert page.locator("#join").is_disabled()
        assert "Chrome" in page.locator("#status").inner_text()
        print("UNSUPPORTED_BROWSER_PASS")
        browser.close()
