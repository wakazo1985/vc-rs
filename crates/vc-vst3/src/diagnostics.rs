//! Local diagnostic log and settings backup. Never performs I/O in process().
use crate::config::PluginConfig;
use std::{
    collections::VecDeque,
    fs::{self, OpenOptions},
    io::Write,
    path::{Path, PathBuf},
    sync::{
        atomic::{AtomicU64, Ordering},
        Mutex,
    },
    time::{SystemTime, UNIX_EPOCH},
};

static NEXT_ID: AtomicU64 = AtomicU64::new(1);
static PROFILE_LOCK: Mutex<()> = Mutex::new(());

fn timestamp_ms() -> u128 {
    SystemTime::now()
        .duration_since(UNIX_EPOCH)
        .unwrap_or_default()
        .as_millis()
}
// Resolve the bundle from the actual loaded module, never from the host's
// executable, working directory, or AppData. A flat VST3 uses its own directory.
fn storage_root(module_dir: &Path) -> PathBuf {
    if let Some(bundle) = module_dir.ancestors().find(|p| {
        p.extension()
            .is_some_and(|e| e.eq_ignore_ascii_case("vst3"))
    }) {
        bundle.to_path_buf()
    } else {
        module_dir.to_path_buf()
    }
}
pub(crate) fn local_dir() -> Option<PathBuf> {
    #[cfg(windows)]
    {
        crate::dll_path::plugin_dir().map(|dir| storage_root(&dir))
    }
    #[cfg(not(windows))]
    {
        None
    }
}
pub(crate) fn profile_path() -> Option<PathBuf> {
    local_dir().map(|p| p.join("settings.toml"))
}

fn save_to(path: &Path, config: &PluginConfig) -> anyhow::Result<()> {
    let _guard = PROFILE_LOCK.lock().unwrap_or_else(|e| e.into_inner());
    let parent = path
        .parent()
        .ok_or_else(|| anyhow::anyhow!("Profile has no parent"))?;
    fs::create_dir_all(parent)?;
    let text = toml::to_string_pretty(config)?;
    let temp = parent.join(format!(
        "settings-{}-{}.tmp",
        std::process::id(),
        NEXT_ID.fetch_add(1, Ordering::Relaxed)
    ));
    let result = (|| -> anyhow::Result<()> {
        let mut file = OpenOptions::new()
            .write(true)
            .create_new(true)
            .open(&temp)?;
        file.write_all(text.as_bytes())?;
        file.sync_all()?;
        drop(file);
        fs::rename(&temp, path)?;
        Ok(())
    })();
    if result.is_err() {
        let _ = fs::remove_file(&temp);
    }
    result
}
pub(crate) fn save_profile(config: &PluginConfig) -> anyhow::Result<()> {
    let path = profile_path().ok_or_else(|| anyhow::anyhow!("VST3 folder unavailable"))?;
    save_to(&path, config)
}
pub(crate) fn load_profile() -> anyhow::Result<PluginConfig> {
    let path = profile_path().ok_or_else(|| anyhow::anyhow!("VST3 folder unavailable"))?;
    let config: PluginConfig = toml::from_str(&fs::read_to_string(path)?)?;
    config.validate()?;
    Ok(config)
}

