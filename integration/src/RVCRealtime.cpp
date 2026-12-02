#include "http/LocalControl.hpp" // Winsock must precede Windows.h
#include "RVCRealtime.h"
#include "IPlug_include_in_plug_src.h"
#include "IPlugPaths.h"
#include "IControls.h"
#if IPLUG_DSP
#include "echo/Delay.cpp"
#endif

#include <algorithm>
#include <cmath>
#include <cstring>
#include <string>
#include <vector>

#if defined(_WIN32)
#include <windows.h>
#endif

namespace {

const IColor kBackground = IColor(255, 18, 20, 23);
const IColor kPanel = IColor(255, 33, 36, 39);
const IColor kHeaderColor = IColor(255, 235, 234, 228);
const IColor kText = IColor(255, 233, 232, 226);
const IColor kMuted = IColor(255, 152, 155, 155);
const IColor kAccent = IColor(255, 41, 151, 126);
const IColor kAmber = IColor(255, 230, 160, 48);

enum class PathRow { RvcRoot, Python, Model, Index };

std::wstring SettingsFilePath(const bool createDirectory)
{
  WDL_String directory;
  iplug::INIPath(directory, BUNDLE_NAME);
  const UTF8AsUTF16 directoryWide(directory.Get());
  if (createDirectory)
    CreateDirectoryW(directoryWide.Get(), nullptr);
  std::wstring result(directoryWide.Get());
  result += L"\\settings.ini";
  return result;
}

std::string ReadSetting(const wchar_t* key)
{
  const std::wstring settingsPath = SettingsFilePath(false);
  std::vector<wchar_t> value(32768, L'\0');
  GetPrivateProfileStringW(L"Paths", key, L"", value.data(), static_cast<DWORD>(value.size()), settingsPath.c_str());
  return UTF16AsUTF8(value.data()).Get();
}

void WriteSetting(const std::wstring& settingsPath, const wchar_t* key, const std::string& value)
{
  WritePrivateProfileStringW(L"Paths", key, UTF8AsUTF16(value.c_str()).Get(), settingsPath.c_str());
}

bool PathIsFile(const std::string& path)
{
  if (path.empty())
    return false;
  const DWORD attributes = GetFileAttributesW(UTF8AsUTF16(path.c_str()).Get());
  return attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_DIRECTORY) == 0;
}

bool PathIsDirectory(const std::string& path)
{
  if (path.empty())
    return false;
  const DWORD attributes = GetFileAttributesW(UTF8AsUTF16(path.c_str()).Get());
  return attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
}

std::string TrimTrailingSeparators(std::string path)
{
  while (path.size() > 3 && (path.back() == '\\' || path.back() == '/'))
    path.pop_back();
  return path;
}

std::string JoinPath(const std::string& root, const char* relative)
{
  if (root.empty())
    return {};
  std::string result = TrimTrailingSeparators(root);
  result += "\\";
  result += relative;
  return result;
}

std::string ParentDirectory(const std::string& filePath)
{
  const std::size_t separator = filePath.find_last_of("\\/");
  return separator == std::string::npos ? std::string() : filePath.substr(0, separator);
}


std::string BundledRvcRoot()
{
  // Resolve the DLL's actual location, not the Wave Link executable or CWD.
  static int moduleAnchor = 0;
  HMODULE module = nullptr;
  if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                          GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                          reinterpret_cast<LPCWSTR>(&moduleAnchor), &module))
    return {};
  std::vector<wchar_t> buffer(32768, L'\0');
  const DWORD length = GetModuleFileNameW(module, buffer.data(), static_cast<DWORD>(buffer.size()));
  if (!length || length >= buffer.size()) return {};
  const std::string directory = ParentDirectory(UTF16AsUTF8(buffer.data()).Get());
  const char* candidates[] = {"..\\Resources\\RVC", RVC_VST2_RESOURCES_DIR "\\RVC"};
  for (const char* relative : candidates) {
    const std::string path = JoinPath(directory, relative);
    const DWORD n = GetFullPathNameW(UTF8AsUTF16(path.c_str()).Get(),
                                    static_cast<DWORD>(buffer.size()), buffer.data(), nullptr);
    if (!n || n >= buffer.size()) continue;
    const std::string root = UTF16AsUTF8(buffer.data()).Get();
    if (!PathIsFile(JoinPath(root, "infer\\rtrvc.py")) ||
        !PathIsFile(JoinPath(root, "configs\\config.py")) ||
        !PathIsFile(JoinPath(root, "runtime\\python.exe")) ||
        !PathIsFile(JoinPath(root, "assets\\hubert_base\\pytorch_model.bin")) ||
        !PathIsFile(JoinPath(root, "assets\\rmvpe\\rmvpe.pt"))) continue;
    const char* names[] = {"Roo", "D", "Russell", "Joyca"};
    bool complete = true;
    for (const char* name : names) {
      const auto model = JoinPath(JoinPath(root, "models"), name);
      if (!PathIsFile(JoinPath(model, "model.pth")) ||
          !PathIsFile(JoinPath(model, "model.index"))) { complete = false; break; }
    }
    if (complete) return root;
  }
  return {};
}

bool Is64BitExecutable(const std::string& path)
{
  DWORD binaryType = 0;
  return GetBinaryTypeW(UTF8AsUTF16(path.c_str()).Get(), &binaryType) != FALSE
      && binaryType == SCS_64BIT_BINARY;
}

IVStyle MakeStyle()
{
  return DEFAULT_STYLE
    .WithColor(kBG, kPanel)
    .WithColor(kFG, kAccent)
    .WithColor(kPR, kText)
    .WithColor(kFR, IColor(255, 64, 68, 72))
    .WithLabelText(IText(13.f, kMuted, "Roboto-Regular", EAlign::Center))
    .WithValueText(IText(14.f, kText, "Roboto-Regular", EAlign::Center))
    .WithRoundness(0.15f)
    .WithWidgetFrac(0.55f)
    .WithDrawShadows(false)
    .WithDrawFrame(false);
}

