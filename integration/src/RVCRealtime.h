#pragma once

#include "IPlug_include_in_plug_hdr.h"

#include "RvcParameters.hpp"
#include "WorkerClient.hpp"
#include "HotkeyState.hpp"
#include <memory>
#include <cstddef>
#include "echo/Delay.h"

#include <array>
#include <atomic>
#include <mutex>
#include <string>
#include <vector>

namespace voicebank { class LocalControl; struct ControlCommand; }

const int kNumPresets = 1;

enum EParams {
  kEngine = 0,
  kPitch,
  kFormant,
  kIndexRate,
  kRmsMix,
  kThreshold,
  kBlockMs,
  kCrossfadeMs,
  kExtraMs,
  kF0Method,
  kDryWet,
  kOutputGain,
  kCharacter,
  kPitchD, kIndexD, kRmsD,
  kPitchJamesEarlJones, kIndexJamesEarlJones, kRmsJamesEarlJones,
  kPitchWallE, kIndexWallE, kRmsWallE,
  kFormantD, kThresholdD, kBlockMsD, kCrossfadeMsD, kExtraMsD, kF0MethodD, kDryWetD, kOutputGainD,
  kFormantJamesEarlJones, kThresholdJamesEarlJones, kBlockMsJamesEarlJones, kCrossfadeMsJamesEarlJones, kExtraMsJamesEarlJones, kF0MethodJamesEarlJones, kDryWetJamesEarlJones, kOutputGainJamesEarlJones,
  kFormantWallE, kThresholdWallE, kBlockMsWallE, kCrossfadeMsWallE, kExtraMsWallE, kF0MethodWallE, kDryWetWallE, kOutputGainWallE,
  kNumParams
};

// Existing IDs 0..21 remain stable for old host state and HTML settings.
static constexpr int kLegacyParamCount=22;
static constexpr int kVoiceParameterCount=11;
static constexpr int kVoiceParameterIds[4][kVoiceParameterCount]={
  {kPitch, kFormant, kIndexRate, kRmsMix, kThreshold, kBlockMs, kCrossfadeMs, kExtraMs, kF0Method, kDryWet, kOutputGain},
  {kPitchD, kFormantD, kIndexD, kRmsD, kThresholdD, kBlockMsD, kCrossfadeMsD, kExtraMsD, kF0MethodD, kDryWetD, kOutputGainD},
  {kPitchJamesEarlJones, kFormantJamesEarlJones, kIndexJamesEarlJones, kRmsJamesEarlJones, kThresholdJamesEarlJones, kBlockMsJamesEarlJones, kCrossfadeMsJamesEarlJones, kExtraMsJamesEarlJones, kF0MethodJamesEarlJones, kDryWetJamesEarlJones, kOutputGainJamesEarlJones},
  {kPitchWallE, kFormantWallE, kIndexWallE, kRmsWallE, kThresholdWallE, kBlockMsWallE, kCrossfadeMsWallE, kExtraMsWallE, kF0MethodWallE, kDryWetWallE, kOutputGainWallE}
};
static_assert(kNumParams==46, "4 voices x 11 settings + engine and selection");

enum EControlTags {
  kCtrlStatus = 100,
  kCtrlPerformance,
  kCtrlStatusDetail,
  kCtrlRvcRoot,
  kCtrlPythonPath,
  kCtrlModelName,
  kCtrlIndexName,
  kCtrlControlURL
};

using namespace iplug;
using namespace igraphics;

class RVCRealtime final : public Plugin {
public:
  RVCRealtime(const InstanceInfo& info);
  ~RVCRealtime() override;

#if IPLUG_DSP
  void ProcessBlock(sample** inputs, sample** outputs, int nFrames) override;
  void OnReset() override;
  void OnParamChange(int paramIdx) override;
#endif

