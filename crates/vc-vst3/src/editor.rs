//! Minimal egui editor: pick model files, choose the backend, watch status,
//! and tweak the live parameters.
//!
//! Apply model is **manual**: editing the model paths or backend only stages
//! the change into the persisted `settings` and marks it `dirty`; nothing is
//! rebuilt until the user presses **Load / Reload** (which sets `reload`). This
//! keeps the expensive/fragile ONNX Runtime (re)initialisation under explicit
//! user control instead of firing on every edit.

use std::path::Path;
use std::sync::atomic::{AtomicBool, Ordering};
use std::sync::{Arc, Mutex};

use egui::{self, Vec2};
use nice_plug::prelude::{AsyncExecutor, Editor, ParamSetter};
use nice_plug_egui::{create_egui_editor, resizable_window::ResizableWindow, widgets};
use vc_core::gpu::{list_cuda_devices, GpuDevice};
use vc_core::validation::CONVERSION_TIMING_LIMITS;
use vc_core::Provider;

use crate::config::PLUGIN_MIN_EXTRA_CONVERT_MS;
use crate::params::VcRvcParams;
use crate::plugin_identity;
use crate::runtime::{PluginStatus, ReloadWaker, MAX_CHUNK_MS, MIN_CHUNK_MS};

pub(crate) mod embedders;
pub(crate) mod pickers;

/// Granularity for the millisecond sliders.
const MS_STEP: u32 = 10;
const MIN_EXTRA_CONVERT_MS: u32 = PLUGIN_MIN_EXTRA_CONVERT_MS;
const MAX_EXTRA_CONVERT_MS: u32 = CONVERSION_TIMING_LIMITS.max_extra_convert_ms;
const GPU_DEVICE_SELECTOR_AVAILABLE: bool = cfg!(any(feature = "cuda", feature = "tensorrt"));

/// Shared state handed to the egui update closure.
pub struct EditorState {
    pub params: Arc<VcRvcParams>,
    /// Set by the **Load / Reload** button to request a pipeline rebuild.
    pub reload: Arc<AtomicBool>,
    /// True while the worker is rebuilding the pipeline. Prevents duplicate
    /// reload requests without delaying the first request.
    pub loading: Arc<AtomicBool>,
    /// Set when settings are edited, cleared by the worker once it applies them.
    /// Drives the "unapplied changes" indicator.
    pub dirty: Arc<AtomicBool>,
    /// Worker status shown in the UI.
    pub status: Arc<Mutex<PluginStatus>>,
    /// Wakes the worker the instant a reload is submitted, so Load / Reload
    /// applies even when the host is idle and not calling `process()`.
    pub reload_waker: Arc<ReloadWaker>,
    /// Populated only after the editor opens. CUDA discovery must never run
    /// during plugin scan, project restore, or from the audio callback.
    gpu_devices: Arc<Mutex<GpuDeviceDiscovery>>,
    gpu_discovery_thread: Option<std::thread::JoinHandle<()>>,
    openvino_devices: vc_core::openvino::DeviceDiscovery,
    embedders: embedders::EmbedderPicker,
    async_executor: AsyncExecutor<crate::VcRvcPlugin>,
    model_pickers: Arc<pickers::ModelPickers>,
}

#[derive(Clone, Debug, Default)]
struct GpuDeviceDiscovery {
    devices: Option<Vec<GpuDevice>>,
    error: Option<String>,
}

#[allow(clippy::too_many_arguments)] // Independent plugin-owned handles, shared with the editor.
pub fn create(
    params: Arc<VcRvcParams>,
    reload: Arc<AtomicBool>,
    loading: Arc<AtomicBool>,
    dirty: Arc<AtomicBool>,
    status: Arc<Mutex<PluginStatus>>,
    reload_waker: Arc<ReloadWaker>,
    model_pickers: Arc<pickers::ModelPickers>,
    async_executor: AsyncExecutor<crate::VcRvcPlugin>,
) -> Option<Box<dyn Editor>> {
    let egui_state = params.editor_state.clone();
    let (gpu_devices, gpu_discovery_thread) = spawn_gpu_device_discovery();
    create_egui_editor(
        egui_state,
        EditorState {
            params,
            reload,
            loading,
            dirty,
            status,
            reload_waker,
            model_pickers,
            gpu_devices,
            gpu_discovery_thread,
            openvino_devices: vc_core::openvino::DeviceDiscovery::default(),
            embedders: embedders::EmbedderPicker::new(
                vc_models::cache_dir().map_err(|e| format!("{e:#}")),
            ),
            async_executor,
        },
        Default::default(),
        |_, _, _| {},
        |ui, setter, _queue, state| draw(ui, setter, state),
    )
}