class RVCSliderControl final : public IVSliderControl
{
public:
  using IVSliderControl::IVSliderControl;

  void OnMouseDown(float x, float y, const IMouseMod& mod) override
  {
    ISliderControlBase::OnMouseDown(x, y, mod);
  }

  void OnMouseDblClick(float x, float y, const IMouseMod&) override
  {
    if (mStyle.showValue && mValueBounds.Contains(x, y))
      PromptUserInput(mValueBounds);
  }
};

const char* StatusName(const int status)
{
  switch (status) {
    case rvc::kStatusStarting: return "STARTING";
    case rvc::kStatusLoading: return "LOADING MODEL";
    case rvc::kStatusReady: return "READY";
    case rvc::kStatusError: return "ERROR";
    default: return "ENGINE OFF";
  }
}

} // namespace

RVCRealtime::RVCRealtime(const InstanceInfo& info)
: Plugin(info, MakeConfig(kNumParams, kNumPresets))
{
  GetParam(kEngine)->InitBool("Engine", false);
  GetParam(kPitch)->InitInt("Roo Pitch", 12, -24, 24, "st");
  GetParam(kFormant)->InitDouble("Formant", 0.0, -12.0, 12.0, 0.01, "st");
  GetParam(kIndexRate)->InitDouble("Roo Index", 0.0, 0.0, 1.0, 0.001);
  GetParam(kRmsMix)->InitDouble("Roo RMS Mix", 0.5, 0.0, 1.0, 0.001);
  GetParam(kThreshold)->InitDouble("Gate", -60.0, -60.0, 0.0, 0.1, "dB");
  GetParam(kBlockMs)->InitInt("Block", 130, 20, 1000, "ms");
  GetParam(kCrossfadeMs)->InitInt("Crossfade", 80, 10, 100, "ms");
  GetParam(kExtraMs)->InitInt("Context", 2000, 500, 3000, "ms");
  GetParam(kF0Method)->InitEnum("F0 Method", 0, {"RMVPE", "FCPE", "PM"});
  GetParam(kDryWet)->InitDouble("Mix", 100.0, 0.0, 100.0, 0.1, "%");
  GetParam(kOutputGain)->InitDouble("Output", 0.0, -18.0, 12.0, 0.1, "dB");
  GetParam(kCharacter)->InitEnum("Character", 0, {"Original", "Roo", "D", "Russell", "Joyca"});
  // Saved candidate values from the recorded character settings; not a quality claim.
  // Roo retains the upstream Index/RMS defaults pending confirmation.
  GetParam(kPitchD)->InitInt("D Pitch", 15, -24, 24, "st");
  GetParam(kIndexD)->InitDouble("D Index", 1.0, 0.0, 1.0, 0.001);
  GetParam(kRmsD)->InitDouble("D RMS Mix", 0.25, 0.0, 1.0, 0.001);
  GetParam(kPitchRussell)->InitInt("Russell Pitch", -12, -24, 24, "st");
  GetParam(kIndexRussell)->InitDouble("Russell Index", 0.0, 0.0, 1.0, 0.001);
  GetParam(kRmsRussell)->InitDouble("Russell RMS Mix", 1.0, 0.0, 1.0, 0.001);
  GetParam(kPitchJoyca)->InitInt("Joyca Pitch", -16, -24, 24, "st");
  GetParam(kIndexJoyca)->InitDouble("Joyca Index", 0.0, 0.0, 1.0, 0.001);
  GetParam(kRmsJoyca)->InitDouble("Joyca RMS Mix", 1.0, 0.0, 1.0, 0.001);

  if (!LoadBundledConfiguration()) LoadUserConfiguration();
  LoadHotkeyMapping();
  if (mPythonPath.GetLength() == 0 && mRvcRoot.GetLength() > 0) {
    const std::string detected = JoinPath(mRvcRoot.Get(), "runtime\\python.exe");
    if (PathIsFile(detected))
      mPythonPath.Set(detected.c_str());
  }
  const std::string modelDirectory = ParentDirectory(mModelPaths[EditSlot()].Get());
  const std::string indexDirectory = ParentDirectory(mIndexPaths[EditSlot()].Get());
  mModelBrowseDirectory.Set(modelDirectory.empty() ? mRvcRoot.Get() : modelDirectory.c_str());
  mIndexBrowseDirectory.Set(indexDirectory.empty() ? mRvcRoot.Get() : indexDirectory.c_str());

  SyncParametersToWorker();

#if IPLUG_EDITOR
  mMakeGraphicsFunc = [&]() {
    return MakeGraphics(*this, PLUG_WIDTH, PLUG_HEIGHT, PLUG_FPS,
                        GetScaleForScreen(PLUG_WIDTH, PLUG_HEIGHT));
  };

  mLayoutFunc = [&](IGraphics* graphics) {
    graphics->EnableMouseOver(true);
    graphics->AttachCornerResizer(EUIResizerMode::Scale, false); // drag corner to scale whole UI
    graphics->AttachPanelBackground(kBackground);
    graphics->LoadFont("Roboto-Regular", ROBOTO_FN);
    const IVStyle style = MakeStyle();
    const IRECT bounds = graphics->GetBounds();

    // Header
    graphics->AttachControl(new IPanelControl(bounds.GetFromTop(86.f), kHeaderColor));
    graphics->AttachControl(new ITextControl(IRECT(28, 10, 420, 52), "RVC REALTIME",
                                              IText(28.f, IColor(255, 23, 25, 27), "Roboto-Regular", EAlign::Near)));
    graphics->AttachControl(new ITextControl(IRECT(30, 50, 420, 76), "Control URL: starting",
                                              IText(12.f, IColor(255, 85, 89, 90), "Roboto-Regular", EAlign::Near)), kCtrlControlURL);
    graphics->AttachControl(new ITextControl(IRECT(560, 16, 750, 42), "ENGINE OFF",
                                              IText(14.f, IColor(255, 80, 84, 86), "Roboto-Regular", EAlign::Far)), kCtrlStatus);
    graphics->AttachControl(new ITextControl(IRECT(560, 42, 750, 66), "0 ms / 0 drop",
                                              IText(12.f, IColor(255, 100, 104, 105), "Roboto-Regular", EAlign::Far)), kCtrlPerformance);

    graphics->AttachControl(new IVMenuButtonControl(IRECT(430, 18, 550, 62), kCharacter, "", style));

    // Runtime and model paths
    auto attachFileRow = [&](const float y, const char* label, const int textTag, const PathRow pathRow) {
      const float rowHeight = 36.f;
      graphics->AttachControl(new ITextControl(IRECT(30, y, 92, y + rowHeight), label,
                                                IText(13.f, kMuted, "Roboto-Regular", EAlign::Near)));
      graphics->AttachControl(new IPanelControl(IRECT(96, y, 692, y + rowHeight), kPanel));
      const char* initial = "";
      switch (pathRow) {
        case PathRow::RvcRoot: initial = mRvcRoot.Get(); break;
        case PathRow::Python: initial = mPythonPath.Get(); break;
        case PathRow::Model: initial = mModelPaths[EditSlot()].get_filepart(); break;
        case PathRow::Index: initial = mIndexPaths[EditSlot()].get_filepart(); break;
      }
      graphics->AttachControl(new ITextControl(IRECT(110, y, 680, y + rowHeight), initial,
                                                IText(12.f, kText, "Roboto-Regular", EAlign::Near)), textTag);
      auto action = [this, graphics, pathRow](IControl*) {
        switch (pathRow) {
          case PathRow::RvcRoot: ChooseRvcRoot(graphics); break;
          case PathRow::Python: ChoosePython(graphics); break;
          case PathRow::Model: ChooseModel(graphics); break;
          case PathRow::Index: ChooseIndex(graphics); break;
        }
      };
      graphics->AttachControl(new IVButtonControl(IRECT(700, y, 750, y + rowHeight), action, "...",
                                                  style.WithLabelText(IText(18.f, kText, "Roboto-Regular", EAlign::Center)), true));
    };
    attachFileRow(100.f, "RVC ROOT", kCtrlRvcRoot, PathRow::RvcRoot);
    attachFileRow(142.f, "PYTHON", kCtrlPythonPath, PathRow::Python);
    attachFileRow(184.f, "MODEL", kCtrlModelName, PathRow::Model);
    attachFileRow(226.f, "INDEX", kCtrlIndexName, PathRow::Index);
    graphics->AttachControl(new ITextControl(IRECT(96, 266, 750, 290), "Select RVC root and Python runtime",
                                              IText(12.f, kAmber, "Roboto-Regular", EAlign::Near)), kCtrlStatusDetail);

    // 3x3 slider grid
    struct SliderLayout { int param; const char* label; };
    const SliderLayout sliders[] = {
      {kPitch, "ROO PITCH"}, {kFormant, "FORMANT"}, {kIndexRate, "ROO INDEX"},
      {kRmsMix, "ROO RMS MIX"}, {kThreshold, "GATE"}, {kDryWet, "MIX"},
      {kBlockMs, "BLOCK"}, {kCrossfadeMs, "CROSSFADE"}, {kExtraMs, "CONTEXT"}
    };
    const float gridLeft = 30.f, gridTop = 300.f;
    const float cellWidth = 226.f, cellHeight = 62.f;
    const float gapX = 21.f, gapY = 10.f;
    for (int i = 0; i < 9; ++i) {
      const int column = i % 3;
      const int row = i / 3;
      const float x = gridLeft + column * (cellWidth + gapX);
      const float y = gridTop + row * (cellHeight + gapY);
      const IRECT cell(x, y, x + cellWidth, y + cellHeight);
      graphics->AttachControl(new IPanelControl(cell, kPanel));
      graphics->AttachControl(new RVCSliderControl(cell.GetPadded(-8.f), sliders[i].param,
                                                   sliders[i].label, style, true, EDirection::Horizontal));
    }

    // Bottom row: F0 method, output gain, engine toggle — one shared baseline
    const float bottomY = 566.f, bottomHeight = 44.f;
    graphics->AttachControl(new ITextControl(IRECT(30, bottomY, 100, bottomY + bottomHeight), "F0 METHOD",
                                              IText(12.f, kMuted, "Roboto-Regular", EAlign::Near)));
    graphics->AttachControl(new IVMenuButtonControl(IRECT(104, bottomY, 236, bottomY + bottomHeight), kF0Method,
                                                    "", style));
    graphics->AttachControl(new IPanelControl(IRECT(258, bottomY, 560, bottomY + bottomHeight), kPanel));
    graphics->AttachControl(new RVCSliderControl(IRECT(266, bottomY + 2, 552, bottomY + bottomHeight - 2), kOutputGain,
                                                 "OUTPUT", style, true, EDirection::Horizontal));
    graphics->AttachControl(new IVToggleControl(IRECT(600, bottomY, 750, bottomY + bottomHeight), kEngine,
                                                "ENGINE", style));
    const SliderLayout voices[] = {
      {kPitchD, "D PITCH"}, {kIndexD, "D INDEX"}, {kRmsD, "D RMS MIX"},
      {kPitchRussell, "RUSSELL PITCH"}, {kIndexRussell, "RUSSELL INDEX"}, {kRmsRussell, "RUSSELL RMS MIX"},
      {kPitchJoyca, "JOYCA PITCH"}, {kIndexJoyca, "JOYCA INDEX"}, {kRmsJoyca, "JOYCA RMS MIX"}
    };
    for (int i = 0; i < 9; ++i) {
      const float x = gridLeft + (i % 3) * (cellWidth + gapX);
      const float y = 630.f + (i / 3) * (cellHeight + gapY);
      const IRECT cell(x, y, x + cellWidth, y + cellHeight);
      graphics->AttachControl(new IPanelControl(cell, kPanel));
      graphics->AttachControl(new RVCSliderControl(cell.GetPadded(-8.f), voices[i].param,
                                                   voices[i].label, style, true, EDirection::Horizontal));
    }
  };
#endif
}

