//! Host adapter for the original-checkpoint C++ engine. No ONNX inference.
use crate::{config::PluginConfig, params::VcRvcParams};
use nice_plug::prelude::ProcessMode;
use std::{
    ffi::{c_char, c_void, CStr, CString},
    sync::{
        atomic::{AtomicBool, AtomicPtr, AtomicU32, Ordering},
        Arc, Mutex,
    },
    thread::{self, JoinHandle, Thread},
    time::Duration,
};
use vc_core::validation::CONVERSION_TIMING_LIMITS;

pub const MIN_CHUNK_MS: u32 = CONVERSION_TIMING_LIMITS.min_chunk_ms;
pub const MAX_CHUNK_MS: u32 = CONVERSION_TIMING_LIMITS.max_chunk_ms;
#[derive(Clone, Debug)]
pub(crate) struct PluginStatus {
    pub summary: String,
    pub detail: Option<String>,
}
impl PluginStatus {
    pub fn new(summary: impl Into<String>) -> Self {
        Self {
            summary: summary.into(),
            detail: None,
        }
    }
}
#[derive(Default)]
pub(crate) struct ReloadWaker {
    thread: Mutex<Option<Thread>>,
}
impl ReloadWaker {
    pub(crate) fn wake(&self) {
        if let Ok(t) = self.thread.lock() {
            if let Some(t) = t.as_ref() {
                t.unpark();
            }
        }
    }
}
type Create = unsafe extern "C" fn(*const c_char, u32, *mut c_char, usize) -> *mut c_void;
type Destroy = unsafe extern "C" fn(*mut c_void);
type Select = unsafe extern "C" fn(*mut c_void, u32) -> bool;
type Reset = unsafe extern "C" fn(*mut c_void);
type Process = unsafe extern "C" fn(*mut c_void, *const f32, *mut f32, usize);
type Counters = unsafe extern "C" fn(*mut c_void, *mut u64, usize) -> bool;
type Delay = unsafe extern "C" fn(u32) -> u32;
type Active = unsafe extern "C" fn(*mut c_void) -> u32;
type Metrics = unsafe extern "C" fn(*mut c_void, u32, *mut u64, usize) -> bool;
type WorkerError = unsafe extern "C" fn(*mut c_void, u32, *mut c_char, usize) -> u64;
struct Core {
    _dll: libloading::Library,
    engine: *mut c_void,
    destroy: Destroy,
    select: Select,
    active: Active,
    reset: Reset,
    process: Process,
    counters: Counters,
    metrics: Option<Metrics>,
    worker_error: WorkerError,
    delay: u32,
    ready_mask: u32,
}
impl Core {
    #[cfg(windows)]
    fn load(max_block: usize, diag: &crate::diagnostics::Diagnostics) -> anyhow::Result<Self> {
        let root = crate::diagnostics::local_dir()
            .ok_or_else(|| anyhow::anyhow!("VST3 bundle path missing"))?;
        anyhow::ensure!(root.is_dir(), "VST3 bundle missing: {}", root.display());
        let dll = crate::dll_path::plugin_dir()
            .ok_or_else(|| anyhow::anyhow!("VST3 DLL directory missing"))?
            .join("voicebank_core.dll");
        let path = CString::new(
            root.to_str()
                .ok_or_else(|| anyhow::anyhow!("Invalid model path"))?,
        )?;
        unsafe {
            let library: libloading::Library =
                libloading::os::windows::Library::load_with_flags(&dll, 0x00000100 | 0x00001000)?
                    .into();
            let create = *library.get::<Create>(b"voicebank_create_for_host_report\0")?;
            let destroy = *library.get::<Destroy>(b"voicebank_destroy\0")?;
            let select = *library.get::<Select>(b"voicebank_select\0")?;
            let active = *library.get::<Active>(b"voicebank_get_active_voice\0")?;
            let ready = *library.get::<Active>(b"voicebank_get_ready_mask\0")?;
            let worker_error = *library.get::<WorkerError>(b"voicebank_get_worker_error\0")?;
            let reset = *library.get::<Reset>(b"voicebank_reset\0")?;
            let process = *library.get::<Process>(b"voicebank_process\0")?;
            let counters = *library.get::<Counters>(b"voicebank_get_counters\0")?;
            let metrics = library
                .get::<Metrics>(b"voicebank_get_voice_metrics\0")
                .ok()
                .map(|x| *x);
            let delay =
                (*library.get::<Delay>(b"voicebank_scheduled_delay_for_host\0")?)(max_block as u32);
            anyhow::ensure!(
                delay == transport_delay(max_block) as u32,
                "Unexpected native queue delay: {delay}"
            );
            let mut err = [0 as c_char; 16384];
            let engine = create(path.as_ptr(), max_block as u32, err.as_mut_ptr(), err.len());
            let report = CStr::from_ptr(err.as_ptr()).to_string_lossy().into_owned();
            let verified = report
                .lines()
                .filter(|line| line.starts_with("ASSET_OK "))
                .count();
            diag.verified_assets
                .store(verified as u64, Ordering::Release);
            *diag.asset_report.lock().unwrap_or_else(|e| e.into_inner()) = report.clone();
            anyhow::ensure!(!engine.is_null(), "Native model load: {}", report);
            let ready_mask = ready(engine) & 0b11110;
            Ok(Self {
                _dll: library,
                engine,
                destroy,
                select,
                active,
                reset,
                process,
                counters,
                metrics,
                worker_error,
                delay,
                ready_mask,
            })
        }
    }
    #[cfg(not(windows))]
    fn load(_max_block: usize, _diag: &crate::diagnostics::Diagnostics) -> anyhow::Result<Self> {
        anyhow::bail!("Native GPU host requires Windows")
    }
}
impl Drop for Core {
    fn drop(&mut self) {
        unsafe { (self.destroy)(self.engine) }
    }
}
const MAX_TRANSPORT_DELAY: usize = 992;
fn transport_delay(max_block: usize) -> usize {
    match max_block {
        1..=256 => 736,
        257..=512 => 992,
        _ => 0,
    }
}
struct DryDelay {
    data: [[f32; MAX_TRANSPORT_DELAY]; 2],
    delay: usize,
    cursor: usize,
}
impl DryDelay {
    fn new(delay: usize) -> Self {
        Self {
            data: [[0.; MAX_TRANSPORT_DELAY]; 2],
            delay: delay.max(1),
            cursor: 0,
        }
    }
    fn reset(&mut self) {
        self.data = [[0.; MAX_TRANSPORT_DELAY]; 2];
        self.cursor = 0;
    }
    fn apply(&mut self, channels: &mut [&mut [f32]], write: bool) {
        let n = channels.iter().map(|c| c.len()).min().unwrap_or(0);
        for i in 0..n {
            for (ch, buffer) in channels.iter_mut().take(2).enumerate() {
                let x = buffer[i];
                let y = self.data[ch][self.cursor];
                self.data[ch][self.cursor] = x;
                if write {
                    buffer[i] = y;
                }
            }
            self.cursor = (self.cursor + 1) % self.delay;
        }
    }
}
// Remove a boundary discontinuity only when the output route changes.
// Steady original samples are not filtered, amplified or mixed with RVC.
const JOIN_SAMPLES: usize = 96;
#[derive(Default)]
struct OutputJoin {
    initialized: bool,
    converted: bool,
    last: [f32; 2],
    start: [f32; 2],
    remaining: usize,
}
impl OutputJoin {
    fn apply(&mut self, channels: &mut [&mut [f32]], converted: bool) {
        let n = channels.iter().map(|c| c.len()).min().unwrap_or(0);
        if n == 0 {
            return;
        }
        if self.initialized && self.converted != converted {
            for (ch, _) in channels.iter().take(2).enumerate() {
                self.start[ch] = if self.last[ch].is_finite() {
                    self.last[ch]
                } else {
                    0.0
                };
            }
            self.remaining = JOIN_SAMPLES;
        }
        self.converted = converted;
        self.initialized = true;
        let count = self.remaining.min(n);
        if count > 0 {
            for (ch, buffer) in channels.iter_mut().take(2).enumerate() {
                for (i, sample) in buffer[..count].iter_mut().enumerate() {
                    let weight = (self.remaining - 1 - i) as f32 / (JOIN_SAMPLES - 1) as f32;
                    *sample = self.start[ch] * weight + *sample * (1.0 - weight);
                }
            }
            self.remaining -= count;
        }
        for (ch, buffer) in channels.iter().take(2).enumerate() {
            self.last[ch] = buffer[n - 1];
        }
    }
}
struct Shared {
    core: AtomicPtr<Core>,
    stop: AtomicBool,
    delay: AtomicU32,
    faulted: AtomicU32,
    applied: Mutex<Option<PluginConfig>>,
}
pub struct PluginRuntime {
    shared: Arc<Shared>,
    worker: Option<JoinHandle<()>>,
    params: Arc<VcRvcParams>,
    output: Vec<f32>,
    rate: u32,
    mode: ProcessMode,
    last_slot: u32,
    dry: DryDelay,
    output_join: OutputJoin,
    supported: bool,
    pub latency_samples: u32,
}
impl PluginRuntime {
    #[allow(clippy::too_many_arguments)]
    pub fn start(
        params: Arc<VcRvcParams>,
        reload: Arc<AtomicBool>,
        loading: Arc<AtomicBool>,
        dirty: Arc<AtomicBool>,
        status: Arc<Mutex<PluginStatus>>,
        waker: &Arc<ReloadWaker>,
        rate: u32,
        max_block: usize,
        mode: ProcessMode,
        _applied: Option<PluginConfig>,
    ) -> Self {
        let supported =
            rate == 48000 && mode != ProcessMode::Offline && transport_delay(max_block) != 0;
        let latency = if supported {
            transport_delay(max_block) as u32
        } else {
            0
        };
        let shared = Arc::new(Shared {
            core: AtomicPtr::new(std::ptr::null_mut()),
            stop: AtomicBool::new(false),
            delay: AtomicU32::new(latency),
            faulted: AtomicU32::new(0),
            applied: Mutex::new(None),
        });
        let s = shared.clone();
        let p = params.clone();
        p.loaded_voice_mask.store(0, Ordering::Release);
        p.diagnostics.verified_assets.store(0, Ordering::Release);
        let thread_status = status.clone();
        let thread_loading = loading.clone();
        let worker=thread::Builder::new().name("voicebank-native-control".into()).spawn(move||{
            let mut owner:Option<Box<Core>>=None;
            let mut attempt=supported && !cfg!(test);
            let mut previous=[0u64;6];
            let mut previous_errors=[0u64;4];
            let mut last_metrics=[[0u64;5];4];let mut reported=[0u64;4];let mut report_at=std::time::Instant::now();let mut signal_at=std::time::Instant::now();
            if !supported{let reason=format!("Original only: requires 48 kHz realtime and host max block <=512; current rate={rate}, block={max_block}");*thread_status.lock().unwrap()=PluginStatus::new(reason.clone());*p.diagnostics.runtime_error.lock().unwrap()=Some(reason.clone());*p.model_message.lock().unwrap()=reason.clone();p.diagnostics.event("UNSUPPORTED_HOST",&reason);}
            while !s.stop.load(Ordering::Acquire){
                let requested=reload.swap(false,Ordering::AcqRel)|p.profile_reload_requested.swap(false,Ordering::AcqRel);
                if supported && (attempt||requested){
                    attempt=false;
                    if owner.is_none(){
                        thread_loading.store(true,Ordering::Release);
                        *thread_status.lock().unwrap()=PluginStatus::new("Loading four original checkpoints");
                        *p.model_message.lock().unwrap()="Loading four original checkpoints".into();
                        p.diagnostics.verified_assets.store(0,Ordering::Release);
                        p.diagnostics.asset_report.lock().unwrap().clear();
                        match Core::load(max_block,&p.diagnostics){
                            Ok(c)=>{
                                let mut c=Box::new(c);
                                s.delay.store(c.delay,Ordering::Release);
                                s.core.store(&mut *c,Ordering::Release);
                                let mask=c.ready_mask;
                                owner=Some(c);
                                p.loaded_voice_mask.store(mask,Ordering::Release);
                                *s.applied.lock().unwrap()=Some(p.settings.read().unwrap().clone());
                                *p.diagnostics.runtime_error.lock().unwrap()=None;
                                let message=format!("GPU inference probe passed: {}/4",mask.count_ones());
                                *thread_status.lock().unwrap()=PluginStatus::new(message.clone());
                                *p.model_message.lock().unwrap()=message.clone();
                                p.diagnostics.event("NATIVE_LOAD",&message);
                                dirty.store(false,Ordering::Release);
                            }
                            Err(e)=>{
                                let detail=format!("{e:#}");
                                *p.diagnostics.runtime_error.lock().unwrap()=Some(detail.clone());
                                *thread_status.lock().unwrap()=PluginStatus{summary:"Original only: native load failed".into(),detail:Some(detail.clone())};
                                *p.model_message.lock().unwrap()="Original only: native model load failed".into();
                                p.diagnostics.event("NATIVE_ERROR",&detail);
                            }
                        }
                        thread_loading.store(false,Ordering::Release);
                    }else{
                        // All four files are already SHA-256 checked and held in memory.
                        // Never free or swap a published engine while the audio callback uses it.
                        if s.faulted.swap(0,Ordering::AcqRel)!=0{
                            if let Some(c)=owner.as_ref(){
                                unsafe{(c.reset)(c.engine);(c.counters)(c.engine,previous.as_mut_ptr(),previous.len());}
                                p.loaded_voice_mask.store(c.ready_mask,Ordering::Release);
                            }
                            *p.diagnostics.runtime_error.lock().unwrap()=None;
                            *thread_status.lock().unwrap()=PluginStatus::new("Retry enabled; select a character");
                            *p.model_message.lock().unwrap()="Retry enabled; select a character".into();
                        }else{let message="Loaded models are retained; restart Wave Link after replacing missing or failed originals";*thread_status.lock().unwrap()=PluginStatus::new(message);*p.model_message.lock().unwrap()=message.into();}
                        thread_loading.store(false,Ordering::Release);
                    }
                }
                if let Some(c)=owner.as_ref(){
                    let mut v=[0u64;6];
                    if unsafe{(c.counters)(c.engine,v.as_mut_ptr(),v.len())}{
                        p.diagnostics.input_dropped.store(v[0],Ordering::Relaxed);
                        p.diagnostics.output_dropped.store(v[1],Ordering::Relaxed);
                        p.diagnostics.output_overruns.store(v[1],Ordering::Relaxed);
                        p.diagnostics.late_samples.store(v[3],Ordering::Relaxed);
                        p.diagnostics.worker_failures.store(v[4],Ordering::Relaxed);
                        p.diagnostics.discontinuities.store(v[5],Ordering::Relaxed);
                        p.diagnostics.output_missing.store(v[2],Ordering::Relaxed);
                        // Keep selected slot; missing audio is silence, not dry.
                        if v[2]>previous[2]||v[3]>previous[3]||v[4]>previous[4]||v[0]>previous[0]||v[1]>previous[1]{
                            let message=format!("Audio output fault: missing_samples={} late_samples={} worker_failures={} input_dropped={} output_dropped={}",v[2],v[3],v[4],v[0],v[1]);
                            *thread_status.lock().unwrap()=PluginStatus{summary:"Audio conversion incomplete".into(),detail:Some(message)};
                            *p.model_message.lock().unwrap()="Audio conversion incomplete; see diagnostics".into();
                        }
                        previous=v;
                    }
                }
                if let Some(c)=owner.as_ref(){
                    for (slot,seen) in previous_errors.iter_mut().enumerate(){
                        let mut err=[0 as c_char;4096];
                        let count=unsafe{(c.worker_error)(c.engine,slot as u32,err.as_mut_ptr(),err.len())};
                        if count>*seen{
                            let detail=unsafe{CStr::from_ptr(err.as_ptr())}.to_string_lossy();
                            let reason=format!("F{} GPU worker error count={count}: {detail}",slot+6);
                            *p.diagnostics.runtime_error.lock().unwrap()=Some(reason.clone());
                            p.diagnostics.event("NATIVE_WORKER_ERROR",&reason);
                            let bit=1u32<<(slot+1);
                            s.faulted.fetch_or(bit,Ordering::AcqRel);
                            p.loaded_voice_mask.fetch_and(!bit,Ordering::AcqRel);
                            *thread_status.lock().unwrap()=PluginStatus{summary:"Character inference failed".into(),detail:Some(reason)};
                            *p.model_message.lock().unwrap()=format!("F{} inference failed; other ready voices remain available",slot+6);
                            *seen=count;
                        }
                    }
                }
                if let Some(c)=owner.as_ref(){if let Some(metrics)=c.metrics{
                    for slot in 0..4{let mut v=[0u64;5];if unsafe{metrics(c.engine,slot as u32,v.as_mut_ptr(),v.len())}&&v[0]!=last_metrics[slot][0]{
                        p.diagnostics.chunks.fetch_add(v[0].saturating_sub(last_metrics[slot][0]),Ordering::Relaxed);
                        p.diagnostics.last_processing_us.store(v[1],Ordering::Relaxed);
                        p.diagnostics.last_switch_us.store(v[4],Ordering::Relaxed);
                        for (dst,value) in p.diagnostics.voice_metrics[slot].iter().zip(v){dst.store(value,Ordering::Relaxed);}
                        last_metrics[slot]=v;
                    }}
                    if report_at.elapsed()>=Duration::from_secs(1){for slot in 0..4{let v=last_metrics[slot];if v[0]!=reported[slot]{
                        p.diagnostics.event("NATIVE_VOICE_METRICS",&format!("F{} frames={} last_us={} max_us={} deadline_misses={} switch_compute_us={}",slot+6,v[0],v[1],v[2],v[3],v[4]));reported[slot]=v[0];
                    }}report_at=std::time::Instant::now();}
                }}
                if signal_at.elapsed()>=Duration::from_secs(1){p.diagnostics.event("SIGNAL_METRICS",&format!("input={} output={} late={} worker_failures={} discontinuities={} dry_checked={} dry_mismatch={} callback_max_us={} callback_over_budget={}",p.diagnostics.input_signal.snapshot(),p.diagnostics.output_signal.snapshot(),p.diagnostics.late_samples.load(Ordering::Relaxed),p.diagnostics.worker_failures.load(Ordering::Relaxed),p.diagnostics.discontinuities.load(Ordering::Relaxed),p.diagnostics.dry_checked.load(Ordering::Relaxed),p.diagnostics.dry_mismatch.load(Ordering::Relaxed),p.diagnostics.callback_max_us.load(Ordering::Relaxed),p.diagnostics.callback_over_budget.load(Ordering::Relaxed)));signal_at=std::time::Instant::now();}
                p.flush_profile();
                thread::park_timeout(Duration::from_millis(50));
            }
            s.core.store(std::ptr::null_mut(),Ordering::Release);
            drop(owner);
            p.loaded_voice_mask.store(0,Ordering::Release);
        }).ok();
        if let Some(t) = worker.as_ref() {
            *waker.thread.lock().unwrap() = Some(t.thread().clone());
        } else {
            *status.lock().unwrap() =
                PluginStatus::new("Native control thread failed; original only");
            loading.store(false, Ordering::Release);
        }
        Self {
            shared,
            worker,
            params,
            output: vec![0.; max_block],
            rate,
            mode,
            last_slot: 4,
            dry: DryDelay::new(latency as usize),
            output_join: OutputJoin::default(),
            supported,
            latency_samples: latency,
        }
    }
    pub fn reconfigure(&mut self, rate: u32, max_block: usize, mode: ProcessMode) -> bool {
        if rate != self.rate
            || mode != self.mode
            || transport_delay(max_block) != transport_delay(self.output.len())
        {
            return false;
        }
        self.output.resize(max_block, 0.);
        self.reset();
        true
    }
    pub fn applied_settings(&self) -> Option<PluginConfig> {
        self.shared.applied.lock().unwrap().clone()
    }
    pub(crate) fn realtime(&self) -> bool {
        self.mode != ProcessMode::Offline
    }
    pub(crate) fn converter_ready(&self) -> bool {
        !self.shared.core.load(Ordering::Acquire).is_null()
            && self.params.loaded_voice_mask.load(Ordering::Acquire) != 0
    }
    pub fn current_latency(&self) -> u32 {
        self.shared.delay.load(Ordering::Acquire)
    }
    pub fn tail_samples(&self) -> Option<u32> {
        self.converter_ready().then(|| self.current_latency())
    }
    pub fn reset(&mut self) {
        let p = self.shared.core.load(Ordering::Acquire);
        if !p.is_null() {
            unsafe {
                ((*p).reset)((*p).engine);
            }
        }
        self.last_slot = u32::MAX;
        self.dry.reset();
        self.output_join = OutputJoin::default();
    }
    pub fn prime_original(&mut self, channels: &mut [&mut [f32]]) {
        self.process_selected(channels, 0);
    }
    // One selection snapshot per callback; input is already dual mono.
    // Keep the independent reference delay fed on every block, even if the
    // native engine is not ready. Only replace it with successfully fetched audio.
    pub fn process_selected(&mut self, channels: &mut [&mut [f32]], requested: i32) {
        let slot = if (1..=4).contains(&requested)
            && self.converter_ready()
            && self.params.voice_loaded(requested)
        {
            (requested - 1) as u32
        } else {
            4
        };
        let fed = self.feed(channels, slot);
        if self.supported {
            self.dry.apply(channels, true);
        }
        let character_requested = (1..=4).contains(&requested);
        if character_requested {
            if slot < 4 && fed {
                for ch in channels.iter_mut() {
                    ch.copy_from_slice(&self.output[..ch.len()]);
                }
            } else {
                for ch in channels.iter_mut() {
                    ch.fill(0.0);
                }
                self.params.active_voice.store(-1, Ordering::Release);
            }
        } else {
            self.params.active_voice.store(0, Ordering::Release);
        }
        self.output_join.apply(channels, character_requested);
    }
    fn feed(&mut self, channels: &[&mut [f32]], slot: u32) -> bool {
        let ptr = self.shared.core.load(Ordering::Acquire);
        let Some(first) = channels.first() else {
            return false;
        };
        let n = first.len();
        if ptr.is_null() || n == 0 {
            return false;
        }
        // A malformed host block must use the delayed dry reference, not an
        // undelayed or partially overwritten buffer.
        if n > self.output.len() || channels.iter().any(|ch| ch.len() != n) {
            unsafe {
                let c = &*ptr;
                (c.reset)(c.engine);
            }
            self.last_slot = u32::MAX;
            return false;
        }
        let c = unsafe { &*ptr };
        if slot != self.last_slot {
            if !unsafe { (c.select)(c.engine, slot) } {
                // Do not skip a callback and desynchronize the native and
                // original timelines when a selection is rejected.
                unsafe {
                    (c.select)(c.engine, 4);
                    (c.process)(c.engine, first.as_ptr(), self.output.as_mut_ptr(), n);
                }
                self.last_slot = 4;
                self.params.active_voice.store(0, Ordering::Release);
                return false;
            }
            self.last_slot = slot;
            self.params
                .diagnostics
                .switch_count
                .fetch_add(1, Ordering::Relaxed);
        }
        unsafe {
            (c.process)(c.engine, first.as_ptr(), self.output.as_mut_ptr(), n);
        }
        let audible = unsafe { (c.active)(c.engine) };
        self.params.active_voice.store(
            if audible < 4 {
                audible as i32 + 1
            } else if audible == 4 {
                0
            } else {
                -1
            },
            Ordering::Release,
        );
        true
    }
}
#[cfg(test)]
mod tests {
    use super::*;
    #[test]
    fn original_is_bit_exact_after_delay_and_join_is_transition_only() {
        let input: Vec<f32> = (0..4096)
            .map(|i| ((i as f32) * 0.123).sin() * 0.4)
            .collect();
        let mut left = input.clone();
        let mut right: Vec<f32> = input.iter().map(|x| -*x).collect();
        let mut d = DryDelay::new(992);
        let mut j = OutputJoin::default();
        for i in (0..4096).step_by(512) {
            let mut channels = [&mut left[i..i + 512], &mut right[i..i + 512]];
            d.apply(&mut channels, true);
            j.apply(&mut channels, false);
        }
        assert_eq!(&left[992..], &input[..4096 - 992]);
        for (a, b) in right[992..].iter().zip(&input[..4096 - 992]) {
            assert_eq!(*a, -*b);
        }
        let mut j = OutputJoin::default();
        let mut wet = [0.5; 128];
        j.apply(&mut [&mut wet], true);
        let mut dry = [-0.25; 128];
        j.apply(&mut [&mut dry], false);
        assert_eq!(dry[0], 0.5);
        assert!(dry[95..].iter().all(|v| *v == -0.25));
        let mut next = [0.125; 128];
        j.apply(&mut [&mut next], false);
        assert_eq!(next, [0.125; 128]);
    }
    #[test]
    fn wave_link_512_transport_preserves_stereo() {
        assert_eq!(transport_delay(512), 992);
        assert_eq!(transport_delay(256), 736);
        assert_eq!(transport_delay(513), 0);
        let mut delay = DryDelay::new(transport_delay(512));
        let mut left = [0.25; 2048];
        let mut right = [-0.5; 2048];
        for i in (0..2048).step_by(512) {
            delay.apply(&mut [&mut left[i..i + 512], &mut right[i..i + 512]], true);
        }
        assert!(left[..992].iter().all(|&x| x == 0.));
        assert!(right[..992].iter().all(|&x| x == 0.));
        assert!(left[992..].iter().all(|&x| x == 0.25));
        assert!(right[992..].iter().all(|&x| x == -0.5));
    }
    #[test]
    fn dry_delay_preserves_stereo_across_callbacks() {
        let mut d = DryDelay::new(720);
        let mut left = vec![0.25; 1024];
        let mut right = vec![-0.5; 1024];
        for i in (0..1024).step_by(128) {
            d.apply(&mut [&mut left[i..i + 128], &mut right[i..i + 128]], true);
        }
        assert!(left[..720].iter().all(|&x| x == 0.));
        assert!(right[..720].iter().all(|&x| x == 0.));
        assert!(left[720..].iter().all(|&x| x == 0.25));
        assert!(right[720..].iter().all(|&x| x == -0.5));
    }
    #[test]
    fn dry_delay_history_is_kept_while_converting() {
        let mut d = DryDelay::new(720);
        let mut a = [0.75; 720];
        d.apply(&mut [&mut a], false);
        assert_eq!(a, [0.75; 720]);
        let mut b = [0.; 128];
        d.apply(&mut [&mut b], true);
        assert_eq!(b, [0.75; 128]);
        d.reset();
        d.apply(&mut [&mut b], true);
        assert_eq!(b, [0.; 128]);
    }
}
impl Drop for PluginRuntime {
    fn drop(&mut self) {
        self.shared.stop.store(true, Ordering::Release);
        if let Some(t) = self.worker.take() {
            t.thread().unpark();
            let _ = t.join();
        }
    }
}