impl Drop for EditorState {
    fn drop(&mut self) {
        self.params.echo_held.store(false, Ordering::Release);
        if let Some(thread) = self.gpu_discovery_thread.take() {
            let _ = thread.join();
        }
    }
}

fn draw(ui: &mut egui::Ui, setter: &ParamSetter, state: &mut EditorState) {
    let egui_state = state.params.editor_state.clone();
    ResizableWindow::new("vc-rs-rvc-editor")
        .min_size(Vec2::new(440.0, 380.0))
        .show(ui, egui_state.as_ref(), |ui| {
            // Hosts restore persisted editor sizes, and some DPI/host combinations
            // leave less usable space than requested. Keep the content reachable
            // even when the host cannot or will not grow the outer plugin view.
            egui::ScrollArea::vertical()
                .auto_shrink([false, false])
                .show(ui, |ui| draw_contents(ui, setter, state));
        });
}

fn draw_contents(ui: &mut egui::Ui, setter: &ParamSetter, state: &mut EditorState) {
    state.poll_embedders();
    if state.embedders.working() {
        ui.ctx()
            .request_repaint_after(std::time::Duration::from_millis(100));
    }
    ui.heading(plugin_identity::NAME);

    // Status line (updated by the worker thread).
    let status = state
        .status
        .lock()
        .map(|s| s.clone())
        .unwrap_or_else(|_| PluginStatus::new("status unavailable"));
    ui.label(format!(
        "Status: {}",
        backend_status_summary(&status.summary)
    ));
    if let Some(detail) = status.detail {
        egui::CollapsingHeader::new("Error details")
            .default_open(false)
            .show(ui, |ui| {
                ui.monospace(detail);
            });
    }
    ui.separator();

    ui.heading("Voice bank");
    ui.horizontal_wrapped(|ui| {
        for (i, name) in std::iter::once(&"Original")
            .chain(crate::voice_bank::LABELS.iter())
            .enumerate()
        {
            let value = i as i32;
            if ui
                .selectable_label(state.params.selected_voice() == value, *name)
                .clicked()
            {
                setter.begin_set_parameter(&state.params.voice_slot);
                setter.set_parameter(&state.params.voice_slot, value);
                setter.end_set_parameter(&state.params.voice_slot);
                state.params.set_selected_voice(value);
                state.reload_waker.wake();
            }
        }
    });
    let hold = ui.button("Hold echo");
    let held = hold.is_pointer_button_down_on() && ui.input(|i| i.pointer.primary_down());
    state.params.echo_held.store(held, Ordering::Release);
    if held {
        ui.ctx()
            .request_repaint_after(std::time::Duration::from_millis(16));
    }
    if state.params.echo_hotkey.load(Ordering::Acquire) {
        ui.label("Echo shortcut held");
    }
    ui.ctx()
        .request_repaint_after(std::time::Duration::from_millis(100));
    ui.small("Echo applies only while held. Select a loaded voice after Load / Reload.");
    draw_hotkeys(ui, state);
    draw_diagnostics(ui, setter, state);
    if cfg!(feature = "native-voicebank") {
        ui.heading("HTML control");
        ui.label("http://127.0.0.1:18765/control.html");
        ui.horizontal(|ui| {
            if ui.button("Open HTML control").clicked() {
                #[cfg(windows)]
                if let Err(error) = std::process::Command::new("explorer.exe")
                    .arg("http://127.0.0.1:18765/control.html")
                    .spawn()
                {
                    state
                        .params
                        .diagnostics
                        .event("HTTP_ERROR", &error.to_string());
                }
            }
            if ui.button("Copy URL").clicked() {
                ui.ctx()
                    .copy_text("http://127.0.0.1:18765/control.html".into());
            }
        });
        ui.label(format!(
            "Key requests: {} / Models ready: {}/4 / Audio callback: {}",
            state.params.shortcut_events.load(Ordering::Relaxed),
            state
                .params
                .loaded_voice_mask
                .load(Ordering::Acquire)
                .count_ones(),
            state.params.audio_seen.load(Ordering::Acquire)
        ));
        ui.small(
            "Open after Wave Link activates VoiceBank. If unavailable, check the diagnostic log.",
        );
        ui.heading("Original checkpoints (fixed)");
        ui.small("Keep original filenames in models/toddler, girl, male, robot. Shared inference checkpoints belong in engine/hubert_base, engine/applio_contentvec, engine/predictors.");
        if let Some(dir) = crate::diagnostics::local_dir() {
            ui.label(dir.join("models").display().to_string());
            ui.label(dir.join("engine").display().to_string());
        }
        ui.label("F6 Maxwell Young: +20 / index 0.75 / protect 0.50");
        ui.label("F7 D: +15 / index 1.00 / protect 0.33 / RMS 0.25");
        ui.label("F8 Russell Archey: -12 / index 0.00 / protect 0.33");
        ui.label("F9 Joyca High: -16 / index 0.00 / protect 0.33");
        ui.small("48 kHz realtime only. Original and hold echo remain available if loading fails.");
        if ui
            .add_enabled(
                !state.loading.load(Ordering::Acquire),
                egui::Button::new("Load / verify original models"),
            )
            .clicked()
        {
            state.reload.store(true, Ordering::Release);
            state.reload_waker.wake();
        }
        return;
    }
    ui.heading("Live controls");
    ui.small("Changes apply immediately and can be automated in your DAW.");
    egui::Grid::new("params").num_columns(2).show(ui, |ui| {
        ui.label("Pitch");
        ui.add(widgets::ParamSlider::for_param(
            &state.params.pitch_shift,
            setter,
        ));
        ui.end_row();
        ui.label("Speaker");
        ui.add(widgets::ParamSlider::for_param(
            &state.params.speaker_id,
            setter,
        ));
        ui.end_row();
        ui.label("Input gain");
        ui.add(widgets::ParamSlider::for_param(
            &state.params.input_gain_db,
            setter,
        ));
        ui.end_row();
        ui.label("Output gain");
        ui.add(widgets::ParamSlider::for_param(
            &state.params.output_gain_db,
            setter,
        ));
        ui.end_row();
        ui.label("Noise gate");
        ui.add(widgets::ParamSlider::for_param(
            &state.params.noise_gate,
            setter,
        ));
        ui.end_row();
        ui.label("Gate threshold");
        ui.add(widgets::ParamSlider::for_param(
            &state.params.noise_gate_threshold_db,
            setter,
        ));
        ui.end_row();
    });

    ui.separator();
    draw_setup(ui, state);
}

