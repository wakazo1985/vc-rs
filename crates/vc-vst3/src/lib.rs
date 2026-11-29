//! VST3 plugin front-end for the vc-rs RVC pipeline.
//!
//! The plugin reuses `vc_core` (the same RVC pipeline the CLI drives) and feeds
//! it from the host's `process()` callback instead of driving an audio device
//! directly. Heavy work runs on a worker thread; see [`runtime`] for the
//! realtime bridge.

use std::num::NonZeroU32;
use std::sync::atomic::{AtomicBool, Ordering};
use std::sync::{Arc, Mutex};

use nice_plug::prelude::*;

mod config;
mod diagnostics;
mod dll_path;
mod echo;
mod editor;
mod hotkeys;
#[cfg(windows)]
mod http_control;
mod managed_models;
mod params;
#[cfg(not(feature = "native-voicebank"))]
mod runtime;
#[cfg(feature = "native-voicebank")]
#[path = "native_runtime.rs"]
mod runtime;
mod voice_bank;

// Share the standalone GUI's test-only renderer to exercise both real editors
// with the same Vulkan setup, without changing shipped plugin dependencies.
#[cfg(all(test, feature = "ui-snapshots"))]
#[path = "../../vc-gui/src/onboarding/texture_to_image.rs"]
mod texture_to_image;
#[cfg(all(test, feature = "ui-snapshots"))]
#[path = "../../vc-gui/src/onboarding/ui_renderer.rs"]
mod ui_renderer;

pub use editor::embedders::EmbedderJob;

use config::PluginConfig;
use params::VcRvcParams;
use runtime::{PluginRuntime, PluginStatus, ReloadWaker};

#[cfg(not(feature = "native-voicebank"))]
pub(crate) mod plugin_identity {
    #[cfg(feature = "tensorrt")]
    pub const NAME: &str = "VC-RS RVC (TensorRT)";
    #[cfg(feature = "tensorrt")]
    pub const VST3_CLASS_ID: [u8; 16] = *b"VcRsRvcTensorTRT";

    #[cfg(all(not(feature = "tensorrt"), feature = "windowsml"))]
    pub const NAME: &str = "VC-RS RVC (Windows ML)";
    #[cfg(all(not(feature = "tensorrt"), feature = "windowsml"))]
    pub const VST3_CLASS_ID: [u8; 16] = *b"VcRsRvcWinMLPlug";

    #[cfg(all(
        not(feature = "tensorrt"),
        not(feature = "windowsml"),
        feature = "cuda"
    ))]
    pub const NAME: &str = "VC-RS RVC (CUDA)";
    #[cfg(all(
        not(feature = "tensorrt"),
        not(feature = "windowsml"),
        feature = "cuda"
    ))]
    pub const VST3_CLASS_ID: [u8; 16] = *b"VcRsRvcCudaDev01";

    #[cfg(not(any(feature = "tensorrt", feature = "windowsml", feature = "cuda")))]
    pub const NAME: &str = "VC-RS RVC";
    #[cfg(not(any(feature = "tensorrt", feature = "windowsml", feature = "cuda")))]
    pub const VST3_CLASS_ID: [u8; 16] = *b"VcRsRvcVoiceConv";
}

#[cfg(feature = "native-voicebank")]
pub(crate) mod plugin_identity {
    pub const NAME: &str = "VoiceBank (Native RVC)";
    pub const VST3_CLASS_ID: [u8; 16] = *b"VcRsRvcTensorTRT";
}