#[derive(Default)]
pub(crate) struct SignalMetrics {
    blocks: AtomicU64,
    rms_bits: AtomicU64,
    peak_bits: AtomicU64,
    clipped: AtomicU64,
    nonfinite: AtomicU64,
}
impl SignalMetrics {
    // No allocation, locks, I/O, or captured audio in the host callback.
    pub(crate) fn observe(&self, channels: &[&mut [f32]]) {
        let (mut sum, mut peak, mut count, mut clipped, mut bad) =
            (0.0f64, 0.0f32, 0u64, 0u64, 0u64);
        for channel in channels {
            for &x in channel.iter() {
                if !x.is_finite() {
                    bad += 1;
                    continue;
                }
                peak = peak.max(x.abs());
                sum += f64::from(x) * f64::from(x);
                count += 1;
                clipped += u64::from(x.abs() >= 1.0);
            }
        }
        let rms = (sum / count.max(1) as f64).sqrt() as f32;
        self.rms_bits
            .store(u64::from(rms.to_bits()), Ordering::Relaxed);
        self.peak_bits
            .store(u64::from(peak.to_bits()), Ordering::Relaxed);
        self.clipped.fetch_add(clipped, Ordering::Relaxed);
        self.nonfinite.fetch_add(bad, Ordering::Relaxed);
        self.blocks.fetch_add(1, Ordering::Relaxed);
    }
    pub(crate) fn snapshot(&self) -> serde_json::Value {
        let blocks = self.blocks.load(Ordering::Relaxed);
        serde_json::json!({
            "blocks": blocks,
            "rms": (blocks>0).then(|| f32::from_bits(self.rms_bits.load(Ordering::Relaxed) as u32)),
            "peak": (blocks>0).then(|| f32::from_bits(self.peak_bits.load(Ordering::Relaxed) as u32)),
            "clipped": self.clipped.load(Ordering::Relaxed),
            "nonfinite": self.nonfinite.load(Ordering::Relaxed)
        })
    }
}
// Independent reference FIFO for exact dry-output verification. Never changes audio.
#[cfg(feature = "native-voicebank")]
pub(crate) struct DryAudit {
    history: [[f32; 2400]; 2],
    expected: [[f32; 512]; 2],
    cursor: usize,
    delay: usize,
    previous_dry: bool,
    valid: bool,
}
#[cfg(feature = "native-voicebank")]
impl Default for DryAudit {
    fn default() -> Self {
        Self {
            history: [[0.; 2400]; 2],
            expected: [[0.; 512]; 2],
            cursor: 0,
            delay: 0,
            previous_dry: false,
            valid: false,
        }
    }
}
#[cfg(feature = "native-voicebank")]
impl DryAudit {
    pub(crate) fn capture(&mut self, channels: &[&mut [f32]], delay: usize) {
        if self.delay != delay {
            *self = Self::default();
            self.delay = delay;
        }
        self.valid = delay <= 2400
            && !channels.is_empty()
            && channels.len() <= 2
            && channels
                .iter()
                .all(|c| c.len() <= 512 && c.len() == channels[0].len());
        if !self.valid {
            self.previous_dry = false;
            return;
        }
        for i in 0..channels[0].len() {
            for (ch, buffer) in channels.iter().enumerate() {
                let x = buffer[i];
                self.expected[ch][i] = if delay == 0 {
                    x
                } else {
                    self.history[ch][self.cursor]
                };
                self.history[ch][self.cursor] = x;
            }
            if delay != 0 {
                self.cursor = (self.cursor + 1) % delay;
            }
        }
    }
    pub(crate) fn compare(&mut self, channels: &[&mut [f32]], dry: bool, diag: &Diagnostics) {
        if self.valid && dry && self.previous_dry {
            let mut total = 0u64;
            let mut different = 0u64;
            for (ch, buffer) in channels.iter().enumerate() {
                for (i, &x) in buffer.iter().enumerate() {
                    total += 1;
                    different += u64::from(x.to_bits() != self.expected[ch][i].to_bits());
                }
            }
            diag.dry_checked.fetch_add(total, Ordering::Relaxed);
            diag.dry_mismatch.fetch_add(different, Ordering::Relaxed);
        }
        self.previous_dry = self.valid && dry;
    }
}
pub(crate) struct Diagnostics {
    path: Option<PathBuf>,
    file_guard: Mutex<()>,
    last_error: Mutex<Option<String>>,
    profile_error: Mutex<Option<String>>,
    pub runtime_error: Mutex<Option<String>>,
    recent: Mutex<VecDeque<String>>,
    pub host_max_block: AtomicU64,
    pub dry_checked: AtomicU64,
    pub dry_mismatch: AtomicU64,
    pub callback_max_us: AtomicU64,
    pub callback_over_budget: AtomicU64,
    pub http_status: AtomicU64,
    pub verified_assets: AtomicU64,
    pub asset_report: Mutex<String>,
    pub worker_failures: AtomicU64,
    pub discontinuities: AtomicU64,
    pub late_samples: AtomicU64,
    pub output_overruns: AtomicU64,
    pub voice_metrics: [[AtomicU64; 5]; 4],
    pub input_signal: SignalMetrics,
    pub output_signal: SignalMetrics,
    pub host_latency_samples: AtomicU64,
    pub host_sample_rate: AtomicU64,
    pub last_switch_us: AtomicU64,
    pub switch_count: AtomicU64,
    pub input_dropped: AtomicU64,
    pub output_missing: AtomicU64,
    pub output_dropped: AtomicU64,
    pub chunks: AtomicU64,
    pub last_processing_us: AtomicU64,
    pub last_input_rms_bits: AtomicU64,
    pub last_output_rms_bits: AtomicU64,
}
impl Default for Diagnostics {
    fn default() -> Self {
        let path = local_dir().map(|dir| {
            dir.join("logs").join(format!(
                "voicebank-{}-{}-{}.log",
                timestamp_ms(),
                std::process::id(),
                NEXT_ID.fetch_add(1, Ordering::Relaxed)
            ))
        });
        Self {
            path,
            file_guard: Mutex::new(()),
            last_error: Mutex::new(None),
            profile_error: Mutex::new(None),
            runtime_error: Mutex::new(None),
            recent: Mutex::new(VecDeque::with_capacity(128)),
            host_max_block: AtomicU64::new(0),
            dry_checked: AtomicU64::new(0),
            dry_mismatch: AtomicU64::new(0),
            callback_max_us: AtomicU64::new(0),
            callback_over_budget: AtomicU64::new(0),
            http_status: AtomicU64::new(0),
            verified_assets: AtomicU64::new(0),
            asset_report: Mutex::new(String::new()),
            worker_failures: AtomicU64::new(0),
            discontinuities: AtomicU64::new(0),
            late_samples: AtomicU64::new(0),
            output_overruns: AtomicU64::new(0),
            voice_metrics: std::array::from_fn(|_| std::array::from_fn(|_| AtomicU64::new(0))),
            input_signal: SignalMetrics::default(),
            output_signal: SignalMetrics::default(),
            host_latency_samples: AtomicU64::new(0),
            host_sample_rate: AtomicU64::new(0),
            last_switch_us: AtomicU64::new(0),
            switch_count: AtomicU64::new(0),
            input_dropped: AtomicU64::new(0),
            output_missing: AtomicU64::new(0),
            output_dropped: AtomicU64::new(0),
            chunks: AtomicU64::new(0),
            last_processing_us: AtomicU64::new(0),
            last_input_rms_bits: AtomicU64::new(0),
            last_output_rms_bits: AtomicU64::new(0),
        }
    }
}
impl Diagnostics {
    pub(crate) fn path(&self) -> String {
        self.path
            .as_ref()
            .map(|p| p.display().to_string())
            .unwrap_or_else(|| "Unavailable".into())
    }
    pub(crate) fn error(&self) -> Option<String> {
        self.last_error
            .lock()
            .unwrap_or_else(|e| e.into_inner())
            .clone()
    }
    pub(crate) fn profile_error(&self) -> Option<String> {
        self.profile_error
            .lock()
            .unwrap_or_else(|e| e.into_inner())
            .clone()
    }
    pub(crate) fn set_profile_error(&self, error: Option<String>) {
        *self.profile_error.lock().unwrap_or_else(|e| e.into_inner()) = error;
    }
    /// Worker/UI/control thread only. Rotate at 8 MiB, retaining one previous file.
    pub(crate) fn event(&self, category: &str, detail: &str) {
        {
            let mut recent = self.recent.lock().unwrap_or_else(|e| e.into_inner());
            if recent.len() >= 128 {
                recent.pop_front();
            }
            recent.push_back(format!("{}\t{}\t{}", timestamp_ms(), category, detail));
        }
        if matches!(
            category,
            "ERROR" | "VOICE_LOAD_ERROR" | "INDEX_ERROR" | "GPU_MEMORY_UNAVAILABLE"
        ) {
            *self.runtime_error.lock().unwrap_or_else(|e| e.into_inner()) =
                Some(format!("{category}: {detail}"));
        }
        if cfg!(test) {
            return;
        }
        let _guard = self.file_guard.lock().unwrap_or_else(|e| e.into_inner());
        let result = (|| -> anyhow::Result<()> {
            let path = self
                .path
                .as_ref()
                .ok_or_else(|| anyhow::anyhow!("Log directory unavailable"))?;
            fs::create_dir_all(
                path.parent()
                    .ok_or_else(|| anyhow::anyhow!("Invalid log path"))?,
            )?;
            if fs::metadata(path).map(|m| m.len()).unwrap_or(0) >= 8 * 1024 * 1024 {
                let previous = path.with_extension("previous.log");
                fs::rename(path, previous)?;
            }
            let mut file = OpenOptions::new().create(true).append(true).open(path)?;
            writeln!(
                file,
                "{}\t{}\t{}",
                timestamp_ms(),
                category,
                detail.replace('\n', "\\n").replace('\r', "\\r")
            )?;
            Ok(())
        })();
        *self.last_error.lock().unwrap_or_else(|e| e.into_inner()) =
            result.err().map(|e| format!("{e:#}"));
    }
    pub(crate) fn recent_text(&self) -> String {
        self.recent
            .lock()
            .unwrap_or_else(|e| e.into_inner())
            .iter()
            .cloned()
            .collect::<Vec<_>>()
            .join("\n")
    }
    pub(crate) fn counters(&self) -> String {
        format!("chunks={} input_dropped={} output_missing={} output_dropped={} processing_ms={:.2} input_rms={:.6} output_rms={:.6}",
            self.chunks.load(Ordering::Relaxed), self.input_dropped.load(Ordering::Relaxed),
            self.output_missing.load(Ordering::Relaxed), self.output_dropped.load(Ordering::Relaxed),
            self.last_processing_us.load(Ordering::Relaxed) as f64 / 1000.0,
            f32::from_bits(self.last_input_rms_bits.load(Ordering::Relaxed) as u32),
            f32::from_bits(self.last_output_rms_bits.load(Ordering::Relaxed) as u32))
    }
    pub(crate) fn record_chunk(&self, stats: &vc_core::model_rvc::ChunkStats) {
        self.chunks.fetch_add(1, Ordering::Relaxed);
        self.last_processing_us.store(
            stats.processing_time.as_micros().min(u64::MAX as u128) as u64,
            Ordering::Relaxed,
        );
        self.last_input_rms_bits
            .store(stats.input_rms.to_bits() as u64, Ordering::Relaxed);
        self.last_output_rms_bits
            .store(stats.output_rms.to_bits() as u64, Ordering::Relaxed);
    }
}
#[cfg(test)]
mod tests {
    use super::*;
    #[cfg(feature = "native-voicebank")]
    #[test]
    fn dry_audit_detects_sample_changes_after_delay() {
        let diag = Diagnostics::default();
        let mut audit = DryAudit::default();
        let mut a = [0.1; 512];
        audit.capture(&[&mut a], 0);
        audit.compare(&[&mut a], true, &diag);
        audit.capture(&[&mut a], 0);
        a[200] = 0.2;
        audit.compare(&[&mut a], true, &diag);
        assert_eq!(diag.dry_checked.load(Ordering::Relaxed), 512);
        assert_eq!(diag.dry_mismatch.load(Ordering::Relaxed), 1);
    }
    #[test]
    fn signal_metrics_count_invalid_and_clipped_samples() {
        let m = SignalMetrics::default();
        let mut samples = [0.0, 0.5, -1.0, f32::NAN];
        m.observe(&[&mut samples]);
        let s = m.snapshot();
        assert_eq!(s["clipped"], 1);
        assert_eq!(s["nonfinite"], 1);
        assert_eq!(s["peak"], 1.0);
        assert_eq!(s["blocks"], 1);
    }
    #[test]
    fn bundle_storage_root_and_flat_vst3_folder() {
        let bundle = PathBuf::from("plugins/vc-vst3.vst3");
        assert_eq!(
            storage_root(&bundle.join("Contents").join("x86_64-win")),
            bundle
        );
        let flat = PathBuf::from("plugins");
        assert_eq!(storage_root(&flat), flat);
    }
    #[test]
    fn local_profile_roundtrip_and_replacement() {
        let dir = std::env::temp_dir().join(format!(
            "voicebank-profile-test-{}-{}",
            std::process::id(),
            NEXT_ID.fetch_add(1, Ordering::Relaxed)
        ));
        let path = dir.join("settings.toml");
        let mut config = PluginConfig::default();
        config.voice_slots[1].model = PathBuf::from("C:/voices/girl.onnx");
        config.hotkeys.bindings[0].key = 0x41;
        config.hotkeys.bindings[0].modifiers = 1;
        config.startup_voice = 2;
        save_to(&path, &config).unwrap();
        let decoded: PluginConfig = toml::from_str(&fs::read_to_string(&path).unwrap()).unwrap();
        assert_eq!(decoded, config);
        config.startup_voice = 0;
        save_to(&path, &config).unwrap();
        let decoded: PluginConfig = toml::from_str(&fs::read_to_string(&path).unwrap()).unwrap();
        assert_eq!(decoded, config);
        assert_eq!(fs::read_dir(&dir).unwrap().count(), 1);
        let _ = fs::remove_dir_all(dir);
    }
}
