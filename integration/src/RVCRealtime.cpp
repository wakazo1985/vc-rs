#include "http/LocalControl.hpp" // Winsock must precede Windows.h
#include "RVCRealtime.h"
#include "IPlug_include_in_plug_src.h"
#include "IPlugPaths.h"
#include "IControls.h"
#if IPLUG_DSP
// NativeEffects.hpp is compiled into the VST3; no runtime DLL.
#endif

#include <algorithm>
#include <charconv>
#include <filesystem>
#include <iterator>
#include <fstream>
#include <limits>
#include <cmath>
#include <cstring>
#include <string>
#include <vector>

#if defined(_WIN32)
#include <windows.h>
#include <bcrypt.h>
#pragma comment(lib,"bcrypt.lib")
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

// Microsoft Learn: GetTempFileNameW, WritePrivateProfileStringW,
// GetPrivateProfileStringW and MoveFileExW. Stage and verify edits in a
// separate file in the same directory before replacing settings.ini.
using IniEntries = std::vector<std::pair<std::wstring,std::wstring>>;
std::string ReadSettingAt(const std::wstring& path,const wchar_t* section,const wchar_t* key)
{
  std::vector<wchar_t> value(32768,L'\0');
  GetPrivateProfileStringW(section,key,L"",value.data(),static_cast<DWORD>(value.size()),path.c_str());
  return UTF16AsUTF8(value.data()).Get();
}

std::string ReadSetting(const wchar_t* key)
{
  return ReadSettingAt(SettingsFilePath(false),L"Paths",key);
}

bool SaveIniEntries(const std::wstring& path,const wchar_t* section,const IniEntries& entries)
{
  // No write at all when the requested values already match the file.
  const DWORD attributes=GetFileAttributesW(path.c_str());
  if(attributes!=INVALID_FILE_ATTRIBUTES) {
    if(attributes & FILE_ATTRIBUTE_DIRECTORY) return false;
    bool same=true;
    for(const auto& entry:entries)
      same=same && ReadSettingAt(path,section,entry.first.c_str())==UTF16AsUTF8(entry.second.c_str()).Get();
    if(same) return true;
    if(attributes & FILE_ATTRIBUTE_READONLY) return false;
  } else {
    const DWORD error=GetLastError();
    if(error!=ERROR_FILE_NOT_FOUND && error!=ERROR_PATH_NOT_FOUND) return false;
  }
  // A temporary file is created exclusively by the documented Win32 API.
  // The original is untouched until all values have been verified.
  const auto directory=std::filesystem::path(path).parent_path().wstring();
  wchar_t name[MAX_PATH]{};
  if(!GetTempFileNameW(directory.c_str(),L"rvc",0,name)) return false;
  const std::wstring temp(name);
  struct Cleanup {
    const std::wstring& path;
    ~Cleanup(){DeleteFileW(path.c_str());}
  } cleanup{temp};

  // Preserve all existing sections and comments. Migrate an older ANSI INI
  // to UTF-16LE so subsequent Unicode path edits do not lose characters.
  std::vector<char> bytes;
  if(attributes!=INVALID_FILE_ATTRIBUTES) {
    std::ifstream input(std::filesystem::path(path),std::ios::binary);
    if(!input) return false;
    bytes.assign(std::istreambuf_iterator<char>(input),{});
    if(input.bad()) return false;
  }
  std::ofstream output(std::filesystem::path(temp),std::ios::binary|std::ios::trunc);
  if(!output) return false;
  const bool unicode=bytes.size()>=2 && static_cast<unsigned char>(bytes[0])==0xff &&
                     static_cast<unsigned char>(bytes[1])==0xfe;
  if(unicode) {
    if(bytes.size()%2!=0) return false;
    output.write(bytes.data(),static_cast<std::streamsize>(bytes.size()));
  } else {
    const wchar_t bom=0xfeff;
    output.write(reinterpret_cast<const char*>(&bom),sizeof(bom));
    if(!bytes.empty()) {
      const bool utf8=bytes.size()>=3 && static_cast<unsigned char>(bytes[0])==0xef &&
         static_cast<unsigned char>(bytes[1])==0xbb && static_cast<unsigned char>(bytes[2])==0xbf;
      const size_t offset=utf8?3:0;
      if(bytes.size()-offset>static_cast<size_t>((std::numeric_limits<int>::max)())) return false;
      const int size=static_cast<int>(bytes.size()-offset);
      if(size>0) {
        const UINT cp=utf8?CP_UTF8:CP_ACP;
        const DWORD flags=utf8?MB_ERR_INVALID_CHARS:0;
        const int count=MultiByteToWideChar(cp,flags,bytes.data()+offset,size,nullptr,0);
        if(count<=0) return false;
        std::wstring wide(static_cast<size_t>(count),L'\0');
        if(MultiByteToWideChar(cp,flags,bytes.data()+offset,size,wide.data(),count)!=count) return false;
        output.write(reinterpret_cast<const char*>(wide.data()),static_cast<std::streamsize>(wide.size()*sizeof(wchar_t)));
      }
    }
  }
  output.close();
  if(!output) return false;
  for(const auto& entry:entries) {
    if(!WritePrivateProfileStringW(section,entry.first.c_str(),entry.second.c_str(),temp.c_str()))
      return false;
  }
  for(const auto& entry:entries) {
    if(ReadSettingAt(temp,section,entry.first.c_str())!=UTF16AsUTF8(entry.second.c_str()).Get())
      return false;
  }
  // Flush the staged file, not the original. A sharing violation on the
  // final rename returns failure without applying the staged settings.
  HANDLE file=CreateFileW(temp.c_str(),GENERIC_WRITE,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
  if(file==INVALID_HANDLE_VALUE) return false;
  const BOOL flushed=FlushFileBuffers(file);
  CloseHandle(file);
  if(!flushed) return false;
  return MoveFileExW(temp.c_str(),path.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH)!=FALSE;
}

// The five operation HTML files are immutable bundle assets. Store only the
// per-user capability in writable settings; Control displays the HTML argument.
std::string PrepareTanuesaHtml(const std::string& root,std::string& directory,std::string& error,std::string& args)
{
  try {
    const auto ini=SettingsFilePath(true);
    auto token=ReadSettingAt(ini,L"Tanuesa",L"Capability");
    if(token.size()!=64||token.find_first_not_of("0123456789abcdef")!=std::string::npos){
      unsigned char bytes[32]{};
      if(BCryptGenRandom(nullptr,bytes,sizeof(bytes),BCRYPT_USE_SYSTEM_PREFERRED_RNG)<0){
        error="Cannot generate local HTML capability";return {};
      }
      const char hex[]="0123456789abcdef";token.clear();
      for(auto b:bytes){token+=hex[b>>4];token+=hex[b&15];}
      if(!SaveIniEntries(ini,L"Tanuesa",{{L"Capability",UTF8AsUTF16(token.c_str()).Get()}})){
        error="Cannot save local HTML capability";return {};
      }
    }
    if(root.empty()){error="Portable bundle not found";return {};}
    const auto dir=std::filesystem::path(UTF8AsUTF16(root.c_str()).Get()).parent_path().parent_path().parent_path();
    const char* names[]={"original.html","child.html","girl.html","male.html","robot.html"};
    for(const auto* name:names)if(!std::filesystem::is_regular_file(dir/name)){
      error="Missing bundled operation HTML";return {};
    }
    directory=UTF16AsUTF8(dir.c_str()).Get();
    args="token="+token;
    return token;
  }catch(...){error="Cannot prepare local HTML files";return {};}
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
  GetParam(kFormant)->InitDouble("Roo Formant", 3.0, -12.0, 12.0, 0.01, "st");
  GetParam(kIndexRate)->InitDouble("Roo Index", 0.0, 0.0, 1.0, 0.001);
  GetParam(kRmsMix)->InitDouble("Roo RMS Mix", 0.5, 0.0, 1.0, 0.001);
  GetParam(kThreshold)->InitDouble("Shared Gate", -60.0, -60.0, 0.0, 0.1, "dB");
  GetParam(kBlockMs)->InitInt("Shared Block", 130, 20, 1000, "ms");
  GetParam(kCrossfadeMs)->InitInt("Shared Crossfade", 80, 10, 100, "ms");
  GetParam(kExtraMs)->InitInt("Shared Context", 2000, 500, 3000, "ms");
  GetParam(kF0Method)->InitEnum("Shared F0 Method", 0, {"RMVPE", "FCPE", "PM"});
  GetParam(kDryWet)->InitDouble("Shared Mix", 100.0, 0.0, 100.0, 0.1, "%");
  GetParam(kOutputGain)->InitDouble("Shared Output", 0.0, -18.0, 12.0, 0.1, "dB");
  GetParam(kCharacter)->InitEnum("Character", 0, {"Original", "Roo", "D", "JamesEarlJones", "WallE"});
  // Saved candidate values from the recorded character settings; not a quality claim.
  // Roo retains the upstream Index/RMS defaults pending confirmation.
  GetParam(kPitchD)->InitInt("D Pitch", 15, -24, 24, "st");
  GetParam(kIndexD)->InitDouble("D Index", 1.0, 0.0, 1.0, 0.001);
  GetParam(kRmsD)->InitDouble("D RMS Mix", 0.25, 0.0, 1.0, 0.001);
  GetParam(kPitchJamesEarlJones)->InitInt("James Earl Jones Pitch", -8, -24, 24, "st");
  GetParam(kIndexJamesEarlJones)->InitDouble("James Earl Jones Index", 0.50, 0.0, 1.0, 0.001);
  GetParam(kRmsJamesEarlJones)->InitDouble("James Earl Jones RMS Mix", 0.25, 0.0, 1.0, 0.001);
  GetParam(kPitchWallE)->InitInt("WALL-E Pitch", 0, -24, 24, "st");
  GetParam(kIndexWallE)->InitDouble("WALL-E Index", 0.0, 0.0, 1.0, 0.001);
  GetParam(kRmsWallE)->InitDouble("WALL-E RMS Mix", 1.0, 0.0, 1.0, 0.001);
  GetParam(kFormantD)->InitDouble("D Formant", 1.0, -12.0, 12.0, 0.01, "st");
  GetParam(kFormantJamesEarlJones)->InitDouble("James Earl Jones Formant", 0.0, -12.0, 12.0, 0.01, "st");
  GetParam(kFormantWallE)->InitDouble("WALL-E Formant", 0.0, -12.0, 12.0, 0.01, "st");
  GetParam(kEchoTime)->InitDouble("Echo Time",120,30,500,1,"ms");
  GetParam(kEchoLevel)->InitDouble("Echo Level",55,0,100,1,"%");
  GetParam(kEchoFeedback)->InitDouble("Echo Feedback",50,0,85,1,"%");
  GetParam(kRobotStrength)->InitDouble("Robot Strength",100,0,100,1,"%");
  GetParam(kRobotMetal)->InitDouble("Robot Metal",0,0,100,1,"%");
  GetParam(kRobotClarity)->InitDouble("Robot Clarity",100,0,100,1,"%");

  LoadHtmlSettings(true);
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

    // Four independent controls per voice; seven common controls exactly once.
    const char* titles[]={"ROO","D","LOW MALE DSP","ROBOT DSP"};
    const char* labels[]={"PITCH","FORMANT","INDEX","RMS MIX","GATE","BLOCK","CROSSFADE","CONTEXT","F0 METHOD","MIX","OUTPUT"};
    for(int voice=0;voice<kVoiceCount;++voice){
      const float x=18.f+voice*188.f;
      graphics->AttachControl(new ITextControl(IRECT(x,295.f,x+180.f,319.f),titles[voice],IText(12.f,kMuted,"Roboto-Regular",EAlign::Center)));
      for(int item=0;item<kIndividualParameterCount;++item){
        if(voice==3||(voice==2&&item>=2))continue; // native robot has its own five rows below
        const int id=kVoiceParameterIds[voice][item];
        const float y=320.f+item*42.f;
        const IRECT cell(x,y,x+180.f,y+40.f);
        graphics->AttachControl(new IPanelControl(cell,kPanel));
        graphics->AttachControl(new RVCSliderControl(cell.GetPadded(-3.f),id,labels[item],style,true,EDirection::Horizontal));
      }
    }
    const int robotIds[]={kPitchWallE,kFormantWallE,kRobotStrength,kRobotMetal,kRobotClarity};
    const char* robotLabels[]={"PITCH","FORMANT","ROBOT","METAL","CLARITY"};
    for(int i=0;i<5;++i){
      const float x=18.f+3*188.f,y=320.f+i*34.f;
      const IRECT cell(x,y,x+180.f,y+32.f);
      graphics->AttachControl(new IPanelControl(cell,kPanel));
      graphics->AttachControl(new RVCSliderControl(cell.GetPadded(-3.f),robotIds[i],robotLabels[i],style,true,EDirection::Horizontal));
    }
    graphics->AttachControl(new ITextControl(IRECT(18,496,762,522),"SHARED SETTINGS",IText(12.f,kMuted,"Roboto-Regular",EAlign::Near)));
    for(int i=0;i<kSharedParameterCount;++i){
      const int item=i+kIndividualParameterCount;
      const int id=kSharedParameterIds[i];
      const float x=18.f+(i%4)*188.f, y=526.f+(i/4)*42.f;
      const IRECT cell(x,y,x+180.f,y+40.f);
      graphics->AttachControl(new IPanelControl(cell,kPanel));
      if(id==kF0Method){
        graphics->AttachControl(new ITextControl(IRECT(x+4,y,x+76,y+40.f),"F0 METHOD",IText(10.f,kMuted,"Roboto-Regular",EAlign::Near)));
        graphics->AttachControl(new IVMenuButtonControl(IRECT(x+78,y+2,x+176,y+38),id,"",style));
      }else{
        graphics->AttachControl(new RVCSliderControl(cell.GetPadded(-3.f),id,labels[item],style,true,EDirection::Horizontal));
      }
    }
    graphics->AttachControl(new IVToggleControl(IRECT(600,790,750,835),kEngine,"ENGINE",style));
  };
#endif
}

