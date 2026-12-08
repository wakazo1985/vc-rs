"""Drive the installed VST3 through its real browser UI, with paced synthetic audio."""
import ctypes
import http.server
import threading
import json
import os
import pathlib
import re
import shutil
import subprocess
import sys
import time
import urllib.request
import urllib.error
import urllib.parse
from playwright.sync_api import sync_playwright
host, package, report_dir = map(lambda s:pathlib.Path(s).resolve(),sys.argv[1:])
report_dir.mkdir(parents=True,exist_ok=True)
bundle=package/"RVCRealtime.vst3"
binary=bundle/"Contents/x86_64-win/RVCRealtime.vst3"
root=bundle/"Contents/Resources/RVC"
origin="http://127.0.0.1:18765"
report={"binary":str(binary),"host":"SDK VST3 mock host, not Wave Link","audio":"asymmetric synthetic 48 kHz stereo input; 512 frames paced at nominal 10.67 ms","gpu":"not available on standard hosted runner","steps":[]}
def step(name, passed, **detail):
    report["steps"].append({"name":name,"pass":bool(passed),**detail})
    print(name,"PASS" if passed else "FAIL",json.dumps(detail,ensure_ascii=True),flush=True)
def fetch(path):
    with urllib.request.urlopen(origin+path,timeout=2) as r:
        return r.read().decode("utf-8")
def status():return json.loads(fetch("/status"))
def wait(fn,seconds=15):
    deadline=time.monotonic()+seconds
    last=None
    while time.monotonic()<deadline:
        try:
            last=fn()
            if last:return last
        except (OSError,ValueError):pass
        time.sleep(.15)
    return None
def save_settings(page):
    # A previous success message is not evidence of the current save.
    before=urllib.parse.parse_qs(fetch("/settings"))["save_id"][0]
    with page.expect_response(lambda r:r.url==origin+"/settings" and r.request.method=="POST",timeout=30000) as response:
        page.locator("#saveSettings").click(timeout=30000)
    res=response.value
    if res.status!=202:raise RuntimeError("Save not accepted: HTTP "+str(res.status))
    requested=res.text().strip()
    if not requested.isdigit() or int(requested)<=int(before):
        raise RuntimeError("Save ID did not advance: "+requested+" after "+before)
    def completed():
        values=urllib.parse.parse_qs(fetch("/settings"),keep_blank_values=True)
        if values.get("save_id")!=[requested]:return None
        outcome=values.get("save_state",[""])[0]
        if outcome=="settings_failed":raise RuntimeError("Save failed: "+str(values.get("detail")))
        return values if outcome=="settings_saved" else None
    saved=wait(completed,30)
    if not saved:raise RuntimeError("Save completion missing: "+requested)
    page.wait_for_function("(id)=>document.getElementById('settingsmsg').dataset.completedSaveId===id && !document.getElementById('saveSettings').disabled",arg=requested,timeout=30000)
    return saved
def run_host(name):
    stop=report_dir/(name+".stop")
    stop.unlink(missing_ok=True)
    log=report_dir/(name+".log")
    f=log.open("wb")
    proc=subprocess.Popen([str(host),str(binary),str(stop)],stdout=f,stderr=subprocess.STDOUT)
    f.close()
    def audio_started():
        if proc.poll() is not None:raise RuntimeError("VST3 host exited before first audio callback: "+log.read_text(errors="replace")[-2000:])
        s=status()
        # HTTP listening alone does not mean the host has processed any audio.
        return s if int(s["audio_callback_id"])>0 else None
    ready=wait(audio_started,30)
    if not ready:
        stop.touch()
        try:proc.wait(timeout=10)
        except subprocess.TimeoutExpired:proc.kill()
        raise RuntimeError("VST3 host not ready: "+log.read_text(errors="replace")[-2000:])
    # Every clean host startup must actually output original, not merely accept HTTP.
    step(name+"_startup_audio_ready",ready["selected"]==0 and ready["output_slot"]==0 and not ready["switching"],status=ready)
    return proc,stop,log