pub struct VcRvcPlugin {
    params: Arc<VcRvcParams>,
    runtime: Option<PluginRuntime>,
    echo: Option<echo::HoldEcho>,
    #[cfg(feature = "native-voicebank")]
    dry_audit: diagnostics::DryAudit,
    #[cfg(windows)]
    hotkeys: Option<hotkeys::HotkeyWorker>,
    #[cfg(windows)]
    http_control: Option<http_control::HttpControl>,
    was_original: bool,
    last_host_latency: Option<u32>,
    /// GUI → worker: request a pipeline rebuild from the current settings.
    reload: Arc<AtomicBool>,
    /// GUI/worker handshake: disables duplicate reload requests while loading.
    loading: Arc<AtomicBool>,
    /// GUI sets on edit, worker clears on apply: drives the "unapplied" hint.
    dirty: Arc<AtomicBool>,
    /// worker → GUI: short status plus optional expandable error detail.
    status: Arc<Mutex<PluginStatus>>,
    /// Editor → worker: wakes the parked worker when a reload is submitted, so a
    /// Load / Reload applies immediately even while the host is idle.
    reload_waker: Arc<ReloadWaker>,
    /// Successful explicit Load survives host deactivate/reinitialize, but is
    /// never persisted or inferred merely from a restored project's model paths.
    applied_settings: Option<PluginConfig>,
    config_seed_checked: bool,
    /// Plugin and editor share ownership, but picker threads never own this
    /// tracker: its final host-side drop joins them before DLL unload.
    model_pickers: Arc<editor::pickers::ModelPickers>,
}

impl Default for VcRvcPlugin {
    fn default() -> Self {
        Self {
            params: Arc::new(VcRvcParams::default()),
            runtime: None,
            echo: None,
            #[cfg(feature = "native-voicebank")]
            dry_audit: diagnostics::DryAudit::default(),
            #[cfg(windows)]
            hotkeys: None,
            #[cfg(windows)]
            http_control: None,
            was_original: false,
            last_host_latency: None,
            reload: Arc::new(AtomicBool::new(false)),
            loading: Arc::new(AtomicBool::new(false)),
            dirty: Arc::new(AtomicBool::new(false)),
            status: Arc::new(Mutex::new(PluginStatus::new("idle"))),
            reload_waker: Arc::new(ReloadWaker::default()),
            applied_settings: None,
            config_seed_checked: false,
            model_pickers: Arc::new(editor::pickers::ModelPickers::default()),
        }
    }
}

impl VcRvcPlugin {
    fn seed_settings(&mut self, discover: impl FnOnce() -> PluginConfig) {
        if !self.config_seed_checked {
            self.config_seed_checked = true;
            if self.runtime.is_none()
                && self.applied_settings.is_none()
                && self.params.settings.seed_if_pristine(discover)
            {
                let selected = self.params.settings.read().unwrap().startup_voice;
                self.params.set_selected_voice(selected);
                self.params.save_requested.store(false, Ordering::Release);
            }
        }
    }
}

#[cfg(feature = "native-voicebank")]
fn mono_mic(channels: &mut [&mut [f32]]) {
    let [left, right] = channels else {
        return;
    };
    for (l, r) in left.iter_mut().zip(right.iter_mut()) {
        let x = if l.to_bits() == r.to_bits() {
            *l
        } else {
            *l * 0.5 + *r * 0.5
        };
        *l = x;
        *r = x;
    }
}
#[cfg(all(test, feature = "native-voicebank"))]
mod native_mic_tests {
    use super::*;
    #[test]
    fn stereo_input_becomes_identical_mono() {
        let mut l = [0.5, 0.25, -0.5];
        let mut r = [-0.5, 0.25, 0.0];
        mono_mic(&mut [&mut l, &mut r]);
        assert_eq!(l, [0.0, 0.25, -0.25]);
        assert_eq!(l, r);
        mono_mic(&mut [&mut l]);
        assert_eq!(l, r);
    }
    #[test]
    fn startup_resets_live_voice_and_echo_even_after_saved_selection() {
        let p = VcRvcParams::default();
        p.set_selected_voice(3);
        p.set_selected_voice(2);
        p.echo_held.store(true, Ordering::Release);
        p.echo_hotkey.store(true, Ordering::Release);
        p.reset_startup_voice();
        assert_eq!(p.selected_voice(), 0);
        assert!(!p.echo_held.load(Ordering::Acquire));
        assert!(!p.echo_hotkey.load(Ordering::Acquire));
    }
}
impl Plugin for VcRvcPlugin {
    const NAME: &'static str = plugin_identity::NAME;
    const VENDOR: &'static str = "vc-rs";
    const URL: &'static str = "https://github.com/shirohata/vc-rs";
    const EMAIL: &'static str = "noreply@vc-rs.invalid";
    const VERSION: &'static str = env!("CARGO_PKG_VERSION");