#if IPLUG_DSP
void RVCRealtime::OnReset()
{
  mDiagHostResets.fetch_add(1,std::memory_order_relaxed);
  const double sampleRate = GetSampleRate() > 0.0 ? GetSampleRate() : 48000.0;
  const int blockSize = std::max(1, GetBlockSize());
  mWorker.setSampleRate(sampleRate);
  ResizeBuffers(blockSize, sampleRate);
  mNativeVoice = std::make_unique<voicebank::NativeVoice>();
  mNativeVoice->prepare(static_cast<float>(sampleRate));
  mNativeLatency.store(mNativeVoice->maleLatency(),std::memory_order_release);
  mRobotLatency.store(mNativeVoice->robotLatency(),std::memory_order_release);
  mHoldEcho = std::make_unique<voicebank::HoldEcho>();
  mHoldEcho->prepare(static_cast<float>(sampleRate));
  mSourceTransition.prepare(static_cast<float>(sampleRate));
  mLastEchoState=0;mLastEchoGeneration=0;mLastEchoSource=-1;mOutputTransitionEpoch=0;
  mAudibleState.store(0, std::memory_order_release);
  if (mInitialReset) {
    mInitialReset = false;
    GetParam(kCharacter)->Set(0.0);
    std::string error;
    const bool valid=ValidateConfiguration(error);
    mRvcConfigValid.store(valid);
    GetParam(kEngine)->Set(1.0);
    if(!valid&&!mBundledRoot.empty()){std::lock_guard<std::mutex> lock(mStateMutex);mValidationMessage.Set(error.c_str());}
  }
  SyncParametersToWorker();
  const int latency = CalculateLatencyFrames(GetParam(kBlockMs)->Value());
  mTargetDelayFrames.store(latency, std::memory_order_relaxed);
  // Report selected-mode nominal group delay as in upstream RVC VST.
  // The host may restart processing when notified; do not request repeatedly.
  const int selected=GetParam(kEngine)->Bool()?mRequestedSlot.load():0;
  const int reported=selected==3?mNativeLatency.load():selected==4?mRobotLatency.load():selected==1||selected==2?latency:0;
  if(mReportedLatency.exchange(reported)!=reported){mDiagLatencyChanges.fetch_add(1,std::memory_order_relaxed);SetLatency(reported);}
}