fn draw_hotkeys(ui: &mut egui::Ui, state: &EditorState) {
    use crate::hotkeys::{self, ACTIONS, MODIFIERS};
    egui::CollapsingHeader::new("Keyboard shortcuts").show(ui, |ui| {
        let original = state.params.settings.read().unwrap().hotkeys;
        let mut config = original;
        ui.checkbox(&mut config.enabled, "Enable shortcuts");
        for (i, binding) in config.bindings.iter_mut().enumerate() {
            ui.push_id(("voicebank-shortcut", i), |ui| {
                ui.label(ACTIONS[i]);
                ui.horizontal_wrapped(|ui| {
                    egui::ComboBox::from_id_salt("key")
                        .selected_text(hotkeys::key_name(binding.key))
                        .show_ui(ui, |ui| {
                            for key in hotkeys::supported_keys() {
                                if ui
                                    .selectable_value(&mut binding.key, key, hotkeys::key_name(key))
                                    .changed()
                                    && key == 0
                                {
                                    binding.modifiers = 0;
                                }
                            }
                        });
                    for (mask, name) in MODIFIERS {
                        let mut checked = binding.modifiers & mask != 0;
                        if ui.checkbox(&mut checked, name).changed() {
                            if checked {
                                binding.modifiers |= mask;
                            } else {
                                binding.modifiers &= !mask;
                            }
                        }
                    }
                });
            });
        }
        if ui.button("Reset default shortcuts").clicked() {
            config = Default::default();
        }
        if config != original {
            match config.validate() {
                Ok(()) => {
                    state.params.settings.write().unwrap().hotkeys = config;
                    state.params.request_save();
                    state
                        .params
                        .diagnostics
                        .event("SHORTCUT_CONFIG", "Bindings updated");
                    state.reload_waker.wake();
                }
                Err(error) => {
                    ui.colored_label(egui::Color32::RED, error);
                }
            }
        }
        ui.small("Changes apply immediately. Host shortcuts may still receive the same key.");
    });
}