    // Stereo is the default layout; mono is offered as a fallback. The host uses
    // the first layout as the default. The pipeline is mono internally, so stereo
    // input is downmixed and the converted mono is fanned out to all channels.
    //
    // NOTE: a mono-first default makes Element terminate when the plugin is added
    // to a (stereo) track — the Rust code loads and processes fine (verified by
    // trace: default -> editor -> initialize -> process all succeed, no panic),
    // but Element bails after the first process block. Keep stereo first.
    const AUDIO_IO_LAYOUTS: &'static [AudioIOLayout] = &[
        AudioIOLayout {
            main_input_channels: NonZeroU32::new(2),
            main_output_channels: NonZeroU32::new(2),
            ..AudioIOLayout::const_default()
        },
        AudioIOLayout {
            main_input_channels: NonZeroU32::new(1),
            main_output_channels: NonZeroU32::new(1),
            ..AudioIOLayout::const_default()
        },
    ];

    type SysExMessage = ();
    type BackgroundTask = EmbedderJob;

    fn task_executor(&mut self) -> TaskExecutor<Self> {
        Box::new(EmbedderJob::run)
    }

    fn params(&self) -> Arc<dyn Params> {
        self.params.clone()
    }

    fn editor(&mut self, async_executor: AsyncExecutor<Self>) -> Option<Box<dyn Editor>> {
        editor::create(
            self.params.clone(),
            self.reload.clone(),
            self.loading.clone(),
            self.dirty.clone(),
            self.status.clone(),
            self.reload_waker.clone(),
            self.model_pickers.clone(),
            async_executor,
        )
    }

    fn initialize(
        &mut self,
        _audio_io_layout: &AudioIOLayout,
        buffer_config: &BufferConfig,
        context: &mut impl InitContext<Self>,
    ) -> bool {
        // Let bundled provider/CUDA/cuDNN DLLs load from beside the plugin
        // before any ONNX Runtime session is created on the worker thread.
        dll_path::add_plugin_dir_to_dll_search_path();

        // Only untouched fresh instances consult the optional seed, once. A
        // saved project can intentionally contain empty or partial model paths.
        self.seed_settings(PluginConfig::discover);
        #[cfg(feature = "native-voicebank")]
        if self.runtime.is_none() {
            self.params.reset_startup_voice();
            self.params
                .diagnostics
                .event("STARTUP_VOICE", "Original; echo off");
        }
        self.params.diagnostics.event(
            "INITIALIZE",
            &format!(
                "version={} rate={} max_block={} mode={:?}",
                env!("CARGO_PKG_VERSION"),
                buffer_config.sample_rate,
                buffer_config.max_buffer_size,
                buffer_config.process_mode
            ),
        );
        #[cfg(windows)]
        {
            if buffer_config.process_mode == ProcessMode::Offline {
                self.hotkeys = None;
                self.http_control = None;
            } else if self.hotkeys.is_none() {
                match hotkeys::HotkeyWorker::start(self.params.clone(), self.reload_waker.clone()) {
                    Ok(worker) => self.hotkeys = Some(worker),
                    Err(error) => {
                        self.params
                            .diagnostics
                            .event("ERROR", &format!("Shortcut thread start: {error}"));
                        nice_plug::nice_error!("voicebank: shortcut thread start failed: {error}");
                    }
                }
            }
        }

        #[cfg(windows)]
        if !cfg!(test)
            && buffer_config.process_mode != ProcessMode::Offline
            && self.http_control.is_none()
        {
            match http_control::HttpControl::start(self.params.clone(), self.reload_waker.clone()) {
                Ok(control) => {
                    self.http_control = Some(control);
                    self.params
                        .diagnostics
                        .http_status
                        .store(1, Ordering::Release);
                }
                Err(error) => {
                    self.params
                        .diagnostics
                        .http_status
                        .store(2, Ordering::Release);
                    self.params
                        .diagnostics
                        .event("HTTP_ERROR", &format!("127.0.0.1:18765: {error}"));
                }
            }
        }
        let sample_rate = buffer_config.sample_rate.round() as u32;
        self.params
            .diagnostics
            .host_sample_rate
            .store(sample_rate as u64, Ordering::Relaxed);
        let max_block = buffer_config.max_buffer_size as usize;
        self.params
            .diagnostics
            .host_max_block
            .store(max_block as u64, Ordering::Relaxed);
        self.echo = Some(echo::HoldEcho::new(sample_rate));
        #[cfg(feature = "native-voicebank")]
        {
            self.dry_audit = diagnostics::DryAudit::default();
        }
        self.was_original = self.params.selected_voice() == 0;
        #[cfg(feature = "native-voicebank")]
        {
            self.was_original = true;
        }
        self.last_host_latency = None;
        if let Some(runtime) = self.runtime.as_mut() {
            if runtime.reconfigure(sample_rate, max_block, buffer_config.process_mode) {
                let latency = if cfg!(feature = "native-voicebank") || !self.was_original {
                    runtime.current_latency()
                } else {
                    0
                };
                context.set_latency_samples(latency);
                self.last_host_latency = Some(latency);
                return true;
            }
        }
        // Fixed inference profiles require a new pipeline after rate changes.
        // Reuse only the last successfully applied snapshot, preserving staged
        // editor changes and the explicit Load boundary for fresh/restored hosts.
        let applied_settings = match self.runtime.as_ref() {
            Some(runtime) => runtime.applied_settings(),
            None => self.applied_settings.take(),
        };
        self.runtime = None;
        let runtime = PluginRuntime::start(
            self.params.clone(),
            self.reload.clone(),
            self.loading.clone(),
            self.dirty.clone(),
            self.status.clone(),
            &self.reload_waker,
            sample_rate,
            max_block,
            buffer_config.process_mode,
            applied_settings,
        );
        let latency = if cfg!(feature = "native-voicebank") || !self.was_original {
            runtime.latency_samples
        } else {
            0
        };
        context.set_latency_samples(latency);
        self.last_host_latency = Some(latency);
        self.runtime = Some(runtime);
        true
    }

    fn process(
        &mut self,
        buffer: &mut Buffer,
        _aux: &mut AuxiliaryBuffers,
        context: &mut impl ProcessContext<Self>,
    ) -> ProcessStatus {
        #[cfg(feature = "native-voicebank")]
        let callback_start = std::time::Instant::now();
        #[cfg(feature = "native-voicebank")]
        let audit_delay = self
            .runtime
            .as_ref()
            .map_or(0, PluginRuntime::current_latency) as usize;

        if !cfg!(test) {
            self.params.audio_seen.store(true, Ordering::Release);
        }
        if cfg!(feature = "native-voicebank") {
            self.params
                .diagnostics
                .input_signal
                .observe(buffer.as_slice());
        }
        #[cfg(feature = "native-voicebank")]
        {
            mono_mic(buffer.as_slice());
            self.dry_audit.capture(buffer.as_slice(), audit_delay);
        }
        let requested = self.params.selected_voice();
        let fallback = !cfg!(feature = "native-voicebank")
            && self.runtime.as_ref().is_some_and(|r| {
                (!r.converter_ready() || !self.params.voice_loaded(requested)) && r.realtime()
            });
        // Native character requests must never implicitly route original audio.
        let original = requested == 0 || fallback;
        if original != self.was_original {
            #[cfg(not(feature = "native-voicebank"))]
            if let Some(runtime) = self.runtime.as_mut() {
                runtime.reset();
            }
            #[cfg(not(feature = "native-voicebank"))]
            if let Some(echo) = self.echo.as_mut() {
                echo.clear();
            }
            self.was_original = original;
        }
        let latency = if original {
            // Native microphone channels are already normalized to dual mono.
            // Do not gate, resample, infer or apply RVC gain to original audio.
            #[cfg(feature = "native-voicebank")]
            if let Some(runtime) = self.runtime.as_mut() {
                runtime.prime_original(buffer.as_slice());
            }
            if cfg!(feature = "native-voicebank") {
                self.runtime
                    .as_ref()
                    .map_or(0, PluginRuntime::current_latency)
            } else {
                0
            }
        } else if let Some(runtime) = self.runtime.as_mut() {
            // Keep consuming and enqueueing audio during a loaded-to-loaded
            // switch. The worker owns the chunk boundary; flushing here loses
            // microphone input and forces a gap on every selection.
            #[cfg(feature = "native-voicebank")]
            runtime.process_selected(buffer.as_slice(), requested);
            #[cfg(not(feature = "native-voicebank"))]
            runtime.process_block(buffer.as_slice());
            runtime.current_latency()
        } else {
            for channel in buffer.as_slice() {
                channel.fill(0.0);
            }
            #[cfg(feature = "native-voicebank")]
            self.params.active_voice.store(-1, Ordering::Release);
            0
        };
        self.params
            .diagnostics
            .host_latency_samples
            .store(latency as u64, Ordering::Relaxed);
        if self.last_host_latency != Some(latency) {
            context.set_latency_samples(latency);
            self.last_host_latency = Some(latency);
        }
        let echo_held = self.params.echo_held.load(Ordering::Acquire)
            || self.params.echo_hotkey.load(Ordering::Acquire);
        if let Some(echo) = self.echo.as_mut() {
            echo.process(buffer.as_slice(), echo_held);
        }
        if cfg!(feature = "native-voicebank") {
            self.params
                .diagnostics
                .output_signal
                .observe(buffer.as_slice());
        }
        #[cfg(feature = "native-voicebank")]
        {
            let d = &self.params.diagnostics;
            self.dry_audit
                .compare(buffer.as_slice(), original && !echo_held, d);
            let elapsed = callback_start.elapsed().as_micros() as u64;
            d.callback_max_us.fetch_max(elapsed, Ordering::Relaxed);
            let rate = d.host_sample_rate.load(Ordering::Relaxed);
            let samples = buffer.as_slice().first().map_or(0, |c| c.len()) as u64;
            if rate > 0 && samples > 0 && elapsed * rate > samples * 1_000_000 {
                d.callback_over_budget.fetch_add(1, Ordering::Relaxed);
            }
        }
        if original {
            ProcessStatus::Normal
        } else {
            self.runtime
                .as_ref()
                .and_then(PluginRuntime::tail_samples)
                .map_or(ProcessStatus::Normal, ProcessStatus::Tail)
        }
    }

    fn reset(&mut self) {
        #[cfg(feature = "native-voicebank")]
        {
            self.dry_audit = diagnostics::DryAudit::default();
        }
        if let Some(echo) = self.echo.as_mut() {
            echo.clear();
        }
        if let Some(runtime) = self.runtime.as_mut() {
            runtime.reset();
        }
    }

    fn deactivate(&mut self) {
        #[cfg(windows)]
        {
            self.http_control = None;
            self.hotkeys = None;
        }
        self.params
            .diagnostics
            .http_status
            .store(0, Ordering::Release);
        self.params.audio_seen.store(false, Ordering::Release);
        self.params.loaded_voice_mask.store(0, Ordering::Release);
        self.params.active_voice.store(0, Ordering::Release);
        self.params.echo_hotkey.store(false, Ordering::Release);
        self.applied_settings = self
            .runtime
            .as_ref()
            .and_then(PluginRuntime::applied_settings);
        self.runtime = None;
        self.params
            .diagnostics
            .event("DEACTIVATE", &self.params.diagnostics.counters());
        self.echo = None;
        self.params.echo_held.store(false, Ordering::Release);
        self.reload.store(false, Ordering::SeqCst);
        self.loading.store(false, Ordering::SeqCst);
    }
}