  void OnIdle() override;
  void OnUIOpen() override;
  // Called on the main thread; future HTML controls use the same validated mapping.
  bool SetHotkeyMapping(const voicebank::HotkeyMapping& keys);
  bool SerializeState(IByteChunk& chunk) const override;
  int UnserializeState(const IByteChunk& chunk, int startPos) override;

private:
  bool AcquireControl();
  void PollHotkeys();
  void ServiceLocalControl();
  bool ApplyHtmlSettings(const voicebank::ControlCommand& command);
  void LoadHtmlSettings(bool loadLegacyPaths=false);
  void LoadBundledPaths();
  const std::string mBundledRoot = rvc::WorkerClient::bundledRvcRoot();
  void ServiceWorkerSelection();
  void ApplyVoiceParameters(int slot);
  std::unique_ptr<voicebank::LocalControl> mLocalControl;
  std::string mTanuesaDirectory, mTanuesaError;
#if IPLUG_DSP
  void ProcessVoiceBlock(sample** inputs, sample** outputs, int nFrames);
  std::unique_ptr<Sherbert::Delay> mHoldEcho;
  uint64_t mLastEchoState = 0;
  int mOutputSource = -1;
  uint64_t mOutputGeneration = 0;
  int mLastEchoSource = -1;
 #endif
  // Publish slot and generation together (low 3 bits: slot+1).
  std::atomic<uint64_t> mAudibleState {0};
  std::atomic<uint64_t> mAudioCallbackId{0};
  static int AudibleSlot(uint64_t state) noexcept {return static_cast<int>(state&7u)-1;}
  static uint64_t AudibleGeneration(uint64_t state) noexcept {return state>>3;}
  std::atomic<uint64_t> mAuditRead{0};
  std::atomic<bool> mAuditConverted{false};
  std::atomic<uint64_t> mDiagBlocks{0},mDiagFrames{0},mDiagQuietFrames{0},mDiagMissingFrames{0},mDiagClipSamples{0},mDiagInvalidSamples{0};
  std::atomic<float> mDiagInputPeak{0},mDiagOutputPeak{0};
  uint64_t mDiagLastTick=0,mDiagSwitchTick=0,mDiagLastSettingsTick=0;
  int mDiagLastConfigured=-1;
  int mDiagLastSelected=-1,mDiagLastAudible=-2,mDiagLastWorker=-999;
  uint64_t mDiagLastEcho=0;
  std::array<uint64_t,12> mDiagLastKeys{};
  void ServiceDiagnostics();
  void LoadHotkeyMapping();
  voicebank::HotkeyMapping mHotkeys = voicebank::kDefaultHotkeys;
  voicebank::HotkeyCapture mHotkeyCapture;
  bool mHotkeyStartFailed = false;
  void SyncParametersToWorker();
  void SyncVoiceParameters();
  void ResetAddedVoiceParameters();
  std::atomic<bool> mVoiceParamsDirty{false};
  int CalculateLatencyFrames(double blockMs) const;
  void ResizeBuffers(int blockSize, double sampleRate);
  void ChooseRvcRoot(IGraphics* graphics);
  void ChoosePython(IGraphics* graphics);
  void ChooseModel(IGraphics* graphics);
  void ChooseIndex(IGraphics* graphics);
  void SetRvcRoot(const char* path);
  void SetPythonPath(const char* path);
  void SetModelPath(const char* path);
  void SetIndexPath(const char* path);
  void UpdateFileLabels();
  void StopEngineForPathChange();
  bool ValidateConfiguration(std::string& error) const;
  void LoadUserConfiguration();
  bool SaveUserConfiguration() const;
  std::atomic<bool> mSavePathsPending{false};

  static constexpr int kVoiceCount = 4;
  int EditSlot() const noexcept { const int slot = mRequestedSlot.load(std::memory_order_relaxed); return slot > 0 ? slot - 1 : 0; }
  // Reverse member destruction order: Worker joins before releasing the lease.
  voicebank::InstanceLease mInstanceLease;
  std::atomic<bool> mControlOwner{false};
  bool mOwnerAttempted=false; // idle/editor thread
  bool mWasStandby=false;
  rvc::WorkerClient mWorker; // official WorkerClient with model reload transport
  std::atomic<int> mConfiguredSlot {0};
  std::atomic<uint64_t> mWorkerGeneration {0};
  std::atomic<bool> mConfigurationDirty {false};
  bool mWorkerStarted = false; // main-thread lifecycle only
  uint64_t mStartupWarmGeneration = 0; // idle thread only; never submitted to audio callback in original mode
  int mDiagLastWarmup = -999;
  std::string StartupWarmupState() const;
  std::atomic<int> mRequestedSlot {0};
  int mDisplayedSlot = -1; // editor only
  std::vector<float> mWetOutput;
  std::vector<float> mMonoInput;
  std::vector<float> mDryDelay;
  int mDryWritePosition = 0;
  std::atomic<int> mTargetDelayFrames {12480};
  bool mInitialReset = true; // host lifecycle, not character selection

  mutable std::mutex mStateMutex;
  std::array<WDL_String, kVoiceCount> mModelPaths;
  std::array<WDL_String, kVoiceCount> mIndexPaths;
  WDL_String mRvcRoot {RVC_DEFAULT_ROOT};
  WDL_String mPythonPath {RVC_DEFAULT_PYTHON};
  WDL_String mModelBrowseDirectory;
  WDL_String mIndexBrowseDirectory;
  WDL_String mValidationMessage;

  RVCRealtime(const RVCRealtime&) = delete;
  RVCRealtime& operator=(const RVCRealtime&) = delete;
};