fn draw_diagnostics(ui: &mut egui::Ui, setter: &ParamSetter, state: &EditorState) {
    egui::CollapsingHeader::new("Settings backup / Diagnostics").show(ui, |ui| {
        ui.label("Settings in VST3 folder");
        let path = crate::diagnostics::profile_path().map(|p|p.display().to_string()).unwrap_or_else(|| "Unavailable".into());
        ui.monospace(&path);
        let loading = state.loading.load(Ordering::Acquire);
        ui.horizontal_wrapped(|ui| {
            if ui.button("Save settings").clicked() {
                state.params.request_save();
                state.reload_waker.wake();
            }
            if ui.add_enabled(!loading, egui::Button::new("Restore saved settings")).clicked() {
                match crate::diagnostics::load_profile() {
                    Ok(config) => {
                        let voice = config.startup_voice;
                        *state.params.settings.write().unwrap() = config;
                        setter.begin_set_parameter(&state.params.voice_slot);
                        setter.set_parameter(&state.params.voice_slot, voice);
                        setter.end_set_parameter(&state.params.voice_slot);
                        state.params.set_selected_voice(voice);
                        state.dirty.store(true, Ordering::Release);
                        state.reload_waker.wake();
                        state.params.diagnostics.event("SETTINGS_RESTORED", "Local profile restored; apply with Load / Reload");
                    }
                    Err(error) => {
                        state.params.diagnostics.event("ERROR", &format!("Restore settings: {error:#}"));
                        *state.status.lock().unwrap() = PluginStatus { summary:"Local settings restore failed".into(), detail:Some(format!("{error:#}")) };
                    }
                }
            }
        });
        let mut detailed = state.params.settings.read().unwrap().detailed_diagnostics;
        if ui.checkbox(&mut detailed, "Log every inference chunk").changed() {
            state.params.settings.write().unwrap().detailed_diagnostics = detailed;
            state.params.request_save();
            state.reload_waker.wake();
        }
        ui.label("Log file (local only)");
        let log_path = state.params.diagnostics.path();
        ui.monospace(&log_path);
        ui.horizontal(|ui| {
            if ui.button("Copy log path").clicked() { ui.ctx().copy_text(log_path.clone()); }
            #[cfg(windows)]
            if ui.button("Open log folder").clicked() {
                if let Some(dir) = crate::diagnostics::local_dir() {
                    let folder = dir.join("logs");
                    if let Err(error) = std::fs::create_dir_all(&folder).and_then(|()| std::process::Command::new("explorer.exe").arg(folder).spawn().map(|_| ())) {
                        state.params.diagnostics.event("ERROR", &format!("Open log folder: {error}"));
                    }
                }
            }
        });
        ui.monospace(state.params.diagnostics.counters());
        if cfg!(feature = "native-voicebank") {
            let d = &state.params.diagnostics;
            ui.label(format!("HTTP status: {} (0=stopped, 1=listening, 2=failed)", d.http_status.load(Ordering::Acquire)));
            ui.label(format!("Verified originals: {}/11", d.verified_assets.load(Ordering::Acquire)));
            ui.label(format!("Host: {} Hz / max block {}", d.host_sample_rate.load(Ordering::Relaxed), d.host_max_block.load(Ordering::Relaxed)));
            if ui.button("Copy recent diagnostics").clicked() {
                ui.ctx().copy_text(d.recent_text());
            }
            if let Some(error) = d.runtime_error.lock().unwrap().as_ref() {
                ui.colored_label(egui::Color32::RED, error);
            }
        }
        ui.small("Output missing includes startup, resets and underruns; it is not a count of audible errors.");
        if let Some(error) = state.params.diagnostics.error() {
            ui.colored_label(egui::Color32::RED, format!("Log write failed: {error}"));
        }
        if let Some(error) = state.params.diagnostics.profile_error() {
            ui.colored_label(egui::Color32::RED, error);
        }
        ui.small("The VST3 folder must be writable. No AppData fallback. Only settings and numeric measurements are stored; no microphone recording.");
    });
}