def close_host(state):
    proc,stop,log=state
    stop.touch()
    try:code=proc.wait(timeout=40)
    except subprocess.TimeoutExpired:
        proc.kill();proc.wait();code=-1
    text=log.read_text(errors="replace")
    summary=next((line for line in reversed(text.splitlines()) if line.startswith("AUDIO_FINAL")),None)
    step(log.stem+"_audio",code==0 and bool(summary),exit_code=code,summary=summary)
    if log.stem=="first":
        latencies=[int(n) for n in re.findall(r"^HOST_LATENCY (\d+)$",text,re.M)]
        # 48kHz, default 130ms RVC block x2. Signalsmith group delay
        # must be nonzero and distinct from RVC and the LPC robot.
        robot_latency=2*int(.01633*48000)
        step("sdk_reported_latency",bool(latencies) and latencies[0]==0 and 12480 in latencies and robot_latency in latencies and any(0<n<12480 and n!=robot_latency for n in latencies) and latencies[-1]==0,reported_samples=latencies,expected_robot=robot_latency)
def key(number,release=False):
    # Test only these explicitly assigned function keys, on the isolated runner.
    ctypes.windll.user32.keybd_event(0x70+number-1,0,2 if release else 0,0)
def press(number):
    key(number);time.sleep(.15);key(number,True)