impl Vst3Plugin for VcRvcPlugin {
    const VST3_CLASS_ID: [u8; 16] = plugin_identity::VST3_CLASS_ID;
    const VST3_SUBCATEGORIES: &'static [Vst3SubCategory] = &[Vst3SubCategory::Fx];
}

nice_export_vst3!(VcRvcPlugin);

#[cfg(all(test, not(feature = "native-voicebank")))]
mod tests {
    use super::*;
    use std::time::{Duration, Instant};

    struct TestInitContext;
    impl InitContext<VcRvcPlugin> for TestInitContext {
        fn plugin_api(&self) -> PluginApi {
            PluginApi::Vst3
        }
        fn execute(&self, _: EmbedderJob) {}
        fn set_latency_samples(&self, _: u32) {}
        fn set_current_voice_capacity(&self, _: u32) {}
    }

    fn configured_plugin(fade: u32) -> VcRvcPlugin {
        let plugin = VcRvcPlugin::default();
        *plugin.params.settings.write().unwrap() = PluginConfig {
            model: "test-rvc.onnx".into(),
            embedder: "test-embedder.onnx".into(),
            f0_model: "test-f0.onnx".into(),
            chunk_ms: 20,
            crossfade_ms: fade,
            sola_search_ms: 0,
            rvc_output_tail_discard_ms: 0,
            ..PluginConfig::default()
        };
        plugin
    }