fn draw_setup(ui: &mut egui::Ui, state: &mut EditorState) {
    ui.heading("Setup");
    egui::CollapsingHeader::new("Four voice models").show(ui, |ui| {
        ui.small("Optional per-voice embedder and F0 override the common paths below.");
        let slots = state.params.settings.read().unwrap().voice_slots.clone();
        for (i, slot) in slots.iter().enumerate() {
            ui.push_id(i, |ui| {
                ui.separator();
                if file_row(ui, crate::voice_bank::LABELS[i], &slot.model) {
                    spawn_picker(state, ModelKind::Voice(i));
                }
                if file_row(ui, "Embedder override", &slot.embedder) {
                    spawn_picker(state, ModelKind::VoiceEmbedder(i));
                }
                if file_row(ui, "F0 override", &slot.f0_model) {
                    spawn_picker(state, ModelKind::VoiceF0(i));
                }
                if ui.button("Clear slot").clicked() {
                    state.params.settings.write().unwrap().voice_slots[i] = Default::default();
                    mark_dirty(state);
                }
            });
        }
    });
    ui.small("Models, backend, chunk, Extra convert, and gate timing apply on Load / Reload.");
    ui.horizontal_wrapped(|ui| {
        let loading = state.loading.load(Ordering::SeqCst);
        if ui
            .add_enabled(
                !loading && !state.embedders.pending(),
                egui::Button::new("Load / Reload"),
            )
            .clicked()
            && state
                .loading
                .compare_exchange(false, true, Ordering::SeqCst, Ordering::SeqCst)
                .is_ok()
        {
            state.params.request_save();
            state
                .params
                .diagnostics
                .event("LOAD_REQUEST", "Load / Reload pressed");
            state.reload.store(true, Ordering::SeqCst);
            // Wake the worker so it picks up the request immediately, even if the
            // host is idle and not driving process() (no input wakes arriving).
            state.reload_waker.wake();
        }
        if state.dirty.load(Ordering::Relaxed) {
            ui.colored_label(egui::Color32::from_rgb(220, 180, 60), "Unapplied changes");
        }
    });
    if state.embedders.pending() {
        ui.small("Acquire the selected embedder before loading.");
    }

    // New instances expose setup; configured instances prioritize live controls.
    // The apply action stays outside the fold so pending edits remain actionable.
    let needs_models = {
        let settings = state.params.settings.read().unwrap();
        !settings.has_models()
    };
    egui::CollapsingHeader::new("Models and conversion settings")
        .default_open(needs_models)
        .show(ui, |ui| {
            draw_staged_settings(ui, state);
        });
}