#if IPLUG_DSP
void RVCRealtime::OnReset()
{
  const double sampleRate = GetSampleRate() > 0.0 ? GetSampleRate() : 48000.0;
  const int blockSize = std::max(1, GetBlockSize());
  mWorker.setSampleRate(sampleRate);
  ResizeBuffers(blockSize, sampleRate);
  // Upstream example values for candidate test; not approved final tuning.
  mHoldEcho = std::make_unique<Sherbert::Delay>(500, 0.6f, static_cast<float>(sampleRate));
  mEchoWasHeld = false;
  mLastEchoSource = -1;
  mAudibleSlot.store(-1, std::memory_order_release);
  if (mInitialReset) {
    mInitialReset = false;
    GetParam(kCharacter)->Set(0.0);
    std::string error;
    if (ValidateConfiguration(error))
      GetParam(kEngine)->Set(1.0);
  }
  SyncParametersToWorker();
  const int latency = CalculateLatencyFrames(GetParam(kBlockMs)->Value());
  mTargetDelayFrames.store(latency, std::memory_order_relaxed);
  SetLatency(latency);
}

void RVCRealtime::OnParamChange(const int paramIdx)
{
  if (paramIdx < 0 || paramIdx >= kNumParams)
    return;
  if (paramIdx == kCharacter) {
    mRequestedSlot.store(GetParam(kCharacter)->Int(), std::memory_order_relaxed);
    return;
  }
  if (paramIdx == kPitch || paramIdx == kIndexRate || paramIdx == kRmsMix || paramIdx >= kPitchD) {
    SyncVoiceParameters();
    return;
  }
  double value = GetParam(paramIdx)->Value();
  if (paramIdx == kDryWet)
    value /= 100.0;
  mWorker.setParameter(static_cast<rvc::ParameterId>(paramIdx), static_cast<float>(value));
  if (paramIdx == kEngine) {
    if (value >= 0.5) {
      std::string error;
      if (!ValidateConfiguration(error)) {
        {
          std::lock_guard<std::mutex> lock(mStateMutex);
          mValidationMessage.Set(error.c_str());
        }
        GetParam(kEngine)->Set(0.0);
        SendParameterValueFromAPI(kEngine, 0.0, false);
        mWorkerGeneration.store(0, std::memory_order_release);
        mConfigurationDirty.store(true, std::memory_order_release);
        return;
      }
      {
        std::lock_guard<std::mutex> lock(mStateMutex);
        mValidationMessage.Set("");
      }
      SaveUserConfiguration();
      // The single official WorkerClient is started by ServiceWorkerSelection.
    } else {
      mWorkerGeneration.store(0, std::memory_order_release);
      mConfigurationDirty.store(true, std::memory_order_release);
    }
  }
  if (paramIdx == kBlockMs) {
    const int latency = CalculateLatencyFrames(value);
    mTargetDelayFrames.store(latency, std::memory_order_relaxed);
    SetLatency(latency);
  }
}