    fn initialize(plugin: &mut VcRvcPlugin, rate: f32, max_block: u32, mode: ProcessMode) {
        assert!(plugin.initialize(
            &VcRvcPlugin::AUDIO_IO_LAYOUTS[1],
            &BufferConfig {
                sample_rate: rate,
                min_buffer_size: Some(1),
                max_buffer_size: max_block,
                process_mode: mode,
            },
            &mut TestInitContext
        ));
    }

    #[test]
    fn saved_empty_partial_and_complete_settings_always_override_config_seed() {
        let complete = configured_plugin(0).params.settings.read().unwrap().clone();
        for saved in [
            PluginConfig::default(),
            PluginConfig {
                model: "saved-voice.onnx".into(),
                smoother: "psola".into(),
                ..Default::default()
            },
            complete.clone(),
        ] {
            let original = VcRvcPlugin::default();
            *original.params.settings.write().unwrap() = saved.clone();
            let serialized = original.params.serialize_fields();
            let mut restored = VcRvcPlugin::default();
            restored.params.deserialize_fields(&serialized);
            restored.seed_settings(|| panic!("restored projects must not read the config seed"));
            assert_eq!(*restored.params.settings.read().unwrap(), saved);
        }
    }

    #[test]
    fn fresh_seed_is_checked_once_and_never_overwrites_edits_or_racing_restore() {
        let seed = configured_plugin(0).params.settings.read().unwrap().clone();
        let mut fresh = VcRvcPlugin::default();
        fresh.seed_settings(|| seed.clone());
        assert_eq!(*fresh.params.settings.read().unwrap(), seed);
        fresh.params.settings.write().unwrap().model.clear();
        fresh.seed_settings(|| panic!("host reinitialization must not re-read the seed"));
        assert!(fresh
            .params
            .settings
            .read()
            .unwrap()
            .model
            .as_os_str()
            .is_empty());

        let mut edited = VcRvcPlugin::default();
        edited.params.settings.write().unwrap().smoother = "psola".into();
        edited.seed_settings(|| panic!("editor settings must be preserved"));
        assert_eq!(edited.params.settings.read().unwrap().smoother, "psola");

        let mut racing = VcRvcPlugin::default();
        let params = racing.params.clone();
        let saved = params.serialize_fields();
        racing.seed_settings(|| {
            params.deserialize_fields(&saved);
            seed
        });
        assert_eq!(
            *racing.params.settings.read().unwrap(),
            PluginConfig::default()
        );
    }

