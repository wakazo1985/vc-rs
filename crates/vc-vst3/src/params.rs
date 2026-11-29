//! Plugin parameters and persisted state.
//!
//! - The live, automatable knobs (`pitch`/`speaker`/gains) are `#[id]` params
//!   owned by the DAW (the host persists/automates them per project).
//! - `settings` (model paths, provider, chunking, thresholds) and the editor
//!   window size are non-parameter state persisted via `#[persist]`, so they
//!   are saved/restored with the project too.

use std::sync::atomic::{AtomicBool, AtomicI32, AtomicU32, AtomicU64, Ordering};
use std::sync::{Arc, Mutex, RwLock};

use nice_plug::prelude::*;
use nice_plug_egui::EguiState;

use crate::config::PluginConfig;

/// Preserve the existing serialized `settings` object while observing host
/// restores, including restoring identical bytes during a pending UI download.
/// The revision is session-only and checked under the existing settings lock.
#[derive(Default)]
pub struct SettingsState {
    value: RwLock<PluginConfig>,
    restore_revision: AtomicU64,
}

impl std::ops::Deref for SettingsState {
    type Target = RwLock<PluginConfig>;
    fn deref(&self) -> &Self::Target {
        &self.value
    }
}

impl SettingsState {
    pub(crate) fn restore_revision(&self) -> u64 {
        self.restore_revision.load(Ordering::SeqCst)
    }

    pub(crate) fn seed_if_pristine(&self, discover: impl FnOnce() -> PluginConfig) -> bool {
        let pristine = |value: &PluginConfig| {
            self.restore_revision() == 0 && *value == PluginConfig::default()
        };
        if !pristine(&self.value.read().unwrap()) {
            return false;
        }
        let seed = discover();
        if seed == PluginConfig::default() {
            return false;
        }
        let mut value = self.value.write().unwrap();
        // Config discovery does file I/O without holding the settings lock.
        // A project restore (even empty/default state) or an editor change
        // which happened meanwhile always wins over the fresh-instance seed.
        if pristine(&value) {
            *value = seed;
            true
        } else {
            false
        }
    }
}

impl nice_plug::params::persist::PersistentField<'_, PluginConfig> for SettingsState {
    fn set(&self, new_value: PluginConfig) {
        let mut value = self.value.write().unwrap();
        *value = new_value;
        self.restore_revision.fetch_add(1, Ordering::SeqCst);
    }
    fn map<F, R>(&self, f: F) -> R
    where
        F: Fn(&PluginConfig) -> R,
    {
        f(&self.value.read().unwrap())
    }
}

#[derive(Params)]
pub struct VcRvcParams {
    #[id = "voice-slot"]
    pub voice_slot: IntParam,
    pub echo_held: AtomicBool,
    pub echo_hotkey: AtomicBool,
    pub shortcut_events: std::sync::atomic::AtomicU64,
    pub shortcut_running: AtomicBool,
    pub last_shortcut: AtomicI32,
    pub diagnostics: Arc<crate::diagnostics::Diagnostics>,
    pub save_requested: AtomicBool,
    pub profile_reload_requested: AtomicBool,
    pub audio_seen: AtomicBool,
    pub loaded_voice_mask: AtomicU32,
    pub active_voice: AtomicI32,
    pub model_message: Mutex<String>,
    selected_voice: Arc<AtomicI32>,
    held_voice: AtomicI32,
    #[id = "pitch"]
    pub pitch_shift: FloatParam,
    #[id = "speaker"]
    pub speaker_id: IntParam,
    #[id = "ingain"]
    pub input_gain_db: FloatParam,
    #[id = "outgain"]
    pub output_gain_db: FloatParam,
    #[id = "ngate"]
    pub noise_gate: BoolParam,
    /// Gate threshold in dB; converted to a linear amplitude before it reaches
    /// the core gate (`util::db_to_gain`).
    #[id = "ngthr"]
    pub noise_gate_threshold_db: FloatParam,

    /// Model paths and conversion settings. Set via the GUI / config seed and
    /// persisted with the project.
    #[persist = "settings"]
    pub settings: SettingsState,

    /// Editor window size, persisted so the host remembers it.
    #[persist = "editor-state"]
    pub editor_state: Arc<EguiState>,
}