fn draw_staged_settings(ui: &mut egui::Ui, state: &mut EditorState) {
    // Snapshot current settings for display, releasing the lock immediately.
    let (model, f0_model, provider, gpu_device_id) = {
        let s = state.params.settings.read().unwrap();
        (
            s.model.clone(),
            s.f0_model.clone(),
            s.provider.clone(),
            s.gpu_device_id,
        )
    };

    ui.label("Models (.onnx)");
    if file_row(ui, "RVC model", &model) {
        spawn_picker(state, ModelKind::Rvc);
    }
    state.draw_embedder(ui);
    if file_row(ui, "F0 (RMVPE)", &f0_model) {
        spawn_picker(state, ModelKind::F0);
    }

    ui.separator();
    ui.horizontal_wrapped(|ui| {
        ui.label("Backend");
        let mut selected_provider =
            Provider::from_name(&provider).unwrap_or(vc_core::default_provider());
        let mut backend = selected_provider.backend();
        let mut provider_changed = false;
        egui::ComboBox::from_id_salt("provider")
            .selected_text(backend.display_name())
            .show_ui(ui, |ui| {
                // Build's base backends plus the host device's live Windows ML
                // catalog EPs (cached in vc-core), so the package offers what is
                // actually usable rather than a fixed per-build list.
                for candidate in vc_core::selectable_providers()
                    .into_iter()
                    .filter(|p| p.backend() == *p)
                {
                    if ui
                        .selectable_value(&mut backend, candidate, candidate.display_name())
                        .changed()
                    {
                        selected_provider = if backend == Provider::WindowsMlOpenVino {
                            Provider::WindowsMlOpenVinoCpu
                        } else {
                            backend
                        };
                        provider_changed = true;
                    }
                }
            });
        if let Some(label) = selected_provider.openvino_device_label() {
            state.openvino_devices.poll();
            let availability = &state.openvino_devices.status;
            if availability.show_picker() {
                ui.label("Device");
                egui::ComboBox::from_id_salt("openvino-device")
                    .selected_text(if selected_provider == Provider::WindowsMlOpenVino {
                        label.to_owned()
                    } else {
                        format!("{label} ({})", availability.label(selected_provider))
                    })
                    .show_ui(ui, |ui| {
                        for &candidate in Provider::OPENVINO_DEVICES {
                            provider_changed |= ui
                                .add_enabled_ui(
                                    availability.availability(candidate) != Some(false),
                                    |ui| {
                                        ui.selectable_value(
                                            &mut selected_provider,
                                            candidate,
                                            format!(
                                                "{} ({})",
                                                candidate.openvino_device_label().unwrap(),
                                                availability.label(candidate)
                                            ),
                                        )
                                    },
                                )
                                .inner
                                .changed();
                        }
                    });
            }
            let mut download = false;
            let mut retry = false;
            if matches!(
                availability,
                vc_core::openvino::DeviceStatus::DownloadRequired
            ) {
                ui.small("Download OpenVINO to check available devices.");
                download = ui.button("Download and check").clicked();
            }
            if matches!(availability, vc_core::openvino::DeviceStatus::Downloading) {
                ui.spinner();
                ui.small("Downloading and preparing OpenVINO...");
                ui.ctx()
                    .request_repaint_after(std::time::Duration::from_millis(100));
            }
            if matches!(
                availability,
                vc_core::openvino::DeviceStatus::Checking
                    | vc_core::openvino::DeviceStatus::NotStarted
            ) {
                ui.small("Checking OpenVINO devices...");
                ui.ctx()
                    .request_repaint_after(std::time::Duration::from_millis(100));
            }
            if let vc_core::openvino::DeviceStatus::Unknown(error) = availability {
                ui.small("Could not verify OpenVINO devices. Hover for details.")
                    .on_hover_text(error);
                retry = ui.button("Retry device check").clicked();
            }
            if availability.availability(selected_provider) == Some(false) {
                ui.colored_label(
                    egui::Color32::YELLOW,
                    "Selected device is unavailable. Choose an available device.",
                );
            }
            if download {
                state.openvino_devices.download_and_check();
            } else if retry {
                state.openvino_devices.retry();
            }
        }
        if provider_changed {
            state.params.settings.write().unwrap().provider = selected_provider.label().to_owned();
            mark_dirty(state);
        }
        if gpu_device_selector_visible(selected_provider.label()) {
            let mut selected_gpu_device_id = gpu_device_id;
            if gpu_device_control(ui, &mut selected_gpu_device_id, &state.gpu_devices) {
                state.params.settings.write().unwrap().gpu_device_id = selected_gpu_device_id;
                mark_dirty(state);
            }
        }
    });

    if let Some(hint) = Provider::from_name(&provider).and_then(Provider::display_hint) {
        ui.small(hint);
    }

    // Latency / context sliders (10 ms steps). Applied on Load / Reload.
    let (chunk_ms, extra_convert_ms) = {
        let s = state.params.settings.read().unwrap();
        (s.chunk_ms, s.extra_convert_ms)
    };
    if let Some(v) = ms_slider(ui, "Chunk", chunk_ms, MIN_CHUNK_MS, MAX_CHUNK_MS) {
        state.params.settings.write().unwrap().chunk_ms = v;
        mark_dirty(state);
    }
    if let Some(v) = ms_slider(
        ui,
        "Extra convert",
        extra_convert_ms,
        MIN_EXTRA_CONVERT_MS,
        MAX_EXTRA_CONVERT_MS,
    ) {
        state.params.settings.write().unwrap().extra_convert_ms = v;
        mark_dirty(state);
    }
    ui.small("Chunk = latency vs. context. Extra convert = extra model context.");

    // Keep these controls in the staged section: unlike the gate toggle and
    // threshold, attack/release/floor require a worker reload.
    ui.separator();
    ui.label("Gate timing");
    let (gate_attack_ms, gate_release_ms, gate_floor) = {
        let s = state.params.settings.read().unwrap();
        (
            s.noise_gate_attack_ms,
            s.noise_gate_release_ms,
            s.noise_gate_floor,
        )
    };
    if let Some(v) = f32_slider(ui, "Gate attack", gate_attack_ms, 0.0, 200.0, " ms") {
        state.params.settings.write().unwrap().noise_gate_attack_ms = v;
        mark_dirty(state);
    }
    if let Some(v) = f32_slider(ui, "Gate release", gate_release_ms, 0.0, 1000.0, " ms") {
        state.params.settings.write().unwrap().noise_gate_release_ms = v;
        mark_dirty(state);
    }
    if let Some(v) = f32_slider(ui, "Gate floor", gate_floor, 0.0, 1.0, "") {
        state.params.settings.write().unwrap().noise_gate_floor = v;
        mark_dirty(state);
    }

    ui.small("Crossfade length and SOLA search are configured in the config file and apply on reinstantiation.");
}