void RVCRealtime::ProcessBlock(sample** inputs, sample** outputs, const int nFrames)
{
  mOutputSource = -1;
  ProcessVoiceBlock(inputs, outputs, nFrames);
  mAudibleSlot.store(mOutputSource, std::memory_order_release);
  if (!mHoldEcho || nFrames <= 0 || NOutChansConnected() <= 0) return;
  const bool held = mEchoHeld.load(std::memory_order_relaxed);
  if (!held || NInChansConnected() <= 0) {
    if (mEchoWasHeld) mHoldEcho->reset();
    mEchoWasHeld = false;
    return;
  }
  if (mEchoWasHeld && mLastEchoSource != mOutputSource) mHoldEcho->reset();
  mLastEchoSource = mOutputSource;
  mEchoWasHeld = true;
  for (int i = 0; i < nFrames; ++i) {
    const sample mono = static_cast<sample>(mHoldEcho->ProcessSample(static_cast<float>(outputs[0][i])));
    for (int ch = 0; ch < NOutChansConnected(); ++ch) outputs[ch][i] = mono;
  }
}

void RVCRealtime::ProcessVoiceBlock(sample** inputs, sample** outputs, const int nFrames)
{
  const int nIn = NInChansConnected();
  const int nOut = NOutChansConnected();
  if (nFrames <= 0 || nOut <= 0)
    return;

  if (nIn <= 0) {
    for (int channel = 0; channel < nOut; ++channel)
      std::memset(outputs[channel], 0, static_cast<size_t>(nFrames) * sizeof(sample));
    return;
  }

  // Explicit original only: identical L/R, no conversion or gain.
  auto passthrough = [&]() {
    mOutputSource = 0;
    for (int frame = 0; frame < nFrames; ++frame) {
      const sample mono = nIn == 1 ? inputs[0][frame] :
        static_cast<sample>(0.5 * (inputs[0][frame] + inputs[1][frame]));
      for (int channel = 0; channel < nOut; ++channel)
        outputs[channel][frame] = mono;
    }
  };
  auto silence = [&]() {
    for (int channel = 0; channel < nOut; ++channel)
      std::memset(outputs[channel], 0, static_cast<size_t>(nFrames) * sizeof(sample));
  };
  const int target = std::clamp(mRequestedSlot.load(std::memory_order_relaxed), 0, kVoiceCount);

  if (nFrames > static_cast<int>(mMonoInput.size())) {
    if (target == 0) passthrough(); else silence();
    return;
  }

  const bool requested = GetParam(kEngine)->Bool();
  if (!requested) {
    if (target == 0) passthrough(); else silence();
    return;
  }

  const sample* inL = inputs[0];
  const sample* inR = inputs[nIn > 1 ? 1 : 0];
  for (int frame = 0; frame < nFrames; ++frame)
    mMonoInput[static_cast<size_t>(frame)] = static_cast<float>(0.5 * (inL[frame] + inR[frame]));

  rvc::WorkerClient::AudioResult audio;
  if (target > 0 && mConfiguredSlot.load(std::memory_order_acquire) == target) {
    const auto generation = mWorkerGeneration.load(std::memory_order_acquire);
    audio = mWorker.transferAudio(generation, mMonoInput.data(), mWetOutput.data(),
                                  static_cast<size_t>(nFrames));
    if (mRequestedSlot.load(std::memory_order_acquire) != target ||
        mConfiguredSlot.load(std::memory_order_acquire) != target ||
        mWorkerGeneration.load(std::memory_order_acquire) != generation ||
        !mWorker.isCurrentGeneration(generation)) audio = {};
    std::fill(mWetOutput.begin() + static_cast<ptrdiff_t>(audio.read),
              mWetOutput.begin() + nFrames, 0.0f);
  }

  // Maintain the upstream dry delay continuously for intentional Mix changes.
  const int maxDelay = static_cast<int>(mDryDelay.size() / 2);
  const int delay = std::clamp(mTargetDelayFrames.load(std::memory_order_relaxed), 0, maxDelay - 1);
  const int readPosition = (mDryWritePosition + maxDelay - delay) % maxDelay;
  for (int frame = 0; frame < nFrames; ++frame) {
    const int write = (mDryWritePosition + frame) % maxDelay;
    mDryDelay[static_cast<size_t>(write) * 2] = mMonoInput[frame];
    mDryDelay[static_cast<size_t>(write) * 2 + 1] = mMonoInput[frame];
  }

  if (target == 0) {
    mDryWritePosition = (mDryWritePosition + nFrames) % maxDelay;
    passthrough();
    return;
  }

  // User-requested dry output during model switching, including ring priming.
  // Resume wet output only after a full non-priming block from the new worker.
  if (!audio.converted) {
    mDryWritePosition = (mDryWritePosition + nFrames) % maxDelay;
    passthrough();
    return;
  }

  mOutputSource = target;
  const float mix = static_cast<float>(GetParam(kDryWet)->Value() / 100.0);
  const float gain = static_cast<float>(std::pow(10.0, GetParam(kOutputGain)->Value() / 20.0));
  for (int frame = 0; frame < nFrames; ++frame) {
    const int read = (readPosition + frame) % maxDelay;
    const float wet = mWetOutput[static_cast<size_t>(frame)] * gain;
    const sample mono = static_cast<sample>(mDryDelay[static_cast<size_t>(read) * 2] * (1.0f - mix) + wet * mix);
    for (int channel = 0; channel < nOut; ++channel)
      outputs[channel][frame] = mono;
  }
  mDryWritePosition = (mDryWritePosition + nFrames) % maxDelay;
}
#endif