impl VcRvcParams {
    #[cfg(feature = "native-voicebank")]
    pub(crate) fn reset_startup_voice(&self) {
        self.selected_voice.store(0, Ordering::Release);
        self.clear_hotkey_voice();
        self.echo_held.store(false, Ordering::Release);
        self.echo_hotkey.store(false, Ordering::Release);
    }
    pub(crate) fn selected_voice(&self) -> i32 {
        let held = self.held_voice.load(Ordering::Acquire);
        if held > 0 {
            held
        } else {
            self.selected_voice.load(Ordering::Acquire)
        }
    }
    pub(crate) fn set_hotkey_voice(&self, voice: i32) {
        if voice == 0 {
            self.set_selected_voice(0);
            self.clear_hotkey_voice();
        } else {
            self.held_voice.store(voice.clamp(1, 4), Ordering::Release);
        }
    }
    pub(crate) fn clear_hotkey_voice(&self) {
        self.held_voice.store(-1, Ordering::Release);
    }
    pub(crate) fn set_selected_voice(&self, voice: i32) {
        let voice = voice.clamp(0, 4);
        if self.selected_voice.swap(voice, Ordering::AcqRel) != voice
            && !cfg!(feature = "native-voicebank")
        {
            self.save_requested.store(true, Ordering::Release);
        }
    }
    pub(crate) fn voice_loaded(&self, voice: i32) -> bool {
        voice == 0
            || ((1..=4).contains(&voice)
                && self.loaded_voice_mask.load(Ordering::Acquire) & (1u32 << voice as u32) != 0)
    }
    pub(crate) fn request_save(&self) {
        self.save_requested.store(true, Ordering::Release);
    }
    pub(crate) fn flush_profile(&self) {
        if !self.save_requested.swap(false, Ordering::AcqRel) || cfg!(test) {
            return;
        }
        let mut config = self.settings.read().unwrap().clone();
        config.startup_voice = if cfg!(feature = "native-voicebank") {
            0
        } else {
            self.selected_voice.load(Ordering::Acquire)
        };
        match crate::diagnostics::save_profile(&config) {
            Ok(()) => {
                self.diagnostics.set_profile_error(None);
                self.diagnostics
                    .event("SETTINGS_SAVED", "VST3 folder settings updated");
            }
            Err(error) => {
                let detail = format!("Save settings in VST3 folder: {error:#}");
                self.diagnostics.set_profile_error(Some(detail.clone()));
                self.diagnostics.event("ERROR", &detail);
            }
        }
    }
}

impl Default for VcRvcParams {
    fn default() -> Self {
        let initial_voice = if cfg!(feature = "native-voicebank") {
            0
        } else {
            1
        };
        let selected_voice = Arc::new(AtomicI32::new(initial_voice));
        let selection_callback = selected_voice.clone();
        Self {
            voice_slot: IntParam::new(
                "Voice slot",
                initial_voice,
                IntRange::Linear { min: 0, max: 4 },
            )
            .with_callback(Arc::new(move |value| {
                // Native voice selection is explicit via GUI/HTTP/hotkeys, not a restored host parameter.
                if !cfg!(feature = "native-voicebank") {
                    selection_callback.store(value, Ordering::Release);
                }
            })),
            selected_voice,
            held_voice: AtomicI32::new(-1),
            echo_hotkey: AtomicBool::new(false),
            shortcut_events: std::sync::atomic::AtomicU64::new(0),
            shortcut_running: AtomicBool::new(false),
            last_shortcut: AtomicI32::new(-1),
            diagnostics: Arc::new(crate::diagnostics::Diagnostics::default()),
            save_requested: AtomicBool::new(false),
            profile_reload_requested: AtomicBool::new(false),
            audio_seen: AtomicBool::new(false),
            loaded_voice_mask: AtomicU32::new(0),
            active_voice: AtomicI32::new(0),
            model_message: Mutex::new("Initializing".into()),
            echo_held: AtomicBool::new(false),
            pitch_shift: FloatParam::new(
                "Pitch",
                0.0,
                FloatRange::Linear {
                    min: -24.0,
                    max: 24.0,
                },
            )
            .with_unit(" st")
            .with_step_size(0.5),
            speaker_id: IntParam::new("Speaker", 0, IntRange::Linear { min: 0, max: 255 }),
            input_gain_db: FloatParam::new(
                "Input Gain",
                0.0,
                FloatRange::Linear {
                    min: -36.0,
                    max: 36.0,
                },
            )
            .with_unit(" dB")
            .with_value_to_string(formatters::v2s_f32_rounded(2)),
            output_gain_db: FloatParam::new(
                "Output Gain",
                0.0,
                FloatRange::Linear {
                    min: -36.0,
                    max: 36.0,
                },
            )
            .with_unit(" dB")
            .with_value_to_string(formatters::v2s_f32_rounded(2)),
            noise_gate: BoolParam::new("Noise Gate", false),
            noise_gate_threshold_db: FloatParam::new(
                "Gate Threshold",
                -40.0,
                FloatRange::Linear {
                    min: -80.0,
                    max: 0.0,
                },
            )
            .with_unit(" dB")
            .with_value_to_string(formatters::v2s_f32_rounded(2)),
            settings: SettingsState::default(),
            editor_state: EguiState::from_size(480, 520),
        }
    }
}