state=None
try:
    state=run_host("first")
    initial=status()
    step("startup_original",initial["selected"]==0 and initial["output_slot"]==0 and int(initial["audio_callback_id"])>0,status=initial)
    with sync_playwright() as pw:
        browser=pw.chromium.launch(headless=True)
        page=browser.new_page()
        page.on("pageerror",lambda err:print("BROWSER_JS_ERROR",ascii(str(err)),flush=True))
        page.goto(origin+"/control.html")
        page.wait_for_function("document.getElementById('settingsdetail').textContent.includes('同梱RVCを自動認識')")
        settings=urllib.parse.parse_qs(fetch("/settings"))
        step("voice_tuning_baseline",all(abs(float(settings["p"+str(k)][0])-v)<1e-6 for k,v in {1:12,3:0,4:0.5,13:15,14:1,15:0.25,16:-8,17:0.50,18:0.25,19:0,20:0,21:1,2:3,22:1,23:0,24:0,5:-60,6:130,7:80,8:2000,9:0,10:100,11:0,25:120,26:55,27:50,28:100,29:0,30:100}.items()))
        step("automatic_bundle_paths",settings.get("bundled")==["1"] and pathlib.Path(settings["root"][0])==root and pathlib.Path(settings["python"][0])==root/"runtime/python.exe" and all(pathlib.Path(settings["model"+str(i)][0]).is_file() and pathlib.Path(settings["index"+str(i)][0]).is_file() for i in range(2)) and initial["engine_enabled"] and page.locator("input[name=root]").get_attribute("readonly") is not None and page.locator("#autofill").is_hidden())
        # Before any voice selection, verify that startup actually launches
        # the bundled Python worker while selected/output remain original.
        def startup_requested():
            current=urllib.parse.parse_qs(fetch("/settings"))
            trace=fetch("/diagnostics/recent")
            return current.get("warmup",[""])[0] in ("loading","ready","error") and "startup_prewarm requested slot=1 output=0" in trace
        warm=wait(startup_requested,15)
        step("startup_prewarm_before_first_key",bool(warm) and status()["selected"]==0 and status()["output_slot"]==0)
        # Hosted runner has no GPU: require the actual Python CUDA failure,
        # not a fabricated ready state or merely a pending request.
        error=wait(lambda: urllib.parse.parse_qs(fetch("/settings")).get("warmup")==["error"],70)
        trace=fetch("/diagnostics/recent")
        step("startup_worker_launch_no_gpu_original_preserved",bool(error) and status()["selected"]==0 and status()["output_slot"]==0 and "startup_prewarm state=error" in trace)
        page.wait_for_function("document.getElementById('warmupstate').textContent.includes('準備エラー')",timeout=15000)
        # No initial path entry, autofill or save: test F8/HTML from first startup.
        # Test the real Control selection buttons, not the retired browser pages.
        for slot in (1,1,2,3,4,0,2,1,0):
            page.locator("#voices button").nth(slot).click(timeout=20000)
            selected=wait(lambda: (s if (s:=status())["selected"]==slot and not s["pending"] else None),20)
            if not selected:
                step("control_select_"+str(slot),False);continue
            if slot>=3:
                observed=wait(lambda:status()["output_slot"]==slot and not status()["worker_error"] and not status()["switching"],15)
                step("native_dsp_output_"+str(slot),bool(observed),status=status())
            elif slot:
                observed=wait(lambda: (s if (s:=status())["selected"]==slot and s["worker_error"] else None),70)
                step("control_select_"+str(slot),bool(observed) and status()["output_slot"]==0,status=status())
            else:
                step("control_original",bool(wait(lambda:status()["output_slot"]==0 and not status()["switching"],15)))
        # Tanuesa's actual HTML branch creates an iframe with RelativePath+"?"+HTMLFileArgs.
        # Emulate that exact DOM operation, with the deployed immutable HTML files.
        tanu_settings=urllib.parse.parse_qs(fetch("/settings"))
        tanu_dir=pathlib.Path(tanu_settings["tanuesa_dir"][0])
        args=tanu_settings["tanuesa_args"][0]
        names=["original","child","girl","male","robot"]
        step("tanuesa_five_bundled_html_files",tanu_dir==bundle and all((bundle/(n+".html")).is_file() for n in names))
        step("control_lists_full_paths",all(page.locator("#tanuPath"+str(i)).input_value()==str(bundle/(n+".html")) for i,n in enumerate(names)))
        wrapper=report_dir/"audit_embed.html"
        wrapper.write_text("<!doctype html><div id='viewer'></div>",encoding="utf-8")
        for slot in (1,2,3,4,0):
            frame_page=browser.new_page()
            frame_page.goto(wrapper.as_uri())
            frame_page.evaluate("""({relative,args})=>{const obj=document.createElement("iframe");obj.setAttribute("frameborder","0");obj.src=relative+"?"+args;obj.style.position="absolute";obj.style.visibility="hidden";document.getElementById("viewer").appendChild(obj)}""",{"relative":(bundle/(names[slot]+".html")).as_uri(),"args":args})
            frame=frame_page.frame_locator("iframe").locator("html[data-result]")
            frame.wait_for(state="attached",timeout=15000)
            result=frame.get_attribute("data-result")
            selected=wait(lambda:status()["selected"]==slot and not status()["pending"],15)
            # GPU-free runner can only check command delivery for RVC slots;
            # explicitly distinguish it from real converted output.
            actual=slot in (1,2) or bool(wait(lambda:status()["output_slot"]==slot and not status()["worker_error"],15))
            observed=status()
            step("tanuesa_embedded_"+names[slot],result=="accepted" and bool(selected) and actual,result=result,selected=observed["selected"],output_slot=observed["output_slot"],audio_verified=slot not in (1,2) and actual)
            frame_page.close()
        # User-supplied Tanuesa ZIP: forOBS3.html lines 1232-1276.
        # Non-YouTube URL branch assigns src and appends a hidden iframe.
        # Use an actual loopback HTTP parent, not Playwright route.fulfill:
        # mocked responses do not establish the real network address space.
        # Never grant extra permissions or disable browser security.
        url_list=[page.locator("#tanuUrl"+str(i)).input_value() for i in range(5)]
        step("control_lists_operation_urls",all(u==origin+"/tanuesa/"+n+".html#"+args for u,n in zip(url_list,names)))
        class PreviewHandler(http.server.BaseHTTPRequestHandler):
            def do_GET(self):
                body=b"<!doctype html><html><body><div id='viewer'></div></body></html>"
                self.send_response(200)
                self.send_header("Content-Type","text/html; charset=utf-8")
                self.send_header("Content-Length",str(len(body)))
                self.end_headers()
                self.wfile.write(body)
            def log_message(self,*args):
                pass
        preview=http.server.ThreadingHTTPServer(("127.0.0.1",0),PreviewHandler)
        thread=threading.Thread(target=preview.serve_forever,daemon=True)
        thread.start()
        try:
            for parent,parent_url in (("file",wrapper.as_uri()),("cross-origin","http://127.0.0.1:"+str(preview.server_port)+"/tanu-preview")):
                frame_page=browser.new_page()
                events=[]
                def safe_url(url):
                    return url.split("#",1)[0].split("?",1)[0]
                def on_response(response):
                    if "/tanuesa/" in response.url:
                        events.append({"url":safe_url(response.url),"status":response.status,
                                       "x_frame_options":response.headers.get("x-frame-options","")})
                frame_page.on("response",on_response)
                frame_page.on("requestfailed",lambda req:events.append({"url":safe_url(req.url),"failure":req.failure}))
                try:
                    frame_page.goto(parent_url)
                    for slot in (1,2,3,4,0):
                        events.clear()
                        frame_page.evaluate("""url=>{
                            const viewer=document.getElementById("viewer");
                            viewer.replaceChildren();
                            const media={TOptions:{URLPath:url},Prop:{}};
                            const obj=document.createElement("iframe");
                            let target=media.TOptions.URLPath;
                            obj.setAttribute("frameborder","0");
                            obj.src=target;
                            obj.style.position="absolute";
                            obj.style.visibility="hidden";
                            media.Prop.originalHeight=obj.offsetHeight-0;
                            media.Prop.originalWidth=obj.offsetWidth-0;
                            viewer.appendChild(obj);
                        }""",url_list[slot])
                        frame=frame_page.frame_locator("iframe").locator("html[data-result]")
                        try:
                            frame.wait_for(state="attached",timeout=15000)
                            result=frame.get_attribute("data-result")
                        except Exception as exc:
                            result="timeout"
                            events.append({"error":type(exc).__name__})
                        selected=wait(lambda:status()["selected"]==slot and not status()["pending"],15)
                        actual=slot in (1,2) or bool(wait(lambda:status()["output_slot"]==slot and not status()["worker_error"],15))
                        observed=status()
                        step("tanuesa_url_"+parent+"_"+names[slot],result=="accepted" and bool(selected) and actual,
                             result=result,selected=observed["selected"],output_slot=observed["output_slot"],audio_verified=slot not in (1,2) and actual,events=list(events))
                finally:
                    frame_page.close()
        finally:
            preview.shutdown()
            preview.server_close()
            thread.join(timeout=5)
        wrong=browser.new_page()
        wrong.goto(origin+"/tanuesa/male.html#token="+"0"*64)
        wrong.wait_for_function("document.documentElement.dataset.result",timeout=10000)
        step("tanuesa_url_wrong_token_denied",wrong.locator("html").get_attribute("data-result")=="error" and status()["selected"]==0)
        wrong.close()
        # Incorrect capability must not change selected voice.
        invalid=browser.new_page()
        invalid.goto((bundle/"male.html").as_uri()+"?token="+"0"*64)
        invalid.wait_for_function("document.documentElement.dataset.result",timeout=10000)
        step("tanuesa_wrong_token_denied",invalid.locator("html").get_attribute("data-result")=="error" and status()["selected"]==0)
        invalid.close()
        wrapper.unlink(missing_ok=True)
        # Real OS key injection may be blocked on a noninteractive hosted runner.
        for number,slot in ((8,1),(9,2),(10,3),(11,4),(8,1)):
            press(number)
            hot=wait(lambda:status()["selected"]==slot,5)
            step("physical_F"+str(number),bool(hot),status=status())
        press(7)
        original=wait(lambda:status()["selected"]==0 and status()["output_slot"]==0,5)
        step("physical_F7",bool(original),status=status())
        if not original:
            page.locator("#voices button").nth(0).click(timeout=20000)
            wait(lambda:status()["selected"]==0 and status()["output_slot"]==0,10)
        key(12)
        try:held=wait(lambda:status()["echo"],5);time.sleep(1)
        finally:key(12,True)
        released=wait(lambda:not status()["echo"],5)
        step("physical_F12_hold_release",bool(held and released),status=status())
        echo_log=fetch("/diagnostics/recent")
        wet_peaks=[float(n) for n in re.findall(r"echo_wet_peak=([0-9.]+)",echo_log)]
        step("physical_F12_actual_wet_signal",bool(wet_peaks) and max(wet_peaks)>.001,peak=max(wet_peaks,default=0.0))
        def released_dry():
            lines=[s for s in fetch("/diagnostics/recent").splitlines() if "audio interval_ms=" in s]
            if not lines:return False
            m=re.search(r"echo_wet_peak=([0-9.]+)",lines[-1]);n=re.search(r"input_peak=([0-9.]+)",lines[-1])
            return bool(m and n and float(m.group(1))==0 and float(n.group(1))>.01)
        step("physical_F12_released_dry",bool(wait(released_dry,5)))
        step("native_legacy_fields_hidden",all(page.locator("[name=p"+str(i)+"]").is_hidden() for i in (17,18,20,21)) and all(page.locator("[name=p"+str(i)+"]").is_visible() for i in (16,23,19,24)))
        step("robot_controls_visible",all(page.locator("#voiceParams3 [name=p"+str(i)+"]").is_visible() for i in (19,24,28,29,30)) and page.locator("#voiceParams3 input:visible").count()==5 and "100Hz" in page.locator("#voiceParams3 label").first.inner_text())
        # Actual native bypass must stop reporting a pending switch.
        page.locator("#voices button").nth(4).click(timeout=20000)
        assert wait(lambda:status()["output_slot"]==4,15)
        page.locator("[name=p10]").fill("0")
        zero_saved=save_settings(page)
        step("robot_zero_mix_saved",float(zero_saved["p10"][0])==0,save_id=zero_saved["save_id"][0])
        step("robot_zero_mix_not_switching",bool(wait(lambda:status()["selected"]==4 and status()["output_slot"]==0 and not status()["switching"],15)))
        # An unavailable RVC model must not prevent independent DSP tuning.
        missing=pathlib.Path(settings["index0"][0])
        backup=missing.with_name(missing.name+".audit-temp")
        missing.rename(backup)
        try:
            page.locator("[name=p28]").fill("75")
            saved=save_settings(page)
            step("native_settings_without_rvc_model",float(saved["p28"][0])==75 and bool(saved.get("detail",[""])[0]) and not missing.exists(),save_id=saved["save_id"][0],robot_strength=saved["p28"][0],detail=saved.get("detail",[""])[0])
        finally:
            backup.rename(missing)
        # Persist audio settings using the same UI, without manually editing paths.
        # Distinct Formants and existing voice values; a single shared set.
        test_params={1:24,3:0.15,4:0.2,13:18,14:0.2,15:0.3,16:-7,17:0.65,18:0.75,19:1,20:0.4,21:0.6,2:1,22:2,23:-2,24:0.5,5:-55,6:140,7:70,8:2100,9:1,10:95,11:-1,25:140,26:65,27:40,28:70,29:35,30:85}
        for k,v in test_params.items():
            field=page.locator('[name=p'+str(k)+']')
            if k==9:field.select_option(str(v))
            elif field.is_visible():field.fill(str(v))
            else:field.evaluate("(el,v)=>el.value=String(v)",v) # legacy hidden host IDs, not user-visible controls
        step("16_individual_7_shared_fields",page.locator("#parameters fieldset").count()==6 and page.locator("#echoParams [name^=p]").count()==3 and all(page.locator("#voiceParams"+str(i)+" [name^=p]").count()==(7 if i==3 else 4) for i in range(4)) and page.locator("#sharedParams [name^=p]").count()==7 and page.locator("#parameters [name^=p]").count()==30 and all(page.locator("#parameters [name=p"+str(i)+"]").count()==1 for i in range(31) if i!=12))
        actual=save_settings(page)
        step("save_without_manual_paths",True,save_id=actual["save_id"][0])
        mismatches={str(k):{"expected":v,"actual":actual.get("p"+str(k))} for k,v in test_params.items() if abs(float(actual["p"+str(k)][0])-v)>1e-6}
        step("independent_voice_values_saved",not mismatches,mismatches=mismatches,save_id=actual["save_id"][0])
        step("distinct_save_ids",int(zero_saved["save_id"][0])<int(saved["save_id"][0])<int(actual["save_id"][0]))
        diag=fetch("/diagnostics/recent")
        (report_dir/"browser-diagnostics.log").write_text(diag,encoding="utf-8")
        step("automatic_diagnostic_history","session_start" in diag and "audio interval_ms=" in diag and "selection slot=" in diag and "worker status=" in diag,rows=len(diag.splitlines()))
        # Check the actual browser download, not merely a visible link.
        logs=pathlib.Path(os.environ["TEMP"])/"RVCRealtime/logs"
        logs.mkdir(parents=True,exist_ok=True)
        fixture=logs/"instance_999999_0_999999999.json.process.log"
        excluded=logs/"instance_999999_0_999999999.json"
        fixture.write_text("DOWNLOAD_WORKER_FIXTURE",encoding="utf-8")
        excluded.write_text("DO_NOT_EXPORT_CONFIG_FIXTURE",encoding="utf-8")
        before=status()
        try:
            with page.expect_download(timeout=30000) as event:
                page.locator("#downloadLogs").click()
            download=event.value
            destination=report_dir/"downloaded-diagnostics.log"
            download.save_as(destination)
            exported=destination.read_text(encoding="utf-8",errors="replace")
            step("actual_log_file_download",download.suggested_filename=="RVCRealtime-diagnostics.log" and "session_start" in exported and "audio interval_ms=" in exported and "===== diagnostics_" in exported and "CURRENT DIAGNOSTIC STATE" in exported and "RECENT IN-MEMORY HISTORY" in exported and "DOWNLOAD_WORKER_FIXTURE" in exported and "DO_NOT_EXPORT_CONFIG_FIXTURE" not in exported,bytes=destination.stat().st_size)
            with urllib.request.urlopen(origin+"/diagnostics/download",timeout=30) as response:
                step("download_response_headers",response.status==200 and response.headers.get("Content-Disposition")=='attachment; filename="RVCRealtime-diagnostics.log"' and response.headers.get("Cache-Control")=="no-store")
            try:
                req=urllib.request.Request(origin+"/diagnostics/download",headers={"Origin":"https://example.invalid"})
                with urllib.request.urlopen(req,timeout=5):pass
                denied=False
            except urllib.error.HTTPError as e:denied=e.code==403
            step("download_cross_origin_denied",denied)
            after=status()
            step("download_does_not_change_audio_or_selection",after["audio_callback_id"]!=before["audio_callback_id"] and after["selected"]==before["selected"] and after["engine_enabled"]==before["engine_enabled"])
        finally:
            fixture.unlink(missing_ok=True)
            excluded.unlink(missing_ok=True)
        # Preserve the original latency requirement: explicitly return to original.
        page.locator("#voices button").nth(0).click(timeout=30000)
        def final_original():
            s=status()
            latencies=re.findall(r"^HOST_LATENCY (\d+)$",state[2].read_text(errors="replace"),re.M)
            return s["selected"]==0 and s["output_slot"]==0 and not s["switching"] and bool(latencies) and latencies[-1]=="0"
        step("final_original_latency_zero",bool(wait(final_original,15)),status=status())
        browser.close()
    close_host(state);state=None
    # Relocate the same bundle. The persisted absolute paths still point to the
    # old location; the next startup must ignore those paths.
    moved=pathlib.Path(os.environ["TEMP"])/"RVC Portable Relocation Test"
    moved.mkdir(exist_ok=True)
    new_bundle=moved/bundle.name
    if new_bundle.exists():raise RuntimeError("unexpected existing relocation directory")
    shutil.move(str(bundle),str(new_bundle))
    bundle=new_bundle
    binary=bundle/"Contents/x86_64-win/RVCRealtime.vst3"
    root=bundle/"Contents/Resources/RVC"
    state=run_host("restart")
    restored=status()
    settings=urllib.parse.parse_qs(fetch("/settings"))
    step("independent_voice_values_after_restart",all(float(settings["p"+str(k)][0])==v for k,v in test_params.items()))
    step("relocated_original_and_config",restored["selected"]==0 and restored["output_slot"]==0 and restored["engine_enabled"] and pathlib.Path(settings["root"][0])==root and pathlib.Path(settings["python"][0])==root/"runtime/python.exe" and all(pathlib.Path(settings["model"+str(i)][0]).is_file() for i in range(2)),status=restored)
    close_host(state);state=None
    # Exercise the real persistent configuration upgrade, not just a clean install.
    # Use Win32 profile writes on the isolated runner; retain other sections.
    ini=pathlib.Path(os.environ["LOCALAPPDATA"])/"RVCRealtime"/"settings.ini"
    if not ini.is_file():raise RuntimeError("legacy migration fixture missing: "+str(ini))
    write=ctypes.windll.kernel32.WritePrivateProfileStringW
    write.argtypes=[ctypes.c_wchar_p,ctypes.c_wchar_p,ctypes.c_wchar_p,ctypes.c_wchar_p]
    write.restype=ctypes.c_int
    def ini_set(key,value):
        if not write("Paths",key,None if value is None else str(value),str(ini)):
            raise OSError("WritePrivateProfileStringW "+key)
    legacy_formants={2:3,22:1,23:0,24:0}
    for label,revision in (("legacy22",None),("legacy46","independent-v1")):
        ini_set("VoiceParameterRevision",revision)
        ini_set("VoiceModelRevision","jej-walle-v1")
        ini_set("EchoParameterRevision",None)
        ini_set("RobotParameterRevision",None)
        for i in range(22,46):
            ini_set("Param"+str(i),None if revision is None else 0)
        ini_set("Param2",-4)
        state=run_host(label)
        migrated=urllib.parse.parse_qs(fetch("/settings"))
        wanted={k:v for k,v in test_params.items() if k not in legacy_formants and k<25}
        wanted.update(legacy_formants)
        step(label+"_preserves_original_voice_and_shared_values",all(abs(float(migrated["p"+str(k)][0])-v)<1e-6 for k,v in wanted.items()))
        step(label+"_31_parameter_schema",set(k for k in migrated if re.fullmatch(r"p\d+",k))=={"p"+str(i) for i in range(31) if i!=12})
        step(label+"_echo_defaults",all(float(migrated["p"+str(k)][0])==v for k,v in {25:120,26:55,27:50}.items()))
        step(label+"_robot_defaults",all(float(migrated["p"+str(k)][0])==v for k,v in {28:100,29:0,30:100}.items()))
        step(label+"_original_output",status()["selected"]==0 and status()["output_slot"]==0)
        close_host(state);state=None
    # Test the immediate predecessor schema: 25 parameters, old voice revision,
    # no echo revision. Leftover IDs must not be interpreted as echo settings.
    ini_set("VoiceParameterRevision","formant-only-v1")
    ini_set("EchoParameterRevision",None)
    ini_set("RobotParameterRevision",None)
    for k,v in test_params.items():ini_set("Param"+str(k),v)
    for k in (25,26,27):ini_set("Param"+str(k),0)
    state=run_host("legacy25")
    migrated=urllib.parse.parse_qs(fetch("/settings"))
    step("legacy25_voice_values",all(abs(float(migrated["p"+str(k)][0])-v)<1e-6 for k,v in test_params.items() if k<25))
    step("legacy25_echo_defaults",all(float(migrated["p"+str(k)][0])==v for k,v in {25:120,26:55,27:50}.items()))
    close_host(state);state=None
    # Preserve the immediately previous 28-ID schema, ignore stale new IDs.
    ini_set("VoiceParameterRevision","formant-only-v1")
    ini_set("EchoParameterRevision","echo-v1")
    ini_set("RobotParameterRevision",None)
    for k,v in test_params.items():ini_set("Param"+str(k),v)
    state=run_host("legacy28")
    migrated=urllib.parse.parse_qs(fetch("/settings"))
    step("legacy28_previous_values",all(float(migrated["p"+str(k)][0])==v for k,v in test_params.items() if k<28))
    step("legacy28_robot_defaults",all(float(migrated["p"+str(k)][0])==v for k,v in {28:100,29:0,30:100}.items()))
    close_host(state);state=None
    # Existing saved male values are migrated once, while all other values
    # remain unchanged. The current HTML schema is used in this fixture.
    ini_set("VoiceParameterRevision","formant-only-v1")
    ini_set("EchoParameterRevision","echo-v1")
    ini_set("RobotParameterRevision","robot-v1")
    ini_set("MaleTuningRevision",None)
    for k,v in test_params.items():ini_set("Param"+str(k),v)
    state=run_host("male_trial_upgrade")
    wanted=dict(test_params);wanted.update({16:-8,23:0,17:0.50,18:0.25})
    migrated=urllib.parse.parse_qs(fetch("/settings"))
    step("male_trial_only_migrated",all(abs(float(migrated["p"+str(k)][0])-v)<1e-6 for k,v in wanted.items()))
    step("male_trial_marker_saved","male_trial migrated" in fetch("/diagnostics/recent"))
    close_host(state);state=None
    state=run_host("male_trial_restart")
    migrated=urllib.parse.parse_qs(fetch("/settings"))
    step("male_trial_persisted",all(abs(float(migrated["p"+str(k)][0])-v)<1e-6 for k,v in wanted.items()))
    close_host(state);state=None
    logs=pathlib.Path(os.environ["TEMP"])/"RVCRealtime/logs"
    if logs.exists():
        for f in logs.glob("*.log"):
            shutil.copy2(f,report_dir/f.name)
    files=list(report_dir.glob("diagnostics_*.log"))
    disk=any("audio interval_ms=" in f.read_text(errors="replace") for f in files)
    step("automatic_log_persisted_after_exit",disk,files=len(files))
except Exception as exc:
    step("scenario_exception",False,error=repr(exc))
finally:
    if state:
        try:close_host(state)
        except Exception as exc:step("host_cleanup",False,error=repr(exc))
    (report_dir/"simulation.json").write_text(json.dumps(report,ensure_ascii=False,indent=2),encoding="utf-8")
print("SCENARIO_RESULT",sum(s["pass"] for s in report["steps"]),"/",len(report["steps"]),flush=True)
sys.exit(0 if report["steps"] and all(s["pass"] for s in report["steps"]) else 1)