unsigned RVCRealtime::ReadHotkeyBits() const
{
  unsigned down = 0;
  // Win32 documented high bit means currently down. Only six configured
  // function keys are queried, never general keyboard text.
  for (unsigned i = 0; i < mHotkeys.size(); ++i)
    if ((GetAsyncKeyState(VK_F1 + mHotkeys[i] - 1) & 0x8000) != 0)
      down |= 1u << i;
  return down;
}

void RVCRealtime::LoadHotkeyMapping()
{
  const auto path = SettingsFilePath(false);
  const wchar_t* names[] = {L"Original", L"Child", L"Girl", L"LowMale", L"Robot", L"Echo"};
  auto keys = voicebank::kDefaultHotkeys;
  for (unsigned i = 0; i < keys.size(); ++i)
    keys[i] = static_cast<int>(GetPrivateProfileIntW(L"Hotkeys", names[i], keys[i], path.c_str()));
  if (voicebank::ValidHotkeys(keys))
    mHotkeys = keys;
  mHotkeysPrimed = false;
  mEchoHeld.store(false, std::memory_order_relaxed);
}

bool RVCRealtime::SetHotkeyMapping(const voicebank::HotkeyMapping& keys)
{
  if (!voicebank::ValidHotkeys(keys))
    return false;
  const auto path = SettingsFilePath(true);
  const wchar_t* names[] = {L"Original", L"Child", L"Girl", L"LowMale", L"Robot", L"Echo"};
  // Save all six entries together using the Win32 section API.
  std::wstring section;
  for (unsigned i = 0; i < keys.size(); ++i) {
    section += names[i];
    section += L"=";
    section += std::to_wstring(keys[i]);
    section.push_back(L'\0');
  }
  section.push_back(L'\0');
  if (!WritePrivateProfileSectionW(L"Hotkeys", section.c_str(), path.c_str()))
    return false;
  mHotkeys = keys;
  mHotkeysPrimed = false;
  mEchoHeld.store(false, std::memory_order_relaxed);
  return true;
}

void RVCRealtime::PollHotkeys()
{
  const unsigned down = ReadHotkeyBits();
  if (!mHotkeysPrimed) {
    mHotkeyState.Reset(down);
    mHotkeysPrimed = true;
    return;
  }
  const auto result = mHotkeyState.Update(down, mRequestedSlot.load(std::memory_order_relaxed));
  if (result.character >= 0) {
    // Existing iPlug2 API: SetParameterValue invokes OnParamChange.
    // Stage 04 kCharacter is the only target; never change Worker paths.
    SetParameterValue(kCharacter, static_cast<double>(result.character) / kVoiceCount);
  }
  mEchoHeld.store(result.echo, std::memory_order_relaxed);
}

RVCRealtime::~RVCRealtime()
{
  mLocalControl.reset(); // close listener and join before Worker destruction
}