void RVCRealtime::OnParamChange(const int paramIdx)
{
  if (paramIdx < 0 || paramIdx >= kNumParams)
    return;
  if (paramIdx == kCharacter) {
    mRequestedSlot.store(GetParam(kCharacter)->Int(), std::memory_order_relaxed);
    return;
  }
  if (paramIdx != kEngine) {
    for(const int id:kSharedParameterIds)if(id==paramIdx){mVoiceParamsDirty.store(true,std::memory_order_release);break;}
    const int active=mConfiguredSlot.load(std::memory_order_acquire);
    if(active>0){
      for(const int id:kVoiceParameterIds[active-1])
        if(id==paramIdx){mVoiceParamsDirty.store(true,std::memory_order_release);break;}
    }else if(mRequestedSlot.load(std::memory_order_acquire)==0){
      // A changed child parameter must be refreshed before reusing its warmup.
      for(const int id:kVoiceParameterIds[0])
        if(id==paramIdx){mVoiceParamsDirty.store(true,std::memory_order_release);break;}
    }
    return;
  }
  const double value = GetParam(paramIdx)->Value();
  mWorker.setParameter(rvc::kParamEngine, static_cast<float>(value));
  if (paramIdx == kEngine) {
    if (value >= 0.5) {
      std::string error;
      const bool valid=ValidateConfiguration(error);
      mRvcConfigValid.store(valid,std::memory_order_release);
      if (!valid) {
        {
          std::lock_guard<std::mutex> lock(mStateMutex);
          mValidationMessage.Set(error.c_str());
        }
        // RVC failure is not a native DSP failure; keep the master engine enabled.
        mWorkerGeneration.store(0, std::memory_order_release);
        mConfigurationDirty.store(true, std::memory_order_release);
        return;
      }
      {
        std::lock_guard<std::mutex> lock(mStateMutex);
        mValidationMessage.Set("");
      }
      mSavePathsPending.store(true, std::memory_order_release);
      // Persist on the idle thread, not in a host parameter callback.
      // The single official WorkerClient is started by ServiceWorkerSelection.
    } else {
      mWorkerGeneration.store(0, std::memory_order_release);
      mConfigurationDirty.store(true, std::memory_order_release);
    }
  }
 }

void RVCRealtime::ProcessBlock(sample** inputs, sample** outputs, const int nFrames)
{
  const bool diagnose=mControlOwner.load(std::memory_order_relaxed)&&nFrames>0&&NOutChansConnected()>0;
  float inputPeak=0;
  float leftPeak=0,rightPeak=0;
  const int inputChannels=NInChansConnected();
  const bool monoPrepared=diagnose&&inputChannels>0&&nFrames<=static_cast<int>(mMonoInput.size());
  if(diagnose&&inputChannels>0){
    for(int i=0;i<nFrames;++i){
      const float l=static_cast<float>(inputs[0][i]);
      const float r=inputChannels>1?static_cast<float>(inputs[1][i]):l;
      if(std::isfinite(l))leftPeak=std::max(leftPeak,std::abs(l));
      if(std::isfinite(r))rightPeak=std::max(rightPeak,std::abs(r));
      const float v=inputChannels==1?l:static_cast<float>(0.5*(inputs[0][i]+inputs[1][i]));
      if(std::isfinite(v))inputPeak=std::max(inputPeak,std::abs(v));
      if(monoPrepared)mMonoInput[static_cast<size_t>(i)]=inputChannels==1?static_cast<float>(0.5*(inputs[0][i]+inputs[0][i])):v;
    }
  }
  float peak=0;uint64_t clip=0,invalid=0;
  const auto measureOutput=[&](float v) noexcept {
    if(!std::isfinite(v)){++invalid;return;}
    const float a=std::abs(v);peak=std::max(peak,a);if(a>=1.0f)++clip;
  };
  auto finishDiagnostics=[&](bool alreadyMeasured=false) noexcept {
    if(!diagnose)return;
    if(!alreadyMeasured)for(int i=0;i<nFrames;++i)measureOutput(static_cast<float>(outputs[0][i]));
    auto updatePeak=[](std::atomic<float>& target,float value) noexcept {
      float old=target.load(std::memory_order_relaxed);
      while(value>old&&!target.compare_exchange_weak(old,value,std::memory_order_relaxed)){}
    };
    updatePeak(mDiagInputPeak,inputPeak);updatePeak(mDiagOutputPeak,peak);
    updatePeak(mDiagLeftPeak,leftPeak);updatePeak(mDiagRightPeak,rightPeak);
    mDiagInputChannels.store(inputChannels,std::memory_order_relaxed);
    if(inputChannels<=0)mDiagNoInputFrames.fetch_add(nFrames,std::memory_order_relaxed);
    if(inputChannels>1&&std::max(leftPeak,rightPeak)>=.01f&&inputPeak<.0001f)
      mDiagCancelledFrames.fetch_add(nFrames,std::memory_order_relaxed);
    mDiagBlocks.fetch_add(1,std::memory_order_relaxed);
    mDiagFrames.fetch_add(nFrames,std::memory_order_relaxed);
    if(inputPeak>=0.01f&&peak<0.0001f)mDiagQuietFrames.fetch_add(nFrames,std::memory_order_relaxed);
    mDiagClipSamples.fetch_add(clip,std::memory_order_relaxed);
    mDiagInvalidSamples.fetch_add(invalid,std::memory_order_relaxed);
  };
  mOutputSource = -1;
  mOutputGeneration = 0;
  mAuditRead.store(0,std::memory_order_relaxed);mAuditConverted.store(false,std::memory_order_relaxed);
  ProcessVoiceBlock(inputs, outputs, nFrames, monoPrepared);
  mAudibleState.store((mOutputGeneration<<3)|static_cast<uint64_t>(mOutputSource+1),std::memory_order_release);
  if(nFrames>0&&NOutChansConnected()>0)mAudioCallbackId.fetch_add(1,std::memory_order_relaxed);
  if (!mControlOwner.load(std::memory_order_acquire) || !mHoldEcho || nFrames <= 0 || NOutChansConnected() <= 0) { finishDiagnostics(); return; }
  // No input bus means silence. Do not let a transition anchor or a stale
  // echo history reintroduce samples after ProcessVoiceBlock cleared output.
  if(NInChansConnected()<=0){
    if(mLastEchoSource!=-1||mHoldEcho->active()){
      mHoldEcho->reset();mSourceTransition.reset();
      if(mNativeVoice)mNativeVoice->select(0);
      mLastEchoSource=-1;mLastEchoGeneration=0;mLastEchoState=0;++mOutputTransitionEpoch;
    }
    finishDiagnostics();return;
  }
  const uint64_t echoState=mHotkeyCapture.EchoState();
  const bool held=(echoState&1u)!=0 && NInChansConnected()>0;
  // A new hold or a different actual voice must not carry over old echo history.
  if(mOutputSource!=mLastEchoSource||mOutputGeneration!=mLastEchoGeneration||
     (held&&echoState!=mLastEchoState)){
    mHoldEcho->reset();++mOutputTransitionEpoch;
  }
  mLastEchoState=echoState;mLastEchoSource=mOutputSource;mLastEchoGeneration=mOutputGeneration;
  mHoldEcho->setParameters(float(GetParam(kEchoTime)->Value()),float(GetParam(kEchoLevel)->Value()/100.0),float(GetParam(kEchoFeedback)->Value()/100.0));
  float echoWetPeak=0;
  const int outputChannels=NOutChansConnected();
  for (int i = 0; i < nFrames; ++i) {
    const float dry=static_cast<float>(outputs[0][i]);
    const float effected=(held||mHoldEcho->active())?mHoldEcho->process(dry,held):dry;
    echoWetPeak=std::max(echoWetPeak,std::abs(effected-dry));
    const sample mono=static_cast<sample>(mSourceTransition.process(effected,mOutputSource,mOutputTransitionEpoch));
    for (int ch = 0; ch < outputChannels; ++ch) outputs[ch][i] = mono;
    if(diagnose)measureOutput(static_cast<float>(mono));
  }
  float previous=mDiagEchoWetPeak.load(std::memory_order_relaxed);
  while(echoWetPeak>previous&&!mDiagEchoWetPeak.compare_exchange_weak(previous,echoWetPeak,std::memory_order_relaxed)){}
  finishDiagnostics(true);
}