    #[test]
    fn mode_and_block_reinitialization_preserves_loaded_models_and_staged_edits() {
        let mut plugin = configured_plugin(0);
        plugin.runtime = Some(runtime::test_loaded_runtime(
            plugin.params.clone(),
            ProcessMode::Realtime,
            64,
        ));
        let worker = plugin.runtime.as_ref().unwrap().test_worker_id();
        plugin.params.settings.write().unwrap().chunk_ms = 30;
        initialize(&mut plugin, 16_000.0, 2048, ProcessMode::Offline);
        let runtime = plugin.runtime.as_mut().unwrap();
        assert_eq!(runtime.test_worker_id(), worker);
        assert_eq!(runtime.applied_settings().unwrap().chunk_ms, 20);
        assert_eq!(plugin.params.settings.read().unwrap().chunk_ms, 30);
        let mut input = [0.25; 640];
        runtime.process_block(&mut [&mut input]);
        assert_eq!(&input[..320], &[0.0; 320]);
        assert_eq!(&input[320..], &[0.25; 320]);
    }

    #[test]
    fn public_host_reset_discards_previously_queued_output() {
        let mut plugin = configured_plugin(0);
        plugin.runtime = Some(runtime::test_loaded_runtime(
            plugin.params.clone(),
            ProcessMode::Realtime,
            320,
        ));
        plugin
            .runtime
            .as_mut()
            .unwrap()
            .process_block(&mut [&mut [0.75; 320]]);
        let deadline = Instant::now() + Duration::from_secs(2);
        while plugin.runtime.as_mut().unwrap().test_output_samples() < 320 {
            assert!(Instant::now() < deadline);
            std::thread::sleep(Duration::from_millis(1));
        }
        Plugin::reset(&mut plugin);
        let mut new_input = [0.0; 320];
        plugin
            .runtime
            .as_mut()
            .unwrap()
            .process_block(&mut [&mut new_input]);
        assert_eq!(new_input, [0.0; 320]);
    }