void RVCRealtime::ServiceLocalControl()
{
  if (!mControlStarted) {
    mControlStarted = true;
    mLocalControl = std::make_unique<voicebank::LocalControl>();
  }
  if (!mLocalControl) return;
  auto command = mLocalControl->Take();
  const char* result = nullptr;
  if (command.kind == voicebank::ControlCommand::Select) {
    if (command.slot != mRequestedSlot.load(std::memory_order_relaxed))
      SetParameterValue(kCharacter, static_cast<double>(command.slot) / kVoiceCount);
    result = "selected";
  } else if (command.kind == voicebank::ControlCommand::SaveKeys) {
    result = SetHotkeyMapping(command.keys) ? "saved" : "save_failed";
  }
  const int selected = mRequestedSlot.load(std::memory_order_acquire);
  const int audible = mAudibleSlot.load(std::memory_order_acquire);
  mLocalControl->Publish(selected, mEchoHeld.load(std::memory_order_relaxed), mHotkeys, result,
                         audible, GetParam(kEngine)->Bool() && selected > 0 && audible != selected,
                         mWorker.status() == rvc::kStatusError);
}

// One persistent Python process; reuse the official last_rvc constructor
// when changing PTH/INDEX, and publish an explicit audio generation.
void RVCRealtime::ServiceWorkerSelection()
{
  if (mConfigurationDirty.exchange(false, std::memory_order_acq_rel)) {
    mWorkerGeneration.store(0, std::memory_order_release);
    mConfiguredSlot.store(0, std::memory_order_release);
    mWorker.pauseModel();
    mWorker.setEnabled(false);
    mWorkerStarted = false;
  }
  const bool enabled = GetParam(kEngine)->Bool();
  const int target = enabled ?
    std::clamp(mRequestedSlot.load(std::memory_order_acquire), 0, kVoiceCount) : 0;
  if (!enabled) {
    if (mWorkerStarted) {
      mWorkerGeneration.store(0, std::memory_order_release);
      mConfiguredSlot.store(0, std::memory_order_release);
      mWorker.pauseModel();
      mWorker.setEnabled(false);
      mWorkerStarted = false;
    }
    return;
  }
  if (target == mConfiguredSlot.load(std::memory_order_acquire)) return;
  mWorkerGeneration.store(0, std::memory_order_release);
  mConfiguredSlot.store(0, std::memory_order_release);
  if (target == 0) {
    mWorker.pauseModel(); // retain loaded model; do not infer in original mode
    return;
  }
  uint64_t generation;
  {
    std::lock_guard<std::mutex> lock(mStateMutex);
    if (!mWorkerStarted) {
      mWorker.setPath(rvc::kStateRvcRoot, mRvcRoot.Get());
      mWorker.setPath(rvc::kStatePythonPath, mPythonPath.Get());
    }
    ApplyVoiceParameters(target - 1);
    generation = mWorker.selectModel(mModelPaths[target - 1].Get(), mIndexPaths[target - 1].Get());
  }
  mWorkerGeneration.store(generation, std::memory_order_release);
  mConfiguredSlot.store(target, std::memory_order_release);
  if (!mWorkerStarted) {
    mWorker.setEnabled(true);
    mWorkerStarted = true;
  }
}

void RVCRealtime::OnIdle()
{
  PollHotkeys();
  ServiceLocalControl();
  ServiceWorkerSelection(); // before the editor-closed early return
#if IPLUG_EDITOR
  if (GetUI() == nullptr)
    return;
  if (auto* url = GetUI()->GetControlWithTag(kCtrlControlURL))
    url->As<ITextControl>()->SetStr(mLocalControl ? mLocalControl->URL().c_str() : "Control unavailable");
  if (mDisplayedSlot != EditSlot()) {
    mDisplayedSlot = EditSlot();
    UpdateFileLabels();
  }
  std::string validationMessage;
  {
    std::lock_guard<std::mutex> lock(mStateMutex);
    validationMessage = mValidationMessage.Get();
  }
  if (auto* status = GetUI()->GetControlWithTag(kCtrlStatus))
    status->As<ITextControl>()->SetStr(validationMessage.empty() ? StatusName(mWorker.status()) : "CONFIG ERROR");
  if (auto* detail = GetUI()->GetControlWithTag(kCtrlStatusDetail))
    detail->As<ITextControl>()->SetStr(validationMessage.empty() ? mWorker.statusText().c_str() : validationMessage.c_str());
  if (auto* performance = GetUI()->GetControlWithTag(kCtrlPerformance))
    performance->As<ITextControl>()->SetStrFmt(80, "%.0f ms / %.0f drop", mWorker.inferMs(), mWorker.droppedBlocks());
#endif
}

void RVCRealtime::OnUIOpen()
{
  Plugin::OnUIOpen(); // pushes current param values to the UI controls
  UpdateFileLabels();
}

bool RVCRealtime::SerializeState(IByteChunk& chunk) const
{
  std::lock_guard<std::mutex> lock(mStateMutex);
  for (int slot = 0; slot < kVoiceCount; ++slot) {
    chunk.PutStr(mModelPaths[slot].Get());
    chunk.PutStr(mIndexPaths[slot].Get());
  }
  chunk.PutStr(mRvcRoot.Get());
  chunk.PutStr(mPythonPath.Get());
  return SerializeParams(chunk);
}

int RVCRealtime::UnserializeState(const IByteChunk& chunk, int startPos)
{
  std::array<WDL_String, kVoiceCount> models, indices;
  WDL_String root, python;
  for (int slot = 0; slot < kVoiceCount; ++slot) {
    startPos = chunk.GetStr(models[slot], startPos);
    if (startPos < 0) return startPos;
    startPos = chunk.GetStr(indices[slot], startPos);
    if (startPos < 0) return startPos;
  }
  startPos = chunk.GetStr(root, startPos);
  if (startPos < 0) return startPos;
  startPos = chunk.GetStr(python, startPos);
  if (startPos < 0) return startPos;
  // Older host presets can contain obsolete absolute paths. The complete
  // bundled runtime takes precedence; never overwrite saved hotkeys.
  if (!LoadBundledConfiguration()) {
    std::lock_guard<std::mutex> lock(mStateMutex);
    for (int slot = 0; slot < kVoiceCount; ++slot) {
      mModelPaths[slot].Set(models[slot].Get());
      mIndexPaths[slot].Set(indices[slot].Get());
    }
    mRvcRoot.Set(root.Get());
    mPythonPath.Set(python.Get());
  }
  mWorkerGeneration.store(0, std::memory_order_release);
  mConfigurationDirty.store(true, std::memory_order_release);
  startPos = UnserializeParams(chunk, startPos);
  GetParam(kCharacter)->Set(0.0);
  // Arm the engine; original output does not require a Python worker.
  std::string error;
  if (ValidateConfiguration(error)) GetParam(kEngine)->Set(1.0);
  SyncParametersToWorker();
  UpdateFileLabels();
  return startPos;
}