void RVCRealtime::ProcessVoiceBlock(sample** inputs, sample** outputs, const int nFrames, bool monoPrepared)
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
  if (!mControlOwner.load(std::memory_order_acquire)) { passthrough(); return; }
  const int target = std::clamp(mRequestedSlot.load(std::memory_order_relaxed), 0, kVoiceCount);

  // Restore official RVCRealtime.cpp ProcessBlock's bypass guards.
  // The existing mono-safe passthrough preserves the required mono output.
  if (nFrames > static_cast<int>(mMonoInput.size())) {
    passthrough();
    return;
  }

  const bool requested = GetParam(kEngine)->Bool();
  if (!requested) {
    if(mNativeVoice)mNativeVoice->select(0);
    passthrough();
    return;
  }

  if(!monoPrepared){
    const sample* inL = inputs[0];
    const sample* inR = inputs[nIn > 1 ? 1 : 0];
    for (int frame = 0; frame < nFrames; ++frame)
      mMonoInput[static_cast<size_t>(frame)] = static_cast<float>(0.5 * (inL[frame] + inR[frame]));
  }

  rvc::WorkerClient::AudioResult audio;
  uint64_t outputGeneration=0;
  if (target > 0 && target <= 2 && mConfiguredSlot.load(std::memory_order_acquire) == target) {
    const auto generation = mWorkerGeneration.load(std::memory_order_acquire);
    audio = mWorker.transferAudio(generation, mMonoInput.data(), mWetOutput.data(),
                                  static_cast<size_t>(nFrames));
    if (mRequestedSlot.load(std::memory_order_acquire) != target ||
        mConfiguredSlot.load(std::memory_order_acquire) != target ||
        mWorkerGeneration.load(std::memory_order_acquire) != generation) audio = {};
    else if (!mWorker.isCurrentGeneration(generation))
      audio = {0, mWorker.hasConvertedGeneration(generation)};
    else outputGeneration=generation;
  }

  mAuditRead.store(audio.read);mAuditConverted.store(audio.converted);
  if(audio.converted&&audio.read<static_cast<size_t>(nFrames))
    mDiagMissingFrames.fetch_add(static_cast<size_t>(nFrames)-audio.read,std::memory_order_relaxed);
  // Maintain the upstream dry delay continuously for intentional Mix changes.
  const int maxDelay = static_cast<int>(mDryDelay.size());
  const int delay = std::clamp(mTargetDelayFrames.load(std::memory_order_relaxed), 0, maxDelay - 1);
  const int readPosition = (mDryWritePosition + maxDelay - delay) % maxDelay;
  int write = mDryWritePosition;
  for (int frame = 0; frame < nFrames; ++frame) {
    mDryDelay[static_cast<size_t>(write)] = mMonoInput[frame];
    if (++write == maxDelay) write = 0;
  }

  if (target >= 3 && mNativeVoice) {
    const float mix=static_cast<float>(GetParam(kDryWet)->Value()/100.0);
    const float gain=static_cast<float>(std::pow(10.0,GetParam(kOutputGain)->Value()/20.0));
    mNativeVoice->process(target,mMonoInput.data(),mWetOutput.data(),nFrames,
      static_cast<float>(GetParam(target==4?kPitchWallE:kPitchJamesEarlJones)->Value()),
      std::clamp(static_cast<float>(GetParam(target==4?kFormantWallE:kFormantJamesEarlJones)->Value()),-12.f,12.f),mix,gain,
      float(GetParam(kRobotStrength)->Value()/100.0),float(GetParam(kRobotMetal)->Value()/100.0),float(GetParam(kRobotClarity)->Value()/100.0));
    for(int frame=0;frame<nFrames;++frame)
      for(int channel=0;channel<nOut;++channel)outputs[channel][frame]=mWetOutput[static_cast<size_t>(frame)];
    mOutputSource=mNativeVoice->ready()?target:0;
    mDryWritePosition=(mDryWritePosition+nFrames)%maxDelay;
    return;
  }
  if(mNativeVoice)mNativeVoice->select(0);
  if (target == 0) {
    mDryWritePosition = (mDryWritePosition + nFrames) % maxDelay;
    passthrough();
    return;
  }

  // User-requested dry output during model switching, including ring priming.
  // Resume wet output only after a full non-priming block from the new worker.
  if (!audio.converted || audio.read != static_cast<size_t>(nFrames)) {
    mDryWritePosition = (mDryWritePosition + nFrames) % maxDelay;
    passthrough();
    return;
  }

  // Reject an entire nonfinite converted block rather than emitting corrupted audio.
  for(int i=0;i<nFrames;++i)if(!std::isfinite(mWetOutput[i])){
    mDiagInvalidSamples.fetch_add(1,std::memory_order_relaxed);
    mDryWritePosition=(mDryWritePosition+nFrames)%maxDelay;
    passthrough();return;
  }
  mOutputSource = target;
  mOutputGeneration = outputGeneration;
  const float mix = static_cast<float>(GetParam(kDryWet)->Value() / 100.0);
  const float gain = static_cast<float>(std::pow(10.0, GetParam(kOutputGain)->Value() / 20.0));
  int read = readPosition;
  for (int frame = 0; frame < nFrames; ++frame) {
    const float wet = mWetOutput[static_cast<size_t>(frame)] * gain;
    const sample mono = static_cast<sample>(voicebank::protect(mDryDelay[static_cast<size_t>(read)] * (1.0f - mix) + wet * mix));
    if (++read == maxDelay) read = 0;
    for (int channel = 0; channel < nOut; ++channel)
      outputs[channel][frame] = mono;
  }
  mDryWritePosition = (mDryWritePosition + nFrames) % maxDelay;
}
#endif

void RVCRealtime::LoadHotkeyMapping()
{
  const auto path = SettingsFilePath(false);
  const wchar_t* names[] = {L"Original", L"Child", L"Girl", L"LowMale", L"Robot", L"Echo"};
  auto keys = voicebank::kDefaultHotkeys;
  for (unsigned i = 0; i < keys.size(); ++i)
    keys[i] = static_cast<int>(GetPrivateProfileIntW(L"Hotkeys", names[i], keys[i], path.c_str()));
  if (voicebank::ValidHotkeys(keys))
    mHotkeys = keys;
  mHotkeyCapture.Stop();
  mHotkeyStartFailed = false;
}

bool RVCRealtime::SetHotkeyMapping(const voicebank::HotkeyMapping& keys)
{
  if (!mControlOwner.load(std::memory_order_acquire) || !voicebank::ValidHotkeys(keys))
    return false;
  const auto path = SettingsFilePath(true);
  const wchar_t* names[] = {L"Original", L"Child", L"Girl", L"LowMale", L"Robot", L"Echo"};
  IniEntries entries;
  for (unsigned i=0;i<keys.size();++i)
    entries.emplace_back(names[i],std::to_wstring(keys[i]));
  // Start the new hook before reporting a saved mapping. Saving the same
  // mapping explicitly also re-registers a silently removed Windows hook.
  if (!mHotkeyCapture.Start(keys)) {
    mHotkeyStartFailed = !mHotkeyCapture.Start(mHotkeys);
    return false;
  }
  if (!SaveIniEntries(path,L"Hotkeys",entries)) {
    mHotkeyStartFailed = !mHotkeyCapture.Start(mHotkeys);
    return false;
  }
  mHotkeys = keys;
  mHotkeyStartFailed = false;
  return true;
}

bool RVCRealtime::AcquireControl()
{
  if (mControlOwner.load(std::memory_order_acquire)) return true;
  const auto now=GetTickCount64();
  if (mOwnerAttempted && now<mNextOwnerAttempt) return false;
  mOwnerAttempted=true;mNextOwnerAttempt=now+1000;
  if (!mInstanceLease.Acquire()) {
    mWasStandby=true;
    mSavePathsPending.store(false,std::memory_order_release);
    return false;
  }
  if (mWasStandby) {
    // A standby instance must not publish its stale paths or selection.
    mSavePathsPending.store(false,std::memory_order_release);
    LoadHtmlSettings(true);
    LoadHotkeyMapping();
    SetParameterValue(kCharacter,0.0);
    mRequestedSlot.store(0,std::memory_order_release);
    std::string error;
    mRvcConfigValid.store(ValidateConfiguration(error));
    GetParam(kEngine)->Set(1.0);
    SyncParametersToWorker();
    mWasStandby=false;
  }
  mControlOwner.store(true,std::memory_order_release);
  return true;
}

void RVCRealtime::RequestVoice(int slot)
{
  if(slot!=mRequestedSlot.load(std::memory_order_acquire)){
    SetParameterValue(kCharacter,static_cast<double>(slot)/kVoiceCount);
    return;
  }
  // Same key on a healthy voice never reloads. A terminal RVC error is an explicit retry.
  if(slot>=1&&slot<=2&&GetParam(kEngine)->Bool()&&mWorker.terminalErrorForGeneration(mWorkerGeneration.load())){
    mConfigurationDirty.store(true,std::memory_order_release);
    if(mLocalControl)mLocalControl->RecordDiagnostic("worker_retry_explicit slot="+std::to_string(slot));
  }
}

void RVCRealtime::PollHotkeys()
{
  if (!mControlOwner.load(std::memory_order_acquire)) return;
  // One attempt initially, and one on a detected thread exit. Do not
  // repeatedly block the host idle loop if Windows refuses registration.
  if (!mHotkeyCapture.Active() && !mHotkeyStartFailed)
    mHotkeyStartFailed = !mHotkeyCapture.Start(mHotkeys);
  if (!mHotkeyCapture.Active()) return;
  const int selected = mHotkeyCapture.TakeSelection();
  if (selected >= 0) RequestVoice(selected);
}

RVCRealtime::~RVCRealtime()
{
  mHotkeyCapture.Stop();
  mLocalControl.reset(); // close listener and join before Worker destruction
}