/// A labelled control: the name + Browse button on one line, and the current
/// path wrapped on the line below (so long paths don't get cut off on the
/// right). Returns whether Browse was clicked this frame.
fn file_row(ui: &mut egui::Ui, label: &str, current: &Path) -> bool {
    let clicked = ui
        .horizontal(|ui| {
            ui.label(label);
            ui.button("Browse…").clicked()
        })
        .inner;
    let shown = if current.as_os_str().is_empty() {
        "(not set)".to_string()
    } else {
        current.display().to_string()
    };
    ui.label(egui::RichText::new(shown).small().weak());
    ui.add_space(4.0);
    clicked
}

/// A labelled millisecond slider snapping to [`MS_STEP`]. Returns the new value
/// when the user changes it.
fn ms_slider(ui: &mut egui::Ui, label: &str, current: u32, min: u32, max: u32) -> Option<u32> {
    ui.horizontal(|ui| {
        ui.label(label);
        let mut v = current;
        let changed = ui
            .add(
                egui::Slider::new(&mut v, min..=max)
                    // Merely showing an invalid saved value must not silently
                    // snap it before the worker can report the validation error.
                    .clamping(egui::SliderClamping::Edits)
                    .step_by(MS_STEP as f64)
                    .suffix(" ms"),
            )
            .changed();
        changed.then_some(v)
    })
    .inner
}

/// A labelled `f32` slider. Returns the new value when the user changes it.
fn f32_slider(
    ui: &mut egui::Ui,
    label: &str,
    current: f32,
    min: f32,
    max: f32,
    suffix: &str,
) -> Option<f32> {
    ui.horizontal(|ui| {
        ui.label(label);
        let mut v = current.clamp(min, max);
        let changed = ui
            .add(egui::Slider::new(&mut v, min..=max).suffix(suffix))
            .changed();
        changed.then_some(v)
    })
    .inner
}

#[derive(Clone, Copy)]
enum ModelKind {
    Rvc,
    Embedder,
    F0,
    Voice(usize),
    VoiceEmbedder(usize),
    VoiceF0(usize),
}

/// Open the native file dialog on a plugin-owned thread and stage the chosen path
/// into the persisted settings (marking it dirty; not applied until the user
/// clicks Load / Reload). Running the modal dialog off the GUI thread is
/// required: rfd pumps a nested message loop, and doing that inside the
/// egui/baseview draw callback re-enters baseview's window proc and panics with
/// "RefCell already borrowed".
fn spawn_picker(state: &EditorState, kind: ModelKind) {
    let params = state.params.clone();
    let dirty = state.dirty.clone();
    let result = state.model_pickers.spawn(move || {
        if let Some(path) = rfd::FileDialog::new()
            .add_filter("ONNX model", &["onnx"])
            .pick_file()
        {
            if let Ok(mut settings) = params.settings.write() {
                match kind {
                    ModelKind::Rvc => settings.model = path,
                    ModelKind::Embedder => {
                        settings.embedder = path;
                        settings.embedder_package = None;
                    }
                    ModelKind::F0 => settings.f0_model = path,
                    ModelKind::Voice(i) => settings.voice_slots[i].model = path,
                    ModelKind::VoiceEmbedder(i) => settings.voice_slots[i].embedder = path,
                    ModelKind::VoiceF0(i) => settings.voice_slots[i].f0_model = path,
                }
            }
            dirty.store(true, Ordering::SeqCst);
            params.request_save();
            params.diagnostics.event("MODEL_PATH", "Model path changed");
        }
    });
    if let Err(error) = result {
        state
            .params
            .diagnostics
            .event("ERROR", &format!("File picker: {error}"));
        *state.status.lock().unwrap() = PluginStatus {
            summary: "file picker failed".into(),
            detail: Some(error.to_string()),
        };
    }
}

fn spawn_gpu_device_discovery() -> (
    Arc<Mutex<GpuDeviceDiscovery>>,
    Option<std::thread::JoinHandle<()>>,
) {
    let discovery = Arc::new(Mutex::new(GpuDeviceDiscovery::default()));
    if !GPU_DEVICE_SELECTOR_AVAILABLE {
        return (discovery, None);
    }
    let result = Arc::clone(&discovery);
    let thread = match std::thread::Builder::new()
        .name("vc-vst3-gpu-discovery".to_string())
        .spawn(move || {
            let update = match list_cuda_devices() {
                Ok(devices) => GpuDeviceDiscovery {
                    devices: Some(devices),
                    error: None,
                },
                Err(error) => GpuDeviceDiscovery {
                    devices: None,
                    error: Some(format!("{error:#}")),
                },
            };
            if let Ok(mut current) = result.lock() {
                *current = update;
            }
        }) {
        Ok(thread) => Some(thread),
        Err(error) => {
            if let Ok(mut current) = discovery.lock() {
                current.error = Some(format!("failed to spawn GPU discovery thread: {error}"));
            }
            None
        }
    };
    (discovery, thread)
}