    #[test]
    fn rate_reinitialization_uses_successful_snapshot_instead_of_staged_settings() {
        let mut plugin = configured_plugin(0);
        plugin.runtime = Some(runtime::test_loaded_runtime(
            plugin.params.clone(),
            ProcessMode::Realtime,
            64,
        ));
        plugin.params.settings.write().unwrap().chunk_ms = 30;
        initialize(&mut plugin, 44_100.0, 64, ProcessMode::Offline);
        assert_eq!(plugin.runtime.as_ref().unwrap().test_input_hop(), 882);
        assert_eq!(plugin.params.settings.read().unwrap().chunk_ms, 30);
        // Fixture model files do not exist: reloading may fail, but it must use
        // the last successful 20 ms shape and never apply the staged 30 ms edit.
    }

    #[test]
    fn deactivate_retains_explicit_load_but_configured_fresh_instance_stays_idle() {
        let mut plugin = configured_plugin(0);
        plugin.runtime = Some(runtime::test_loaded_runtime(
            plugin.params.clone(),
            ProcessMode::Realtime,
            64,
        ));
        plugin.deactivate();
        assert_eq!(plugin.applied_settings.as_ref().unwrap().chunk_ms, 20);

        let mut fresh = configured_plugin(0);
        initialize(&mut fresh, 16_000.0, 64, ProcessMode::Offline);
        let deadline = Instant::now() + Duration::from_secs(2);
        while fresh.status.lock().unwrap().summary == "idle" {
            assert!(Instant::now() < deadline);
            std::thread::sleep(Duration::from_millis(1));
        }
        assert_eq!(
            fresh.status.lock().unwrap().summary,
            "models configured; click Load / Reload"
        );
        assert!(fresh.runtime.as_ref().unwrap().applied_settings().is_none());
        let mut input = [0.25; 64];
        fresh
            .runtime
            .as_mut()
            .unwrap()
            .process_block(&mut [&mut input]);
        assert_eq!(input, [0.0; 64]);
    }
}