void RVCRealtime::ServiceLocalControl()
{
  if (!mControlOwner.load(std::memory_order_acquire)) return;
  if (!mLocalControl) {
    // Persist the four migrated parameters only, under the existing owner lease.
    // Do not overwrite any other INI values or an already acknowledged trial.
    bool maleMigrationOk=true;
    const bool maleMigration=!mBundledRoot.empty()&&ReadSetting(L"HtmlSaved")=="1"&&ReadSetting(L"MaleTuningRevision")!="jej-trial-v1";
    if(maleMigration){
      const auto entry=[this](int id){return std::make_pair(L"Param"+std::to_wstring(id),std::to_wstring(GetParam(id)->Value()));};
      maleMigrationOk=SaveIniEntries(SettingsFilePath(true),L"Paths",{
        entry(kPitchJamesEarlJones),entry(kFormantJamesEarlJones),entry(kIndexJamesEarlJones),entry(kRmsJamesEarlJones),
        {L"MaleTuningRevision",L"jej-trial-v1"}});
    }
    auto token=PrepareTanuesaHtml(mBundledRoot,mTanuesaDirectory,mTanuesaError,mTanuesaArgs);
    mLocalControl=std::make_unique<voicebank::LocalControl>(std::move(token));
    mLocalControl->RecordDiagnostic(mTanuesaError.empty()?"tanuesa_html ready":"tanuesa_html error="+mTanuesaError);
    if(maleMigration)mLocalControl->RecordDiagnostic(maleMigrationOk?"male_trial migrated":"male_trial migration_save_failed");
  }
  if (!mLocalControl) return;
  auto command = mLocalControl->Take();
  const char* result = nullptr;
  if (command.kind == voicebank::ControlCommand::Select) {
    const int before=mRequestedSlot.load(std::memory_order_acquire);
    RequestVoice(command.slot);
    const int after=mRequestedSlot.load(std::memory_order_acquire);
    // Record receipt separately from actual DSP/worker output. Do not log
    // capabilities or reload an already selected, healthy voice.
    mLocalControl->RecordDiagnostic("control_select requested="+std::to_string(command.slot)+
      " before="+std::to_string(before)+" after="+std::to_string(after)+
      " configured="+std::to_string(mConfiguredSlot.load())+
      " audible="+std::to_string(AudibleSlot(mAudibleState.load()))+
      " warmup="+StartupWarmupState()+" generation="+std::to_string(mWorkerGeneration.load())+
      " worker_status="+std::to_string(mWorker.status()));
    result = after==command.slot?"selected":"select_failed";
  } else if (command.kind == voicebank::ControlCommand::SaveKeys) {
    result = SetHotkeyMapping(command.keys) ? "saved" : "save_failed";
  } else if (command.kind == voicebank::ControlCommand::SaveSettings) {
    result = ApplyHtmlSettings(command) ? "settings_saved" : "settings_failed";
  }
  const auto settingsNow=GetTickCount64();
  if(command.kind==voicebank::ControlCommand::SaveSettings||settingsNow>=mNextSettingsPublish){
    mNextSettingsPublish=settingsNow+100;
    httplib::Params settings;
    {
      std::lock_guard<std::mutex> lock(mStateMutex);
      settings.emplace("bundled", mBundledRoot.empty()?"0":"1");
      settings.emplace("warmup", StartupWarmupState());
      settings.emplace("tanuesa_dir",mTanuesaDirectory);
      settings.emplace("tanuesa_args",mTanuesaArgs);
      settings.emplace("tanuesa_error",mTanuesaError);
      settings.emplace("root", mRvcRoot.Get());
      settings.emplace("python", mPythonPath.Get());
      for (int i = 0; i < kVoiceCount; ++i) {
        settings.emplace("model"+std::to_string(i), mModelPaths[i].Get());
        settings.emplace("index"+std::to_string(i), mIndexPaths[i].Get());
      }
      settings.emplace("detail", mValidationMessage.Get());
    }
    for (int i = 0; i < kNumParams; ++i)
      if (i != kCharacter) settings.emplace("p"+std::to_string(i), std::to_string(GetParam(i)->Value()));
    mLocalControl->PublishSettings(std::move(settings));
  }
  const int selected = mRequestedSlot.load(std::memory_order_acquire);
  const auto audibleState=mAudibleState.load(std::memory_order_acquire);
  const int audible=AudibleSlot(audibleState);
  const auto audibleGeneration=AudibleGeneration(audibleState);
  const auto generation=mWorkerGeneration.load(std::memory_order_acquire);
  const bool engine=GetParam(kEngine)->Bool();
  const bool active=engine && selected>0;
  const bool configured=active && selected<=2 && mConfiguredSlot.load(std::memory_order_acquire)==selected;
  const bool failed=(active&&selected<=2&&!mRvcConfigValid.load())||(configured && mWorker.errorForGeneration(generation));
  const int output=audible==selected && selected>0 && selected<=2 &&
      (!configured || audibleGeneration!=generation || !mWorker.isCurrentGeneration(generation)) ? -1 : audible;
  const bool nativeBypass=selected==4&&GetParam(kDryWet)->Value()==0.0&&output==0;
  const bool held=mHotkeyCapture.EchoHeld();
  const bool keyActive=mHotkeyCapture.Active();
  const auto keyError=mHotkeyCapture.Error();
  const bool terminal=configured&&mWorker.terminalErrorForGeneration(generation);
  const auto callbacks=mAudioCallbackId.load(std::memory_order_relaxed);
  const bool switching=active&&output!=selected&&!nativeBypass;
  // Never delay a meaningful state change or the first actual callback.
  // Limit only unchanged status snapshots and their diagnostic string allocations.
  const std::array<uint64_t,8> snapshot{audibleState,generation,
    static_cast<uint64_t>(selected),static_cast<uint64_t>(output+1),
    static_cast<uint64_t>(held)|(static_cast<uint64_t>(engine)<<1)|
      (static_cast<uint64_t>(switching)<<2)|(static_cast<uint64_t>(failed)<<3)|
      (static_cast<uint64_t>(terminal)<<4)|(static_cast<uint64_t>(keyActive)<<5),
    static_cast<uint64_t>(keyError),static_cast<uint64_t>(callbacks!=0),
    static_cast<uint64_t>(configured)};
  if(!result&&snapshot==mLastPublishedStatus&&settingsNow<mNextStatusPublish)return;
  mLastPublishedStatus=snapshot;mNextStatusPublish=settingsNow+25;
  mLocalControl->Publish(selected,held,mHotkeys,result,output,switching,failed,keyActive,keyError,
                         (configured?mWorker.auditAudio(generation):mWorker.auditAudio(0))+" actual_read="+std::to_string(configured?mAuditRead.load():0)+
                         " converted="+std::to_string(configured&&mAuditConverted.load()),
                         engine,terminal,callbacks);
}

// One persistent Python process; reuse the official last_rvc constructor
// when changing PTH/INDEX, and publish an explicit audio generation.
std::string RVCRealtime::StartupWarmupState() const
{
  if(!GetParam(kEngine)->Bool())return "off";
  if(!mRvcConfigValid.load())return "error";
  if(!mStartupWarmGeneration)return mWorkerStarted?"active":"pending";
  if(mWorker.isCurrentGeneration(mStartupWarmGeneration))return "ready";
  if(mWorker.errorForGeneration(mStartupWarmGeneration))return "error";
  return "loading";
}