fn gpu_device_selector_visible(provider: &str) -> bool {
    // Capability lives on `Provider`; parse the stored string and ask it, so the
    // VST3 and GUI can't drift from the engine's notion of a GPU backend.
    GPU_DEVICE_SELECTOR_AVAILABLE
        && vc_core::Provider::from_name(provider)
            .is_some_and(vc_core::Provider::shows_gpu_device_selector)
}

fn gpu_device_control(
    ui: &mut egui::Ui,
    selected_id: &mut u32,
    discovery: &Mutex<GpuDeviceDiscovery>,
) -> bool {
    let discovery = discovery
        .lock()
        .map(|value| value.clone())
        .unwrap_or_default();
    if let Some(devices) = discovery.devices {
        let selected_text = gpu_device_label(*selected_id, &devices);
        let mut changed = false;
        egui::ComboBox::from_id_salt("gpu-device")
            .selected_text(selected_text)
            .show_ui(ui, |ui| {
                for device in devices {
                    changed |= ui
                        .selectable_value(
                            selected_id,
                            device.id,
                            format!("{}: {}", device.id, device.display_name),
                        )
                        .changed();
                }
            });
        changed
    } else if let Some(error) = discovery.error {
        let changed = ui
            .add(
                egui::DragValue::new(selected_id)
                    .prefix("GPU Device ID: ")
                    .range(0..=i32::MAX as u32),
            )
            .changed();
        ui.small(format!("GPU enumeration failed: {error}"));
        changed
    } else {
        ui.label("Detecting CUDA devices...");
        false
    }
}

fn gpu_device_label(selected_id: u32, devices: &[GpuDevice]) -> String {
    devices
        .iter()
        .find(|device| device.id == selected_id)
        .map(|device| format!("{}: {}", device.id, device.display_name))
        .unwrap_or_else(|| format!("Unavailable: device {selected_id}"))
}

// Translate only the worker's known running summary. Keep diagnostics intact,
// and use the applied provider from that summary, never the staged UI setting.
fn backend_status_summary(summary: &str) -> String {
    if let Some(provider) = summary
        .strip_prefix("running (")
        .and_then(|s| s.strip_suffix(')'))
        .and_then(Provider::from_name)
    {
        return format!("running (configured backend: {})", provider.display_name());
    }
    summary.to_owned()
}

fn mark_dirty(state: &EditorState) {
    state.dirty.store(true, Ordering::SeqCst);
    state.params.request_save();
    state.reload_waker.wake();
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn running_status_describes_applied_configuration_and_preserves_diagnostics() {
        for (token, display) in [
            ("windowsml", "Windows ML (automatic)"),
            ("windowsml-directml", "DirectML (GPU)"),
            ("windowsml-openvino-gpu", "OpenVINO (GPU)"),
            ("windowsml-openvino-npu", "OpenVINO (NPU)"),
        ] {
            assert_eq!(
                backend_status_summary(&format!("running ({token})")),
                format!("running (configured backend: {display})")
            );
        }
        for unchanged in [
            "loading…",
            "load failed: windowsml-directml: device unavailable",
            "running (unknown-future-provider)",
        ] {
            assert_eq!(backend_status_summary(unchanged), unchanged);
        }
    }

    #[test]
    fn displaying_chunk_slider_does_not_round_invalid_persisted_values() {
        let context = egui::Context::default();
        for chunk_ms in [19, 25, 2001] {
            let mut edited = None;
            let _ = context.run_ui(egui::RawInput::default(), |ui| {
                edited = ms_slider(ui, "Chunk", chunk_ms, MIN_CHUNK_MS, MAX_CHUNK_MS);
            });
            assert_eq!(edited, None, "display silently changed {chunk_ms} ms");
        }
    }

    #[test]
    fn gpu_device_label_preserves_unknown_saved_id() {
        let devices = vec![GpuDevice {
            id: 0,
            display_name: "NVIDIA Test GPU".to_string(),
        }];
        assert_eq!(gpu_device_label(0, &devices), "0: NVIDIA Test GPU");
        assert_eq!(gpu_device_label(7, &devices), "Unavailable: device 7");
    }

    #[test]
    fn gpu_device_selector_is_hidden_for_windows_ml_providers() {
        assert!(!gpu_device_selector_visible("windowsml"));
        assert!(!gpu_device_selector_visible("windowsml-directml"));
    }
}