void RVCRealtime::SyncVoiceParameters()
{
  const int selected = mConfiguredSlot.load(std::memory_order_acquire);
  if (selected > 0) ApplyVoiceParameters(selected - 1);
}

void RVCRealtime::ApplyVoiceParameters(int slot)
{
  const int ids[kVoiceCount][3] = {
    {kPitch, kIndexRate, kRmsMix},
    {kPitchD, kIndexD, kRmsD},
    {kPitchRussell, kIndexRussell, kRmsRussell},
    {kPitchJoyca, kIndexJoyca, kRmsJoyca}
  };
  mWorker.setParameter(rvc::kParamPitch, static_cast<float>(GetParam(ids[slot][0])->Value()));
  mWorker.setParameter(rvc::kParamIndexRate, static_cast<float>(GetParam(ids[slot][1])->Value()));
  mWorker.setParameter(rvc::kParamRmsMix, static_cast<float>(GetParam(ids[slot][2])->Value()));
}

void RVCRealtime::SyncParametersToWorker()
{
  for (int i = 0; i < kNumParams; ++i)
    OnParamChange(i);
}

int RVCRealtime::CalculateLatencyFrames(const double blockMs) const
{
  const double sampleRate = GetSampleRate() > 0.0 ? GetSampleRate() : 48000.0;
  const double zc = std::max(1.0, std::floor(sampleRate / 100.0));
  const int block = static_cast<int>(std::round(blockMs / 1000.0 * sampleRate / zc) * zc);
  return block * 2;
}

void RVCRealtime::ResizeBuffers(const int blockSize, const double sampleRate)
{
  const size_t scratch = static_cast<size_t>(std::max(blockSize, 131072));
  mMonoInput.assign(scratch, 0.0f);
  mWetOutput.assign(scratch, 0.0f);
  mDryDelay.assign(static_cast<size_t>(std::max(1.0, sampleRate * 4.0)) * 2, 0.0f);
  mDryWritePosition = 0;
}

void RVCRealtime::ChooseRvcRoot(IGraphics* graphics)
{
  WDL_String directory(mRvcRoot.Get());
  graphics->PromptForDirectory(directory, [this](const WDL_String&, const WDL_String& selectedDirectory) {
    if (selectedDirectory.GetLength() > 0)
      SetRvcRoot(selectedDirectory.Get());
  });
}

void RVCRealtime::ChoosePython(IGraphics* graphics)
{
  WDL_String fileName, path;
  const std::string currentDirectory = ParentDirectory(mPythonPath.Get());
  if (!currentDirectory.empty())
    path.Set(currentDirectory.c_str());
  else if (mRvcRoot.GetLength() > 0)
    path.Set(JoinPath(mRvcRoot.Get(), "runtime").c_str());
  graphics->PromptForFile(fileName, path, EFileAction::Open, "exe",
                          [this](const WDL_String& selected, const WDL_String&) {
    if (selected.GetLength() > 0)
      SetPythonPath(selected.Get());
  });
}

void RVCRealtime::ChooseModel(IGraphics* graphics)
{
  WDL_String fileName, path(mModelBrowseDirectory.Get());
  if (path.GetLength() == 0)
    path.Set(mRvcRoot.Get());
  graphics->PromptForFile(fileName, path, EFileAction::Open, "pth",
                          [this](const WDL_String& selected, const WDL_String& selectedDirectory) {
    if (selected.GetLength() > 0) {
      mModelBrowseDirectory.Set(selectedDirectory.Get());
      SetModelPath(selected.Get());
    }
  });
}

void RVCRealtime::ChooseIndex(IGraphics* graphics)
{
  WDL_String fileName, path(mIndexBrowseDirectory.Get());
  if (path.GetLength() == 0)
    path.Set(mRvcRoot.Get());
  graphics->PromptForFile(fileName, path, EFileAction::Open, "index",
                          [this](const WDL_String& selected, const WDL_String& selectedDirectory) {
    if (selected.GetLength() > 0) {
      mIndexBrowseDirectory.Set(selectedDirectory.Get());
      SetIndexPath(selected.Get());
    }
  });
}

void RVCRealtime::SetRvcRoot(const char* path)
{
  const std::string root = TrimTrailingSeparators(path != nullptr ? path : "");
  const std::string detectedPython = JoinPath(root, "runtime\\python.exe");
  const bool pythonDetected = PathIsFile(detectedPython);
  {
    std::lock_guard<std::mutex> lock(mStateMutex);
    mRvcRoot.Set(root.c_str());
    mPythonPath.Set(pythonDetected ? detectedPython.c_str() : "");
    mModelBrowseDirectory.Set(root.c_str());
    mIndexBrowseDirectory.Set(root.c_str());
    mValidationMessage.Set(pythonDetected ? "" : "runtime\\python.exe not found; select Python manually.");
  }
  StopEngineForPathChange();
  UpdateFileLabels();
}

void RVCRealtime::SetPythonPath(const char* path)
{
  const char* value = path != nullptr ? path : "";
  {
    std::lock_guard<std::mutex> lock(mStateMutex);
    mPythonPath.Set(value);
    mValidationMessage.Set("");
  }
  StopEngineForPathChange();
  UpdateFileLabels();
}