void RVCRealtime::ServiceWorkerSelection()
{
  if (!mControlOwner.load(std::memory_order_acquire)) return;
  if (mConfigurationDirty.exchange(false, std::memory_order_acq_rel)) {
    mWorkerGeneration.store(0, std::memory_order_release);
    mConfiguredSlot.store(0, std::memory_order_release);
    mWorker.pauseModel();
    mWorker.setEnabled(false);
    mWorkerStarted = false;
    mStartupWarmGeneration = 0;
  }
  const bool enabled = GetParam(kEngine)->Bool();
  const int target = enabled ?
    std::clamp(mRequestedSlot.load(std::memory_order_acquire), 0, kVoiceCount) : 0;
#if IPLUG_DSP
  // iPlug2 SetLatency forwards kLatencyChanged to the host; idle thread only.
  // Use the selected mode, not temporary dry fallback, to avoid restart loops.
  const int reported=target==3?mNativeLatency.load():target==4?mRobotLatency.load():target==1||target==2?CalculateLatencyFrames(GetParam(kBlockMs)->Value()):0;
  if(mReportedLatency.exchange(reported)!=reported){mDiagLatencyChanges.fetch_add(1,std::memory_order_relaxed);SetLatency(reported);}
#endif
  if (!enabled) {
    if (mWorkerStarted) {
      mWorkerGeneration.store(0, std::memory_order_release);
      mConfiguredSlot.store(0, std::memory_order_release);
      mWorker.pauseModel();
      mWorker.setEnabled(false);
      mWorkerStarted = false;
    }
    mStartupWarmGeneration = 0;
    return;
  }
  // Native voices must not create, reload, or submit audio to an RVC model.
  if(target>=3){
    if(mConfiguredSlot.exchange(0)!=0||mStartupWarmGeneration){
      mWorkerGeneration.store(0,std::memory_order_release);
      mStartupWarmGeneration=0;
      if(mWorkerStarted)mWorker.pauseModel();
    }
    return;
  }
  if(!mRvcConfigValid.load(std::memory_order_acquire))return;
  // Start a single worker before any key press. Slot 1 is the provisional
  // prepared model; keep the actual selection and audible source at original.
  // Worker has no input while target==0, so only its existing synthetic
  // prewarm runs; no continuous inference or live microphone submission.
  if(target==0&&!mWorkerStarted){
    std::string error;
    if(!ValidateConfiguration(error))return;
    {
      std::lock_guard<std::mutex> lock(mStateMutex);
      mWorker.setPath(rvc::kStateRvcRoot,mRvcRoot.Get());
      mWorker.setPath(rvc::kStatePythonPath,mPythonPath.Get());
      ApplyVoiceParameters(0);
      mStartupWarmGeneration=mWorker.selectModel(mModelPaths[0].Get(),mIndexPaths[0].Get());
    }
    mWorker.setEnabled(true);
    mWorkerStarted=true;
    if(mLocalControl)mLocalControl->RecordDiagnostic("startup_prewarm requested slot=1 output=0");
    return;
  }
  if (target == mConfiguredSlot.load(std::memory_order_acquire)) {
    if(mVoiceParamsDirty.exchange(false,std::memory_order_acq_rel)){
      if(target>0)ApplyVoiceParameters(target-1);
      else if(mStartupWarmGeneration)ApplyVoiceParameters(0);
    }
    return;
  }
  mVoiceParamsDirty.exchange(false,std::memory_order_acq_rel);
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
    // Reuse the prepared first model (even if still loading) without a second
    // request. Other selections and warmup errors use the existing reload/retry.
    const bool reuseWarm=target==1&&mStartupWarmGeneration&&!mWorker.errorForGeneration(mStartupWarmGeneration);
    if(reuseWarm)
      generation=mStartupWarmGeneration;
    else
      generation=mWorker.selectModel(mModelPaths[target - 1].Get(), mIndexPaths[target - 1].Get());
    if(mLocalControl)mLocalControl->RecordDiagnostic("worker_select slot="+std::to_string(target)+
      " generation="+std::to_string(generation)+" reuse_prewarm="+std::to_string(reuseWarm)+
      " worker_status="+std::to_string(mWorker.status()));
    mStartupWarmGeneration=0;
  }
  mWorkerGeneration.store(generation, std::memory_order_release);
  mConfiguredSlot.store(target, std::memory_order_release);
  if (!mWorkerStarted) {
    mWorker.setEnabled(true);
    mWorkerStarted = true;
  }
}

void RVCRealtime::ServiceDiagnostics()
{
  if(!mLocalControl)return;
  const auto now=GetTickCount64();
  const auto keys=mHotkeyCapture.DiagnosticCounts();
  const auto selected=mRequestedSlot.load();
  const auto audibleState=mAudibleState.load(std::memory_order_acquire);
  const auto generation=mWorkerGeneration.load(std::memory_order_acquire);
  const bool active=selected>0&&GetParam(kEngine)->Bool();
  const auto audible=AudibleSlot(audibleState);
  const auto worker=active&&selected<=2?mWorker.status():rvc::kStatusOff;
  const bool currentOutput=selected==0?audible==0:active&&audible==selected&&(selected>=3||(generation!=0&&AudibleGeneration(audibleState)==generation&&mWorker.isCurrentGeneration(generation)));
  const auto echo=mHotkeyCapture.EchoState();
  auto record=[&](const std::string& row){mLocalControl->RecordDiagnostic(row);};
  for(unsigned i=0;i<keys.size();++i)if(keys[i]!=mDiagLastKeys[i]){
    record("hotkey slot="+std::to_string(i/2)+" F"+std::to_string(mHotkeys[i/2])+
      (i%2?" release":" press")+" count="+std::to_string(keys[i]-mDiagLastKeys[i]));
  }
  mDiagLastKeys=keys;
  if(echo!=mDiagLastEcho){record("echo state="+std::to_string(echo&1u)+" transition="+std::to_string(echo));mDiagLastEcho=echo;}
  if(selected!=mDiagLastSelected){record("selection slot="+std::to_string(selected));mDiagLastSelected=selected;mDiagSwitchTick=now;}
  if(audible!=mDiagLastAudible){record("output slot="+std::to_string(audible));mDiagLastAudible=audible;}
  if(mDiagSwitchTick&&currentOutput){record("switch_complete slot="+std::to_string(selected)+" ms="+std::to_string(now-mDiagSwitchTick));mDiagSwitchTick=0;}
  if(worker!=mDiagLastWorker){record("worker status="+std::to_string(worker)+" detail="+(active&&selected<=2?mWorker.statusText():std::string(selected==0?"Original":active?"Native DSP":"Engine off")));mDiagLastWorker=worker;}
  const int warmup=mStartupWarmGeneration?mWorker.status():-999;
  if(warmup!=mDiagLastWarmup){record("startup_prewarm state="+StartupWarmupState()+" worker="+std::to_string(warmup)+" detail="+(mStartupWarmGeneration?mWorker.statusText():std::string("inactive")));mDiagLastWarmup=warmup;}
  if(mDiagLastTick&&now-mDiagLastTick<250)return;
  const bool firstSnapshot=mDiagLastTick==0;
  const auto elapsed=mDiagLastTick?now-mDiagLastTick:0;mDiagLastTick=now;
  if(firstSnapshot)record("session_start auto_diagnostics=1 raw_audio=0 parameter_schema=formant-echo-robot-v4 parameter_count="+std::to_string(kNumParams));
  if(firstSnapshot||selected!=mDiagLastConfigured||mDiagLastSettingsTick==0||now-mDiagLastSettingsTick>=10000){
    std::string line="settings selected="+std::to_string(selected);
    for(int i=0;i<kNumParams;++i)line+=" p"+std::to_string(i)+"="+std::to_string(GetParam(i)->Value());
    record(line);mDiagLastConfigured=selected;mDiagLastSettingsTick=now;
  }
  const auto blocks=mDiagBlocks.exchange(0),frames=mDiagFrames.exchange(0);
  const auto quiet=mDiagQuietFrames.exchange(0),missing=mDiagMissingFrames.exchange(0);
  const auto clip=mDiagClipSamples.exchange(0),invalid=mDiagInvalidSamples.exchange(0);
  const auto in=mDiagInputPeak.exchange(0),out=mDiagOutputPeak.exchange(0);
  record("audio interval_ms="+std::to_string(elapsed)+" sample_rate="+std::to_string(GetSampleRate())+
    " blocks="+std::to_string(blocks)+" frames="+std::to_string(frames)+
    " input_peak="+std::to_string(in)+" output_peak="+std::to_string(out)+
    " suspected_quiet_frames="+std::to_string(quiet)+" missing_wet_frames="+std::to_string(missing)+
    " fullscale_samples="+std::to_string(clip)+" nonfinite_samples="+std::to_string(invalid)+
    " selected="+std::to_string(selected)+" output="+std::to_string(audible)+" worker="+std::to_string(worker)+
    " input_l_peak="+std::to_string(mDiagLeftPeak.exchange(0))+" input_r_peak="+std::to_string(mDiagRightPeak.exchange(0))+
    " input_channels="+std::to_string(mDiagInputChannels.load())+" no_input_frames="+std::to_string(mDiagNoInputFrames.exchange(0))+
    " downmix_cancelled_frames="+std::to_string(mDiagCancelledFrames.exchange(0))+" host_resets="+std::to_string(mDiagHostResets.load())+
    " echo_wet_peak="+std::to_string(mDiagEchoWetPeak.exchange(0))+" latency_changes="+std::to_string(mDiagLatencyChanges.load())+
    " "+mWorker.auditAudio(active?generation:0));
}

