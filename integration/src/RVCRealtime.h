#pragma once

#include "IPlug_include_in_plug_hdr.h"

#include "RvcParameters.hpp"
#include "WorkerClient.hpp"
#include "HotkeyState.hpp"
#include <memory>
#include <cstddef>
#include "echo/NativeEffects.hpp"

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
  kFormantD, kFormantJamesEarlJones, kFormantWallE,
  kEchoTime, kEchoLevel, kEchoFeedback,
  kRobotStrength, kRobotMetal, kRobotClarity,
  kNumParams
};

// Existing IDs 0..21 remain stable for old host state and HTML settings.
static constexpr int kLegacyParamCount=22;
static constexpr int kPreviousIndependentParamCount=46;
static constexpr int kVoiceParameterCount=11;
static constexpr int kIndividualParameterCount=4;
static constexpr int kSharedParameterCount=7;
static constexpr int kVoiceParameterIds[4][kVoiceParameterCount]={
  {kPitch, kFormant, kIndexRate, kRmsMix, kThreshold, kBlockMs, kCrossfadeMs, kExtraMs, kF0Method, kDryWet, kOutputGain},
  {kPitchD, kFormantD, kIndexD, kRmsD, kThreshold, kBlockMs, kCrossfadeMs, kExtraMs, kF0Method, kDryWet, kOutputGain},
  {kPitchJamesEarlJones, kFormantJamesEarlJones, kIndexJamesEarlJones, kRmsJamesEarlJones, kThreshold, kBlockMs, kCrossfadeMs, kExtraMs, kF0Method, kDryWet, kOutputGain},
  {kPitchWallE, kFormantWallE, kIndexWallE, kRmsWallE, kThreshold, kBlockMs, kCrossfadeMs, kExtraMs, kF0Method, kDryWet, kOutputGain}
};
static_assert(kRobotStrength==28 && kNumParams==31, "28 previous IDs + 3 robot-only controls");
static constexpr int kSharedParameterIds[kSharedParameterCount]={kThreshold,kBlockMs,kCrossfadeMs,kExtraMs,kF0Method,kDryWet,kOutputGain};
static constexpr double kFormantTrialDefaults[4]={3.0,1.0,0.0,0.0};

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
  std::string mTanuesaDirectory, mTanuesaError, mTanuesaArgs;
  uint64_t mNextSettingsPublish=0,mNextStatusPublish=0; // idle thread; commands always publish immediately
  std::array<uint64_t,8> mLastPublishedStatus{};
#if IPLUG_DSP
  void ProcessVoiceBlock(sample** inputs, sample** outputs, int nFrames, bool monoPrepared);
  std::unique_ptr<voicebank::NativeVoice> mNativeVoice;
  std::unique_ptr<voicebank::HoldEcho> mHoldEcho;
  voicebank::SourceTransition mSourceTransition;
  std::atomic<int> mNativeLatency{0},mRobotLatency{0},mReportedLatency{0};
  uint64_t mLastEchoState=0,mLastEchoGeneration=0,mOutputTransitionEpoch=0;
  int mLastEchoSource=-1;
  int mOutputSource = -1;
  uint64_t mOutputGeneration = 0;
 #endif
  // Publish slot and generation together (low 3 bits: slot+1).
  std::atomic<uint64_t> mAudibleState {0};
  std::atomic<uint64_t> mAudioCallbackId{0};
  static int AudibleSlot(uint64_t state) noexcept {return static_cast<int>(state&7u)-1;}
  static uint64_t AudibleGeneration(uint64_t state) noexcept {return state>>3;}
  std::atomic<uint64_t> mAuditRead{0};
  std::atomic<bool> mAuditConverted{false};
  std::atomic<uint64_t> mDiagBlocks{0},mDiagFrames{0},mDiagQuietFrames{0},mDiagMissingFrames{0},mDiagClipSamples{0},mDiagInvalidSamples{0};
  std::atomic<float> mDiagInputPeak{0},mDiagOutputPeak{0},mDiagLeftPeak{0},mDiagRightPeak{0},mDiagEchoWetPeak{0};
  std::atomic<int> mDiagInputChannels{0};
  std::atomic<uint64_t> mDiagNoInputFrames{0},mDiagCancelledFrames{0},mDiagHostResets{0},mDiagLatencyChanges{0};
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
  void ResetFormantTrialDefaults();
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
  uint64_t mNextOwnerAttempt=0;
  void RequestVoice(int slot);
  bool mWasStandby=false;
  rvc::WorkerClient mWorker; // official WorkerClient with model reload transport
  std::atomic<int> mConfiguredSlot {0};
  std::atomic<uint64_t> mWorkerGeneration {0};
  std::atomic<bool> mConfigurationDirty {false};
  std::atomic<bool> mRvcConfigValid{true};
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