void RVCRealtime::SetModelPath(const char* path)
{
  {
    std::lock_guard<std::mutex> lock(mStateMutex);
    mModelPaths[EditSlot()].Set(path);
  }
  StopEngineForPathChange();
  UpdateFileLabels();
}

void RVCRealtime::SetIndexPath(const char* path)
{
  {
    std::lock_guard<std::mutex> lock(mStateMutex);
    mIndexPaths[EditSlot()].Set(path);
  }
  StopEngineForPathChange();
  UpdateFileLabels();
}

void RVCRealtime::StopEngineForPathChange()
{
  mWorkerGeneration.store(0, std::memory_order_release);
  mConfigurationDirty.store(true, std::memory_order_release);
  if (GetParam(kEngine)->Bool()) {
    GetParam(kEngine)->Set(0.0);
    SendParameterValueFromAPI(kEngine, 0.0, false);
  }
}

bool RVCRealtime::ValidateConfiguration(std::string& error) const
{
  std::string root, python;
  std::array<std::string, kVoiceCount> models, indices;
  {
    std::lock_guard<std::mutex> lock(mStateMutex);
    root = mRvcRoot.Get();
    python = mPythonPath.Get();
    for (int slot = 0; slot < kVoiceCount; ++slot) {
      models[slot] = mModelPaths[slot].Get();
      indices[slot] = mIndexPaths[slot].Get();
    }
  }
  if (root.empty()) { error = "Select the RVC package root."; return false; }
  if (!PathIsDirectory(root)) { error = "RVC root folder does not exist."; return false; }
  if (!PathIsFile(JoinPath(root, "infer\\rtrvc.py"))) { error = "RVC source not found: infer\\rtrvc.py."; return false; }
  if (!PathIsFile(JoinPath(root, "configs\\config.py"))) { error = "RVC source not found: configs\\config.py."; return false; }
  if (python.empty()) { error = "runtime\\python.exe not found; select Python manually."; return false; }
  if (!PathIsFile(python)) { error = "Selected Python executable does not exist."; return false; }
  if (!Is64BitExecutable(python)) { error = "Selected Python must be a 64-bit executable."; return false; }
  for (int slot = 0; slot < kVoiceCount; ++slot) {
    if (!PathIsFile(models[slot])) { error = "Select an RVC .pth for every character."; return false; }
    if (!PathIsFile(indices[slot])) { error = "Select an INDEX for every character."; return false; }
  }
  error.clear();
  return true;
}

bool RVCRealtime::LoadBundledConfiguration()
{
  const std::string root = BundledRvcRoot();
  if (root.empty()) return false;
  const char* names[] = {"Roo", "D", "Russell", "Joyca"};
  std::lock_guard<std::mutex> lock(mStateMutex);
  mRvcRoot.Set(root.c_str());
  mPythonPath.Set(JoinPath(root, "runtime\\python.exe").c_str());
  for (int slot = 0; slot < kVoiceCount; ++slot) {
    const auto model = JoinPath(JoinPath(root, "models"), names[slot]);
    mModelPaths[slot].Set(JoinPath(model, "model.pth").c_str());
    mIndexPaths[slot].Set(JoinPath(model, "model.index").c_str());
  }
  return true;
}

void RVCRealtime::LoadUserConfiguration()
{
  const std::string root = ReadSetting(L"RvcRoot");
  const std::string python = ReadSetting(L"PythonPath");
  if (!root.empty()) mRvcRoot.Set(root.c_str());
  if (!python.empty()) mPythonPath.Set(python.c_str());
  for (int slot = 0; slot < kVoiceCount; ++slot) {
    const std::wstring modelKey = L"ModelPath" + std::to_wstring(slot + 1);
    const std::wstring indexKey = L"IndexPath" + std::to_wstring(slot + 1);
    mModelPaths[slot].Set(ReadSetting(modelKey.c_str()).c_str());
    mIndexPaths[slot].Set(ReadSetting(indexKey.c_str()).c_str());
  }
}

void RVCRealtime::SaveUserConfiguration() const
{
  std::string root, python;
  std::array<std::string, kVoiceCount> models, indices;
  {
    std::lock_guard<std::mutex> lock(mStateMutex);
    root = mRvcRoot.Get();
    python = mPythonPath.Get();
    for (int slot = 0; slot < kVoiceCount; ++slot) {
      models[slot] = mModelPaths[slot].Get();
      indices[slot] = mIndexPaths[slot].Get();
    }
  }
  const std::wstring settingsPath = SettingsFilePath(true);
  WriteSetting(settingsPath, L"RvcRoot", root);
  WriteSetting(settingsPath, L"PythonPath", python);
  for (int slot = 0; slot < kVoiceCount; ++slot) {
    const std::wstring modelKey = L"ModelPath" + std::to_wstring(slot + 1);
    const std::wstring indexKey = L"IndexPath" + std::to_wstring(slot + 1);
    WriteSetting(settingsPath, modelKey.c_str(), models[slot]);
    WriteSetting(settingsPath, indexKey.c_str(), indices[slot]);
  }
}

void RVCRealtime::UpdateFileLabels()
{
#if IPLUG_EDITOR
  if (GetUI() == nullptr)
    return;
  std::lock_guard<std::mutex> lock(mStateMutex);
  if (auto* root = GetUI()->GetControlWithTag(kCtrlRvcRoot))
    root->As<ITextControl>()->SetStr(mRvcRoot.Get());
  if (auto* python = GetUI()->GetControlWithTag(kCtrlPythonPath))
    python->As<ITextControl>()->SetStr(mPythonPath.Get());
  if (auto* model = GetUI()->GetControlWithTag(kCtrlModelName))
    model->As<ITextControl>()->SetStr(mModelPaths[EditSlot()].get_filepart());
  if (auto* index = GetUI()->GetControlWithTag(kCtrlIndexName))
    index->As<ITextControl>()->SetStr(mIndexPaths[EditSlot()].get_filepart());
#endif
}
