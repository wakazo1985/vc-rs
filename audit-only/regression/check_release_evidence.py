"""Candidate qualification gate: actual same-run evidence, never claim untested GPU/host behavior."""
import hashlib,json,os,pathlib,re,subprocess,sys
known_path,sim_path,audit_path,zip_path,out=map(pathlib.Path,sys.argv[1:])
def require(condition,message):
    if not condition:raise RuntimeError(message)
known=json.loads(known_path.read_text(encoding="utf-8"))
sim=json.loads(sim_path.read_text(encoding="utf-8"))
audit=json.loads(audit_path.read_text(encoding="utf-8"))
required_known={"R01_stale_generation","R06_html_stalled","R07_stereo_peak","R09_original_status","R10_shutdown_retry","R11_control_response_timeout","R12_worker_stop_race"}
results=known["results"]
require(required_known<={r["id"] for r in results} and all(r["passed"] is True for r in results),"Missing or failed known-defect regression")
require(known["passed"]==known["total"]==len(results),"Inconsistent known-defect counts")
speech=json.loads((known_path.parent/"speech/speech-metrics.json").read_text(encoding="utf-8"))
require(speech["active_voice_coverage"]>=.8 and speech["robot_diff_ratio"]>.35 and speech["echo_diff_ratio"]>.25,"Missing or failed actual speech DSP render")
require(speech["delayed_dry_negative_control"]<1e-8 and speech["strength_zero_dry_error"]<1e-6 and set(speech["robot_control_diff_ratios"])=={"pitch","formant","strength","metal","clarity"} and all(v>.01 for v in speech["robot_control_diff_ratios"].values()),"Missing latency-aligned negative control or robot DSP control evidence")
equivalence=json.loads((known_path.parent/"dsp-equivalence.json").read_text(encoding="utf-8"))
require(equivalence["bit_exact"] is True and equivalence["baseline"]=="1794e335fec0eba0adedb22bba7abd8eddd2a453" and equivalence["samples"]==1013600 and equivalence["rates"]==[44100,48000,96000,192000],"Missing bit-exact DSP equivalence evidence")
steps=sim["steps"]
names={s["name"] for s in steps}
required={"first_startup_audio_ready","restart_startup_audio_ready","legacy22_startup_audio_ready","legacy46_startup_audio_ready","legacy25_startup_audio_ready","legacy28_startup_audio_ready","male_trial_upgrade_startup_audio_ready","male_trial_restart_startup_audio_ready","robot_zero_mix_saved","distinct_save_ids","final_original_latency_zero","native_settings_without_rvc_model","robot_zero_mix_not_switching","robot_controls_visible","sdk_reported_latency","startup_original","startup_prewarm_before_first_key","native_dsp_output_3","native_dsp_output_4","control_original","physical_F7","physical_F8","physical_F9","physical_F10","physical_F11","physical_F12_hold_release","physical_F12_actual_wet_signal","physical_F12_released_dry","legacy22_echo_defaults","legacy46_echo_defaults","legacy25_voice_values","legacy25_echo_defaults","legacy25_audio","legacy22_robot_defaults","legacy46_robot_defaults","legacy28_previous_values","legacy28_robot_defaults","legacy28_audio","independent_voice_values_saved","independent_voice_values_after_restart","automatic_log_persisted_after_exit","tanuesa_url_wrong_token_denied","tanuesa_wrong_token_denied","download_cross_origin_denied","first_audio","restart_audio","legacy22_audio","legacy46_audio","male_trial_upgrade_audio","male_trial_restart_audio"}
for name in ("original","child","girl","male","robot"):
    required.add("tanuesa_embedded_"+name)
    required.add("tanuesa_url_file_"+name)
require(required<=names and all(s["pass"] is True for s in steps),"Missing or failed SDK/browser scenario")
for s in steps:
    if s["name"].startswith(("tanuesa_embedded_","tanuesa_url_file_","tanuesa_url_cross-origin_")):
        slot=("original","child","girl","male","robot").index(s["name"].split("_")[-1])
        require(s["selected"]==slot and (s["audio_verified"] is False if slot in (1,2) else s["audio_verified"] is True and s["output_slot"]==slot),"Misleading Tanuesa evidence "+s["name"])
audio=[s for s in steps if s["name"].endswith("_audio")]
require(len(audio)>=6,"Missing audio reports")
for s in audio:
    fields=dict(re.findall(r"(\w+)=([0-9.]+)",s["summary"]))
    require(s["exit_code"]==0 and int(fields["blocks"])>0 and all(int(fields[k])==0 for k in ("quiet","invalid","nonmono","process_overrun")) and float(fields["peak"])<=1.0,s["name"]+" failed audio contract")
require(audit["files"]==len(audit["manifest"]) and audit["files"]>0,"Incomplete package inventory")
with zip_path.open("rb") as f:actual=hashlib.file_digest(f,"sha256").hexdigest()
require(actual==audit["sha256"],"Candidate ZIP bytes do not match qualified manifest")
commit=subprocess.check_output(["git","rev-parse","HEAD"],text=True).strip()
require(commit==os.environ["GITHUB_SHA"],"Source checkout is not the workflow revision")
inventory=subprocess.check_output(["git","ls-files","-z"],text=True).split("\0")
inventory=[p for p in inventory if p]
source_hashes={p:hashlib.sha256(pathlib.Path(p).read_bytes()).hexdigest() for p in inventory}
q={"classification":"candidate-only","automated_gate":"pass","commit":commit,"run_id":os.environ["GITHUB_RUN_ID"],"zip_sha256":actual,"zip_bytes":zip_path.stat().st_size,"packaged_files":audit["files"],"known_defects":len(results),"sdk_browser_scenarios":len(steps),"audio_scenarios":len(audio),"tracked_source_inventory":source_hashes,"unverified":["CUDA inference on RTX 5070 Ti","Wave Link 3 actual audio/latency","Tanuesa3 native app","physical full-size browser disk save","complete external dependency review"],"production_ready":False}
out.parent.mkdir(parents=True,exist_ok=True)
out.write_text(json.dumps(q,ensure_ascii=False,indent=2),encoding="utf-8")
print("CANDIDATE_QUALIFICATION_PASS",commit,len(results),len(steps),len(audio),actual,flush=True)