void RVCRealtime::OnIdle()
{
  const bool owner=AcquireControl();
  if (owner) {
    PollHotkeys();
    if (mSavePathsPending.exchange(false,std::memory_order_acq_rel) && !SaveUserConfiguration()) {
      std::lock_guard<std::mutex> lock(mStateMutex);
      mValidationMessage.Set("Cannot save settings.ini.");
    }
    ServiceLocalControl(); // apply HTML command
    ServiceWorkerSelection(); // before the editor-closed early return
    ServiceDiagnostics();
  } else {
    mSavePathsPending.store(false,std::memory_order_release);
  }
#if IPLUG_EDITOR
  if (GetUI() == nullptr)
    return;
  if (auto* url = GetUI()->GetControlWithTag(kCtrlControlURL))
    url->As<ITextControl>()->SetStr(!owner ? "Standby: control owned by another instance" :
      mLocalControl ? mLocalControl->URL().c_str() : "Control unavailable");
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
    status->As<ITextControl>()->SetStr(!owner ? "ORIGINAL ONLY" :
      mRequestedSlot.load()==0 ? "ORIGINAL" : !GetParam(kEngine)->Bool() ? "OFF" : mRequestedSlot.load()>=3 ? "NATIVE DSP" :
      validationMessage.empty() ? StatusName(mWorker.status()) : "CONFIG ERROR");
  if (auto* detail = GetUI()->GetControlWithTag(kCtrlStatusDetail)) {
    std::string message = mRequestedSlot.load()==0 ? "Original (no inference)" :
      !GetParam(kEngine)->Bool() ? "Engine off" : mRequestedSlot.load()>=3 ? "Native DSP (no RVC inference)" : validationMessage.empty() ? mWorker.statusText() : validationMessage;
    if(!validationMessage.empty()&&(mRequestedSlot.load()==0||!GetParam(kEngine)->Bool()))message += " / "+validationMessage;
    if (!owner) message = "Standby / lease error " + std::to_string(mInstanceLease.Error()) +
      " / waiting for control owner to release";
    else if (!mHotkeyCapture.Active()) message += " / Hotkey error " + std::to_string(mHotkeyCapture.Error());
    detail->As<ITextControl>()->SetStr(message.c_str());
  }
  if (auto* performance = GetUI()->GetControlWithTag(kCtrlPerformance)) {
    const bool current=mRequestedSlot.load()>0 && GetParam(kEngine)->Bool() && mWorker.isCurrentGeneration(mWorkerGeneration.load());
    performance->As<ITextControl>()->SetStrFmt(80, "%.0f ms / %.0f drop", current?mWorker.inferMs():0.f, current?mWorker.droppedBlocks():0.f);
  }
#endif
}

void RVCRealtime::OnUIOpen()
{
  Plugin::OnUIOpen(); // pushes current param values to the UI controls
  // Retry only on explicit editor reopen; preserve the fixed port.
  if (!mControlOwner.load(std::memory_order_acquire)) {mOwnerAttempted=false;mNextOwnerAttempt=0;}
  if (mLocalControl && mLocalControl->Port() <= 0) {
    mLocalControl.reset();
  }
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
  // Validate the complete state before making any changes.
  const int stateBytes=chunk.Size()-startPos;
  if(stateBytes<0)return -1;
  const int trailing=stateBytes%static_cast<int>(sizeof(double));
  if(trailing!=0 && trailing!=4)return -1;
  const int remaining=stateBytes-trailing;
  const int count=remaining/static_cast<int>(sizeof(double));
  if(count!=kLegacyParamCount&&count!=kPreviousIndependentParamCount&&count!=kEchoTime&&count!=kRobotStrength&&count!=kNumParams)return -1;
  std::vector<double> staged(static_cast<size_t>(count));
  for(auto& value:staged){startPos=chunk.Get(&value,startPos);if(startPos<0||!std::isfinite(value))return -1;}
  {
    std::lock_guard<std::mutex> lock(mStateMutex);
    for(int slot=0;slot<kVoiceCount;++slot){mModelPaths[slot].Set(models[slot].Get());mIndexPaths[slot].Set(indices[slot].Get());}
    mRvcRoot.Set(root.Get());mPythonPath.Set(python.Get());
  }
  mWorkerGeneration.store(0,std::memory_order_release);
  mConfigurationDirty.store(true,std::memory_order_release);
  if(count==kNumParams||count==kRobotStrength||count==kEchoTime){
    for(int i=0;i<count;++i)GetParam(i)->Set(std::clamp(staged[i],GetParam(i)->GetMin(),GetParam(i)->GetMax()));
  }else{
    for(int i=0;i<kLegacyParamCount;++i)if(i!=kFormant)GetParam(i)->Set(std::clamp(staged[i],GetParam(i)->GetMin(),GetParam(i)->GetMax()));
    ResetFormantTrialDefaults();
  }
  // Upgrade old host state without resetting other parameters.
  if (!mBundledRoot.empty()) {
    if (ParentDirectory(models[2].Get()) != JoinPath(mBundledRoot,"models\\JamesEarlJones")) GetParam(kPitchJamesEarlJones)->Set(-8.0);
    if (ParentDirectory(models[3].Get()) != JoinPath(mBundledRoot,"models\\WallE")) GetParam(kPitchWallE)->Set(0.0);
  }
  // Explicit HTML settings are persistent, even when the host restores an older chunk.
  LoadHtmlSettings();
  GetParam(kCharacter)->Set(0.0);
  // Arm the engine; original output does not require a Python worker.
  std::string error;
  mRvcConfigValid.store(ValidateConfiguration(error));
  GetParam(kEngine)->Set(1.0);
  SyncParametersToWorker();
  UpdateFileLabels();
  return startPos;
}

void RVCRealtime::ApplyVoiceParameters(int slot)
{
  // Transport uses upstream IDs 1..11; slot-specific host IDs never go to IPC.
  for(int i=0;i<kVoiceParameterCount;++i){
    double value=GetParam(kVoiceParameterIds[slot][i])->Value();
    if(i==9)value/=100.0;
    mWorker.setParameter(static_cast<rvc::ParameterId>(i+1),static_cast<float>(value));
  }
  const int latency=CalculateLatencyFrames(GetParam(kBlockMs)->Value());
  mTargetDelayFrames.store(latency,std::memory_order_release);
}

void RVCRealtime::ResetFormantTrialDefaults()
{
  for(int slot=0;slot<kVoiceCount;++slot)
    GetParam(kVoiceParameterIds[slot][1])->Set(kFormantTrialDefaults[slot]);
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
  // CPython 3.12.10 Objects/floatobject.c:1087-1094 (PSF license).
  // Adapted only for C++ std:: qualification and the existing frame calculation.
  // See CPython-LICENSE.txt in the distribution Licenses directory.
  const double x = blockMs / 1000.0 * sampleRate / zc;
  double rounded = std::round(x);
  if (std::fabs(x-rounded) == 0.5)
      rounded = 2.0*std::round(x/2.0);
  const int block = static_cast<int>(rounded * zc);
  return block * 2;
}

void RVCRealtime::ResizeBuffers(const int blockSize, const double sampleRate)
{
  const size_t scratch = static_cast<size_t>(std::max(blockSize, 131072));
  mMonoInput.assign(scratch, 0.0f);
  mWetOutput.assign(scratch, 0.0f);
  mDryDelay.assign(static_cast<size_t>(std::max(1.0, sampleRate * 4.0)), 0.0f);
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
  if(!mBundledRoot.empty()) return;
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
  if(!mBundledRoot.empty()) return;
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
  if(!mBundledRoot.empty()) return;
  {
    std::lock_guard<std::mutex> lock(mStateMutex);
    mModelPaths[EditSlot()].Set(path);
  }
  StopEngineForPathChange();
  UpdateFileLabels();
}

void RVCRealtime::SetIndexPath(const char* path)
{
  if(!mBundledRoot.empty()) return;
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
  for (int slot = 0; slot < 2; ++slot) {
    if (!PathIsFile(models[slot])) { error = "Select an RVC .pth for every character."; return false; }
    if (!PathIsFile(indices[slot])) { error = "Select an INDEX for every character."; return false; }
  }
  error.clear();
  return true;
}

// Browser settings use the same IParam constraints and Win32 INI section API
// as the existing plugin and hotkey configuration.
namespace {
bool ReadHtmlNumber(const std::string& value, double& result)
{
  const auto parsed = std::from_chars(value.data(), value.data()+value.size(), result);
  return parsed.ec == std::errc{} && parsed.ptr == value.data()+value.size() && std::isfinite(result);
}
bool HtmlPath(const std::string& path)
{
  if (path.empty() || path.size() > 2048) return false;
  if (std::any_of(path.begin(), path.end(), [](unsigned char c){return c < 32 || c == '"';})) return false;
  return std::filesystem::path(UTF8AsUTF16(path.c_str()).Get()).is_absolute();
}
}

void RVCRealtime::LoadHtmlSettings(bool loadLegacyPaths)
{
  const bool htmlSaved=ReadSetting(L"HtmlSaved") == "1";
  if (!mBundledRoot.empty()) LoadBundledPaths();
  else if (loadLegacyPaths || htmlSaved) LoadUserConfiguration();
  // Apply the revised male-only trial once to old saved configurations.
  // No other voice or common parameter is changed by this revision.
  const bool maleTrial=!mBundledRoot.empty()&&ReadSetting(L"MaleTuningRevision")!="jej-trial-v1";
  const auto applyMaleTrial=[&](){
    if(!maleTrial)return;
    GetParam(kPitchJamesEarlJones)->Set(-8.0);
    GetParam(kFormantJamesEarlJones)->Set(0.0);
    GetParam(kIndexJamesEarlJones)->Set(0.50);
    GetParam(kRmsJamesEarlJones)->Set(0.25);
  };
  if (!htmlSaved) {applyMaleTrial();return;}
  const bool current=ReadSetting(L"VoiceParameterRevision")=="formant-only-v1";
  if(!current)ResetFormantTrialDefaults();
  for (int i = 0; i < kNumParams; ++i) {
    // Old INI IDs 0..21 remain stable. Former duplicate IDs are ignored.
    // Never overwrite existing Pitch, INDEX or RMS Mix as part of this migration.
    if(i>=kRobotStrength&&ReadSetting(L"RobotParameterRevision")!="robot-v1")continue;
    if(i>=kEchoTime&&i<kRobotStrength&&ReadSetting(L"EchoParameterRevision")!="echo-v1")continue;
    if(!current && (i>=kLegacyParamCount || i==kFormant))continue;
    if (i == kCharacter || i == kEngine) continue;
    if (!mBundledRoot.empty() && ReadSetting(L"VoiceModelRevision") != "jej-walle-v1") {
      if (i == kPitchJamesEarlJones) { GetParam(i)->Set(-8.0); continue; }
      if (i == kPitchWallE) { GetParam(i)->Set(0.0); continue; }
    }
    const auto key = L"Param" + std::to_wstring(i);
    double value = 0;
    if (ReadHtmlNumber(ReadSetting(key.c_str()), value) &&
        value >= GetParam(i)->GetMin() && value <= GetParam(i)->GetMax())
      GetParam(i)->Set(value);
  }
  applyMaleTrial();
}

bool RVCRealtime::ApplyHtmlSettings(const voicebank::ControlCommand& command)
{
  if (!mControlOwner.load(std::memory_order_acquire)) return false;
  const auto fail = [this](const char* message) {
    std::lock_guard<std::mutex> lock(mStateMutex);
    mValidationMessage.Set(message);
    return false;
  };
  const auto get = [&](const std::string& key) -> std::string {
    const auto range = command.settings.equal_range(key);
    if (range.first == range.second || std::next(range.first) != range.second) return {};
    return range.first->second;
  };
  const std::string root = mBundledRoot.empty()?TrimTrailingSeparators(get("root")):mBundledRoot;
  std::string python = mBundledRoot.empty()?get("python"):JoinPath(root,"runtime\\python.exe");
  if (python.empty()&&!root.empty()) python = JoinPath(root, "runtime\\python.exe");
  std::array<std::string,kVoiceCount> models, indices;
  std::array<double,kNumParams> values{};
  for (int i = 0; i < kVoiceCount; ++i) {
    if(mBundledRoot.empty()){
      models[i] = get("model"+std::to_string(i));
      indices[i] = get("index"+std::to_string(i));
    }else{
      static constexpr const char* names[]={"Roo","D","JamesEarlJones","WallE"};
      const auto folder=JoinPath(root,("models\\"+std::string(names[i])).c_str());
      models[i]=JoinPath(folder,"model.pth"); indices[i]=JoinPath(folder,"model.index");
    }
  }
  bool pathsChanged=false;
  {
    std::lock_guard<std::mutex> lock(mStateMutex);
    pathsChanged=root!=mRvcRoot.Get()||python!=mPythonPath.Get();
    for(int i=0;i<kVoiceCount;++i)pathsChanged=pathsChanged||models[i]!=mModelPaths[i].Get()||indices[i]!=mIndexPaths[i].Get();
  }
  // Never allow a new invalid executable/model path. When existing RVC files
  // are missing, native DSP settings remain editable without changing paths.
  std::string pathError;
  if (!HtmlPath(root) || !PathIsDirectory(root) ||
      !PathIsFile(JoinPath(root,"infer\\rtrvc.py")) ||
      !PathIsFile(JoinPath(root,"configs\\config.py"))) pathError="Invalid RVC package folder.";
  else if (!HtmlPath(python) || !PathIsFile(python) || !Is64BitExecutable(python)) pathError="Invalid 64-bit Python executable.";
  else for(int i=0;i<2;++i)if(!HtmlPath(models[i])||!HtmlPath(indices[i])||
      !PathIsFile(models[i])||!PathIsFile(indices[i])){pathError="PTH or INDEX file missing for child/girl.";break;}
  if(pathsChanged&&!pathError.empty())return fail(pathError.c_str());
  for (int i = 0; i < kNumParams; ++i) {
    if (i == kCharacter) continue;
    if (!ReadHtmlNumber(get("p"+std::to_string(i)),values[i]) ||
        values[i] < GetParam(i)->GetMin() || values[i] > GetParam(i)->GetMax())
      return fail("Parameter value outside the existing plugin range.");
  }
  // Stage the complete HTML configuration while preserving other INI data.
  const auto settingsPath = SettingsFilePath(true);
  IniEntries entries;
  const auto add = [&](const std::wstring& key, const std::string& value) {
    entries.emplace_back(key,UTF8AsUTF16(value.c_str()).Get());
  };
  add(L"RvcRoot",root); add(L"PythonPath",python);
  for (int i = 0; i < kVoiceCount; ++i) {
    add(L"ModelPath"+std::to_wstring(i+1),models[i]);
    add(L"IndexPath"+std::to_wstring(i+1),indices[i]);
  }
  for (int i = 0; i < kNumParams; ++i)
    if (i != kCharacter && i != kEngine) add(L"Param"+std::to_wstring(i),std::to_string(values[i]));
  add(L"HtmlSaved","1");
  add(L"VoiceParameterRevision","formant-only-v1");
  add(L"EchoParameterRevision","echo-v1");
  add(L"RobotParameterRevision","robot-v1");
  add(L"MaleTuningRevision","jej-trial-v1");
  if (!mBundledRoot.empty()) add(L"VoiceModelRevision","jej-walle-v1");
  if (!SaveIniEntries(settingsPath,L"Paths",entries))
    return fail("Cannot save settings.ini; previous settings retained.");
  {
    std::lock_guard<std::mutex> lock(mStateMutex);
    mRvcRoot.Set(root.c_str()); mPythonPath.Set(python.c_str());
    for (int i = 0; i < kVoiceCount; ++i) {
      mModelPaths[i].Set(models[i].c_str()); mIndexPaths[i].Set(indices[i].c_str());
    }
    mModelBrowseDirectory.Set(root.c_str()); mIndexBrowseDirectory.Set(root.c_str());
    mValidationMessage.Set(pathError.c_str());
  }
  mRvcConfigValid.store(pathError.empty(),std::memory_order_release);
  if (pathsChanged) {
    // Reuse the existing path-change lifecycle, starting again in original mode.
    SetParameterValue(kCharacter,0.0);
    StopEngineForPathChange();
  }
  for (int i = 1; i < kNumParams; ++i) {
    if (i == kCharacter || GetParam(i)->Value() == values[i]) continue;
    SetParameterValue(i,GetParam(i)->ToNormalized(values[i]));
    SendParameterValueFromAPI(i,GetParam(i)->Value(),false);
  }
  if (GetParam(kEngine)->Bool() != (values[kEngine] >= 0.5)) {
    SetParameterValue(kEngine,values[kEngine]);
    SendParameterValueFromAPI(kEngine,GetParam(kEngine)->Value(),false);
  }
  UpdateFileLabels();
  return true;
}

void RVCRealtime::LoadBundledPaths()
{
  std::lock_guard<std::mutex> lock(mStateMutex);
  static constexpr const char* names[]={"Roo","D","JamesEarlJones","WallE"};
  mRvcRoot.Set(mBundledRoot.c_str());
  mPythonPath.Set(JoinPath(mBundledRoot,"runtime\\python.exe").c_str());
  for(int i=0;i<kVoiceCount;++i){
    const auto folder=JoinPath(mBundledRoot,("models\\"+std::string(names[i])).c_str());
    mModelPaths[i].Set(JoinPath(folder,"model.pth").c_str());
    mIndexPaths[i].Set(JoinPath(folder,"model.index").c_str());
  }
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

bool RVCRealtime::SaveUserConfiguration() const
{
  if (!mControlOwner.load(std::memory_order_acquire)) return false;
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
  IniEntries entries;
  const auto add=[&](const std::wstring& key,const std::string& value){
    entries.emplace_back(key,UTF8AsUTF16(value.c_str()).Get());
  };
  add(L"RvcRoot",root);add(L"PythonPath",python);
  for(int slot=0;slot<kVoiceCount;++slot){
    add(L"ModelPath"+std::to_wstring(slot+1),models[slot]);
    add(L"IndexPath"+std::to_wstring(slot+1),indices[slot]);
  }
  return SaveIniEntries(SettingsFilePath(true),L"Paths",entries);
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
