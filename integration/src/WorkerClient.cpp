#include "WorkerClient.hpp"
#include "config.h"

#if !defined(_WIN32)
#error RVC Realtime worker bridge currently targets Windows.
#endif

#include <windows.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <iomanip>
#include <filesystem>
#include <sstream>

namespace rvc {
namespace {

// EVALUATION ONLY: absolute Worker deadline from RVC-Web-Runtime client.ts
// bed1e46d1a4e0ba8a47dd13975a467e5e8c88d62; finite startup retry policy from
// Supervisor options.py/process.py abc60468ea4b78c446cf3a194f6fccb83d90f670.
// These reference values are NOT official RVC VST settings.
#ifndef RVC_AUDIT_LOAD_TIMEOUT_MS
#define RVC_AUDIT_LOAD_TIMEOUT_MS 300000
#endif
constexpr auto kLoadTimeout = std::chrono::milliseconds(RVC_AUDIT_LOAD_TIMEOUT_MS);
constexpr unsigned kStartRetries = 3;
constexpr uint32_t kMagic = 0x50564352; // RVCP
constexpr uint32_t kProtocolVersion = 2;
constexpr uint32_t kCommandOffset = 68;
constexpr uint32_t kCommandInfer = 0;
constexpr uint32_t kCommandReload = 1;
constexpr uint32_t kCommandStop = 2;
constexpr uint32_t kHeaderBytes = 4096;
constexpr uint32_t kMaxFrames = 131072;
constexpr uint32_t kMapBytes = kHeaderBytes + kMaxFrames * sizeof(float) * 2;
constexpr uint32_t kInputOffset = kHeaderBytes;
constexpr uint32_t kOutputOffset = kHeaderBytes + kMaxFrames * sizeof(float);
constexpr uint32_t kStatusTextOffset = 128;
constexpr uint32_t kStatusTextBytes = 512;

template <typename T>
void writeAt(void* const base, const std::size_t offset, const T value)
{
    std::memcpy(static_cast<unsigned char*>(base) + offset, &value, sizeof(T));
}

template <typename T>
T readAt(const void* const base, const std::size_t offset)
{
    T value {};
    std::memcpy(&value, static_cast<const unsigned char*>(base) + offset, sizeof(T));
    return value;
}

std::wstring utf8ToWide(const std::string& text)
{
    if (text.empty())
        return {};
    const int length = MultiByteToWideChar(CP_UTF8, 0, text.c_str(), -1, nullptr, 0);
    std::wstring result(static_cast<std::size_t>(length), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text.c_str(), -1, result.data(), length);
    if (!result.empty() && result.back() == L'\0')
        result.pop_back();
    return result;
}

std::string wideToUtf8(const std::wstring& text)
{
    if (text.empty())
        return {};
    const int length = WideCharToMultiByte(CP_UTF8, 0, text.c_str(), -1, nullptr, 0, nullptr, nullptr);
    std::string result(static_cast<std::size_t>(length), '\0');
    WideCharToMultiByte(CP_UTF8, 0, text.c_str(), -1, result.data(), length, nullptr, nullptr);
    if (!result.empty() && result.back() == '\0')
        result.pop_back();
    return result;
}

std::wstring moduleDirectory()
{
    static int moduleAnchor = 0;
    HMODULE module = nullptr;
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                            reinterpret_cast<LPCWSTR>(&moduleAnchor), &module))
        return {};
    std::vector<wchar_t> path(32768, L'\0');
    const DWORD length = GetModuleFileNameW(module, path.data(), static_cast<DWORD>(path.size()));
    if (length == 0 || length >= path.size())
        return {};
    std::wstring result(path.data(), length);
    const std::size_t separator = result.find_last_of(L"\\/");
    return separator == std::wstring::npos ? std::wstring() : result.substr(0, separator);
}

bool isFile(const std::wstring& path)
{
    const DWORD attributes = GetFileAttributesW(path.c_str());
    return attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_DIRECTORY) == 0;
}

std::wstring workerScriptPath()
{
    const std::wstring directory = moduleDirectory();
    if (directory.empty())
        return {};
    const std::wstring relativeWorker = utf8ToWide(RVC_WORKER_RELATIVE_PATH);
    const std::wstring vst2Resources = utf8ToWide(RVC_VST2_RESOURCES_DIR);

    const std::wstring vst3Path = directory + L"\\..\\Resources\\" + relativeWorker;
    if (isFile(vst3Path))
        return vst3Path;

    const std::wstring vst2Path = directory + L"\\" + vst2Resources + L"\\" + relativeWorker;
    if (isFile(vst2Path))
        return vst2Path;

    return {};
}

bool ensureDirectory(const std::wstring& path, std::string& error)
{
    if (CreateDirectoryW(path.c_str(), nullptr) != FALSE)
        return true;
    const DWORD code = GetLastError();
    if (code == ERROR_ALREADY_EXISTS) {
        const DWORD attributes = GetFileAttributesW(path.c_str());
        if (attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_DIRECTORY) != 0)
            return true;
    }
    error = "Cannot create " + wideToUtf8(path) + " (Windows error " + std::to_string(code) + ")";
    return false;
}

std::wstring temporaryLogDirectory(std::string& error)
{
    std::vector<wchar_t> temporaryPath(32768, L'\0');
    const DWORD length = GetTempPathW(static_cast<DWORD>(temporaryPath.size()), temporaryPath.data());
    if (length == 0 || length >= temporaryPath.size()) {
        error = "Windows temporary directory is unavailable (Windows error " + std::to_string(GetLastError()) + ")";
        return {};
    }

    std::wstring productDirectory(temporaryPath.data(), length);
    if (!productDirectory.empty() && productDirectory.back() != L'\\')
        productDirectory += L'\\';
    productDirectory += L"RVCRealtime";
    if (!ensureDirectory(productDirectory, error))
        return {};

    const std::wstring logDirectory = productDirectory + L"\\logs";
    if (!ensureDirectory(logDirectory, error))
        return {};
    return logDirectory;
}

std::string jsonEscape(const std::string& text)
{
    std::ostringstream out;
    for (const unsigned char ch : text) {
        switch (ch) {
        case '\\': out << "\\\\"; break;
        case '"': out << "\\\""; break;
        case '\n': out << "\\n"; break;
        case '\r': out << "\\r"; break;
        case '\t': out << "\\t"; break;
        default:
            if (ch < 0x20)
                out << "\\u" << std::hex << std::setw(4) << std::setfill('0') << static_cast<int>(ch);
            else
                out << static_cast<char>(ch);
        }
    }
    return out.str();
}

std::string quoteArg(const std::string& text)
{
    return "\"" + text + "\"";
}

} // namespace

struct WorkerClient::Ipc {
    HANDLE mapping = nullptr;
    HANDLE requestEvent = nullptr;
    HANDLE responseEvent = nullptr;
    HANDLE process = nullptr;
    HANDLE processThread = nullptr;
    HANDLE job = nullptr;
    bool stopping = false;
    void* view = nullptr;
    std::string mapName;
    std::string requestName;
    std::string responseName;
    std::string configPath;
    uint32_t sequence = 0;

    ~Ipc()
    {
        if (job != nullptr)
            CloseHandle(job); // JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE
        if (view != nullptr)
            UnmapViewOfFile(view);
        if (mapping != nullptr)
            CloseHandle(mapping);
        if (requestEvent != nullptr)
            CloseHandle(requestEvent);
        if (responseEvent != nullptr)
            CloseHandle(responseEvent);
        if (processThread != nullptr)
            CloseHandle(processThread);
        if (process != nullptr)
            CloseHandle(process);
    }
};

std::string WorkerClient::bundledRvcRoot()
{
    const auto directory=moduleDirectory();
    if(directory.empty()) return {};
    const auto resources=std::filesystem::path(directory).parent_path()/L"Resources";
    const auto root=resources/L"RVC";
    // A marker prevents falling back to stale absolute paths if the bundle is incomplete.
    std::error_code ec;
    if(!isFile((resources/L"portable-rvc.marker").wstring()) &&
       !std::filesystem::is_directory(root,ec)) return {};
    return wideToUtf8(root.wstring());
}

WorkerClient::WorkerClient()
{
    parameters_[kParamPitch].store(12.0f);
    parameters_[kParamFormant].store(0.0f);
    parameters_[kParamIndexRate].store(0.0f);
    parameters_[kParamRmsMix].store(0.5f);
    parameters_[kParamThreshold].store(-60.0f);
    parameters_[kParamBlockMs].store(130.0f);
    parameters_[kParamCrossfadeMs].store(80.0f);
    parameters_[kParamExtraMs].store(2000.0f);
    parameters_[kParamF0Method].store(0.0f);

    paths_.model = RVC_DEFAULT_MODEL;
    paths_.index = RVC_DEFAULT_INDEX;
    paths_.rvcRoot = RVC_DEFAULT_ROOT;
    paths_.python = RVC_DEFAULT_PYTHON;

    thread_ = std::thread(&WorkerClient::threadMain, this);
}

WorkerClient::~WorkerClient()
{
    stopRequested_.store(true, std::memory_order_release);
    if (thread_.joinable())
        thread_.join();
}

void WorkerClient::setEnabled(const bool enabled) noexcept
{
    if (enabled_.exchange(enabled, std::memory_order_acq_rel) != enabled)
        configVersion_.fetch_add(1, std::memory_order_release);
}

void WorkerClient::setSampleRate(const double sampleRate) noexcept
{
    if (std::abs(sampleRate_.load(std::memory_order_relaxed) - sampleRate) > 0.5) {
        sampleRate_.store(sampleRate, std::memory_order_relaxed);
        configVersion_.fetch_add(1, std::memory_order_release);
    }
}

void WorkerClient::setParameter(const ParameterId id, const float value) noexcept
{
    if (id >= kParameterCount)
        return;
    const float old = parameters_[id].exchange(value, std::memory_order_relaxed);
    if ((id == kParamBlockMs || id == kParamCrossfadeMs || id == kParamExtraMs) && std::abs(old - value) > 0.01f)
        configVersion_.fetch_add(1, std::memory_order_release);
}

void WorkerClient::setPath(const StateId id, const char* const value)
{
    if (value == nullptr)
        return;
    std::lock_guard<std::mutex> lock(pathsMutex_);
    switch (id) {
    case kStateModelPath: paths_.model = value; break;
    case kStateIndexPath: paths_.index = value; break;
    case kStateRvcRoot: paths_.rvcRoot = value; break;
    case kStatePythonPath: paths_.python = value; break;
    default: return;
    }
    configVersion_.fetch_add(1, std::memory_order_release);
}

void WorkerClient::invalidateAudio() noexcept
{
    readyModelVersion_.store(0, std::memory_order_release);
}
uint64_t WorkerClient::selectModel(const char* model, const char* index)
{
    std::lock_guard<std::mutex> lock(pathsMutex_);
    invalidateAudio();
    paths_.model = model;
    paths_.index = index;
    const auto version = modelVersion_.fetch_add(1, std::memory_order_acq_rel) + 1;
    paused_.store(false, std::memory_order_release);
    return version;
}
void WorkerClient::pauseModel() noexcept
{
    paused_.store(true, std::memory_order_release);
    invalidateAudio();
}
void WorkerClient::resetAudio(uint64_t generation, uint64_t configVersion)
{
    std::lock_guard<std::mutex> lock(audioResetMutex_);
    inputRing_.resetUnsafe();
    outputRing_.resetUnsafe();
    audioOverflow_.store(false, std::memory_order_release);
    // GStreamer queue min-threshold: wait for real data, not synthetic zeros.
    // Preserve the existing two-block latency target; do not consume the
    // converted reserve until the complete threshold is present.
    // https://gstreamer.freedesktop.org/documentation/coreelements/queue.html
    primeRemaining_ = latencyFrames_.load(std::memory_order_relaxed);
    if (convertedGeneration_.load(std::memory_order_acquire) != generation ||
        readyConfigVersion_.load(std::memory_order_acquire) != configVersion)
        convertedGeneration_.store(0, std::memory_order_release);
    readyConfigVersion_.store(configVersion, std::memory_order_release);
    if (!paused_.load(std::memory_order_acquire) &&
        generation == modelVersion_.load(std::memory_order_acquire) &&
        configVersion == configVersion_.load(std::memory_order_acquire))
        readyModelVersion_.store(generation, std::memory_order_release);
}
WorkerClient::AudioResult WorkerClient::transferAudio(uint64_t generation, const float* input, float* output, std::size_t count) noexcept
{
    std::unique_lock<std::mutex> lock(audioResetMutex_, std::try_to_lock);
    uint64_t queued=0,inputQueued=0;
    const auto trace=[&](uint64_t reason,size_t got,size_t prime) noexcept -> AudioResult {
        const auto started=auditStart_.load(std::memory_order_acquire);
        const auto now=GetTickCount64();
        auditReason_.store(reason);auditGot_.store(got);auditPrime_.store(prime);
        auditOut_.store(queued);auditIn_.store(inputQueued);
        auditInFlight_.store(started?1+now-started:0);
        auditLastCompleted_.store(auditCompleted_.load());
        auditLastRoundTrip_.store(auditRoundTrip_.load());
        auditInfer_.store(inferMs_.load());
        auditGeneration_.store(generation);auditDrops_.store(droppedBlocks_.load());
        return {got,hasConvertedGeneration(generation)};
    };
    if (!lock) return trace(1,0,0);
    queued=outputRing_.readable();inputQueued=inputRing_.readable();
    if (!isCurrentGeneration(generation)) return trace(audioOverflow_.load()?2:3,0,0);
    // AutoGavy/RVC 9e18532: reject discontinuous input and invalidate
    // queued audio after overflow. Existing resetAudio/reloadModel owns
    // both ring resets and the Python stream reset (no new IPC command).
    if (inputRing_.writable() < count || inputRing_.push(input, count) != count) {
        audioOverflow_.store(true, std::memory_order_release);
        droppedBlocks_.fetch_add(1, std::memory_order_relaxed);
        return trace(4,0,0);
    }
    // One consumer owns the read cursor under audioResetMutex_. The
    // producer only appends; no fake samples or partial startup reads.
    queued = outputRing_.readable();
    if (primeRemaining_ != 0 && queued < std::max(primeRemaining_, count))
        return trace(6,0,primeRemaining_);
    // Never consume partial output: re-prime before resuming converted audio.
    if (queued < count) {
        primeRemaining_ = latencyFrames_.load(std::memory_order_relaxed);
        return trace(7,0,primeRemaining_);
    }
    const size_t got = outputRing_.pop(output, count);
    if (!isCurrentGeneration(generation)) return trace(5,0,primeRemaining_);
    if (got == count && count != 0) {
        primeRemaining_ = 0;
        convertedGeneration_.store(generation, std::memory_order_release);
    }
    return trace(got<count?7:8,got,primeRemaining_);
}
bool WorkerClient::errorForGeneration(uint64_t generation) const noexcept
{
    return generation!=0 && status()==kStatusError &&
        errorModel_.load(std::memory_order_acquire)==generation &&
        errorConfig_.load(std::memory_order_acquire)==configVersion_.load(std::memory_order_acquire);
}
std::string WorkerClient::auditAudio(uint64_t generation) const
{
    if(!generation||auditGeneration_.load(std::memory_order_acquire)!=generation)
        return "reason=0 got=0 prime=0 queued=0 input=0 inflight_ms_plus1=0 completed=0 last_roundtrip_ms=0 last_infer_ms=0 generation=0 dropped=0";
    return auditAudio();
}
std::string WorkerClient::auditAudio() const
{
    return "reason="+std::to_string(auditReason_.load())+
      " got="+std::to_string(auditGot_.load())+" prime="+std::to_string(auditPrime_.load())+
      " queued="+std::to_string(auditOut_.load())+" input="+std::to_string(auditIn_.load())+
      " inflight_ms_plus1="+std::to_string(auditInFlight_.load())+
      " completed="+std::to_string(auditLastCompleted_.load())+
      " last_roundtrip_ms="+std::to_string(auditLastRoundTrip_.load())+
      " last_infer_ms="+std::to_string(auditInfer_.load())+
      " generation="+std::to_string(auditGeneration_.load())+
      " dropped="+std::to_string(auditDrops_.load());
}

std::size_t WorkerClient::pushInput(const float* const samples, const std::size_t count) noexcept
{
    std::unique_lock<std::mutex> lock(audioResetMutex_, std::try_to_lock);
    if (!lock || !isReady() || audioOverflow_.load(std::memory_order_acquire))
        return 0;
    if (inputRing_.writable() < count || inputRing_.push(samples, count) != count) {
        audioOverflow_.store(true, std::memory_order_release);
        droppedBlocks_.fetch_add(1, std::memory_order_relaxed);
        return 0;
    }
    return count;
}

std::size_t WorkerClient::popOutput(float* const samples, const std::size_t count) noexcept
{
    std::unique_lock<std::mutex> lock(audioResetMutex_, std::try_to_lock);
    if (!lock || !isReady() || audioOverflow_.load(std::memory_order_acquire))
        return 0;
    return outputRing_.pop(samples, count);
}

std::string WorkerClient::statusText() const
{
    std::lock_guard<std::mutex> lock(statusTextMutex_);
    return statusText_;
}

void WorkerClient::setStatus(const int status, const std::string& text, bool terminal)
{
    {
        std::lock_guard<std::mutex> lock(statusTextMutex_);
        statusText_ = text;
    }
    errorModel_.store(status==kStatusError?statusContextModel_:0,std::memory_order_release);
    errorConfig_.store(status==kStatusError?statusContextConfig_:0,std::memory_order_release);
    terminalError_.store(status==kStatusError&&terminal,std::memory_order_release);
    status_.store(status, std::memory_order_release);
}

uint32_t WorkerClient::calculateBlockFrames() const noexcept
{
    const double sampleRate = sampleRate_.load(std::memory_order_relaxed);
    const double zc = std::max(1.0, std::floor(sampleRate / 100.0));
    const double seconds = parameters_[kParamBlockMs].load(std::memory_order_relaxed) / 1000.0;
    // CPython 3.12.10 Objects/floatobject.c:1087-1094 (PSF license).
    // Adapted only for C++ std:: qualification and the existing frame calculation.
    // See CPython-LICENSE.txt in the distribution Licenses directory.
    const double x = seconds * sampleRate / zc;
    double rounded = std::round(x);
    if (std::fabs(x-rounded) == 0.5)
        rounded = 2.0*std::round(x/2.0);
    const auto frames = static_cast<uint32_t>(rounded * zc);
    return std::clamp<uint32_t>(frames, static_cast<uint32_t>(zc), kMaxFrames);
}

std::string WorkerClient::writeWorkerConfig(const Paths& paths, std::string& error, const std::wstring& overridePath) const
{
    const DWORD pid = GetCurrentProcessId();
    const std::wstring logDirectory = temporaryLogDirectory(error);
    if (logDirectory.empty())
        return {};

    std::wostringstream name;
    // Reuse the instance-counter naming pattern from the official launchWorker.
    static std::atomic<uint32_t> instanceCounter {0};
    const uint32_t instance = instanceCounter.fetch_add(1);
    name << logDirectory << L"\\instance_" << pid << L"_" << instance << L"_" << GetTickCount64() << L".json";
    const std::wstring configPath = overridePath.empty() ? name.str() : overridePath;
    HANDLE file = CreateFileW(configPath.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr,
                              overridePath.empty() ? CREATE_NEW : CREATE_ALWAYS, FILE_ATTRIBUTE_TEMPORARY, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        error = "Cannot create " + wideToUtf8(configPath) + " (Windows error "
            + std::to_string(GetLastError()) + ")";
        return {};
    }

    std::ostringstream json;
    json << "{\n"
         << "  \"rvc_root\": \"" << jsonEscape(paths.rvcRoot) << "\",\n"
         << "  \"model_path\": \"" << jsonEscape(paths.model) << "\",\n"
         << "  \"index_path\": \"" << jsonEscape(paths.index) << "\",\n"
         << "  \"sample_rate\": " << static_cast<uint32_t>(sampleRate_.load()) << ",\n"
         << "  \"block_ms\": " << parameters_[kParamBlockMs].load() << ",\n"
         << "  \"crossfade_ms\": " << parameters_[kParamCrossfadeMs].load() << ",\n"
         << "  \"extra_ms\": " << parameters_[kParamExtraMs].load() << ",\n"
         << "  \"pitch\": " << parameters_[kParamPitch].load() << ",\n"
         << "  \"formant\": " << parameters_[kParamFormant].load() << ",\n"
         << "  \"index_rate\": " << parameters_[kParamIndexRate].load() << ",\n"
         << "  \"rms_mix\": " << parameters_[kParamRmsMix].load() << ",\n"
         << "  \"threshold\": " << parameters_[kParamThreshold].load() << ",\n"
         << "  \"f0_method\": " << static_cast<uint32_t>(std::round(parameters_[kParamF0Method].load())) << "\n"
         << "}\n";
    const std::string contents = json.str();
    DWORD bytesWritten = 0;
    const BOOL written = WriteFile(file, contents.data(), static_cast<DWORD>(contents.size()), &bytesWritten, nullptr);
    const DWORD writeError = written != FALSE ? ERROR_SUCCESS : GetLastError();
    CloseHandle(file);
    if (written == FALSE || bytesWritten != static_cast<DWORD>(contents.size())) {
        DeleteFileW(configPath.c_str());
        error = "Cannot write " + wideToUtf8(configPath) + " (Windows error "
            + std::to_string(writeError) + ")";
        return {};
    }
    error.clear();
    return wideToUtf8(configPath);
}

bool WorkerClient::launchWorker(const Paths& paths, const uint64_t)
{
    ipc_ = std::make_unique<Ipc>();
    const DWORD pid = GetCurrentProcessId();
    static std::atomic<uint32_t> instanceCounter {0};
    const uint32_t instance = instanceCounter.fetch_add(1);
    const std::string id = std::to_string(pid) + "_" + std::to_string(instance) + "_" + std::to_string(GetTickCount64());
    ipc_->mapName = "Local\\RVCVST_" + id + "_map";
    ipc_->requestName = "Local\\RVCVST_" + id + "_request";
    ipc_->responseName = "Local\\RVCVST_" + id + "_response";

    const std::wstring mapName = utf8ToWide(ipc_->mapName);
    const std::wstring requestName = utf8ToWide(ipc_->requestName);
    const std::wstring responseName = utf8ToWide(ipc_->responseName);
    ipc_->mapping = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, kMapBytes, mapName.c_str());
    ipc_->requestEvent = CreateEventW(nullptr, FALSE, FALSE, requestName.c_str());
    ipc_->responseEvent = CreateEventW(nullptr, FALSE, FALSE, responseName.c_str());
    if (ipc_->mapping == nullptr || ipc_->requestEvent == nullptr || ipc_->responseEvent == nullptr) {
        setStatus(kStatusError, "IPC initialization failed");
        stopWorker();
        return false;
    }

    ipc_->view = MapViewOfFile(ipc_->mapping, FILE_MAP_ALL_ACCESS, 0, 0, kMapBytes);
    if (ipc_->view == nullptr) {
        setStatus(kStatusError, "Shared memory mapping failed");
        stopWorker();
        return false;
    }
    std::memset(ipc_->view, 0, kMapBytes);
    writeAt<uint32_t>(ipc_->view, 0, kMagic);
    writeAt<uint32_t>(ipc_->view, 4, kProtocolVersion);
    writeAt<int32_t>(ipc_->view, 8, kStatusStarting);

    std::string configError;
    ipc_->configPath = writeWorkerConfig(paths, configError);
    if (ipc_->configPath.empty()) {
        setStatus(kStatusError, configError.empty() ? "Could not write worker configuration" : configError);
        stopWorker();
        return false;
    }

    const std::wstring workerScript = workerScriptPath();
    if (workerScript.empty()) {
        setStatus(kStatusError, "Plugin worker resource is missing");
        stopWorker();
        return false;
    }
    std::string command = quoteArg(paths.python) + " -I -B " + quoteArg(wideToUtf8(workerScript))
        + " --map " + quoteArg(ipc_->mapName)
        + " --request " + quoteArg(ipc_->requestName)
        + " --response " + quoteArg(ipc_->responseName)
        + " --config " + quoteArg(ipc_->configPath);
    std::wstring commandWide = utf8ToWide(command);
    std::vector<wchar_t> commandBuffer(commandWide.begin(), commandWide.end());
    commandBuffer.push_back(L'\0');

    // Microsoft Raymond Chen, The Old New Thing (2013-12-09):
    // Destroying all child processes (and grandchildren) when the parent exits.
    ipc_->job = CreateJobObjectW(nullptr, nullptr);
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION info = {};
    info.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    if (!ipc_->job || !SetInformationJobObject(ipc_->job, JobObjectExtendedLimitInformation,
                                               &info, sizeof(info))) {
        setStatus(kStatusError, "Worker job initialization failed (Windows error " + std::to_string(GetLastError()) + ")");
        stopWorker();
        return false;
    }

    STARTUPINFOW startup {};
    startup.cb = sizeof(startup);
    SECURITY_ATTRIBUTES security {};
    security.nLength = sizeof(security);
    security.bInheritHandle = TRUE;
    const std::wstring logPath = utf8ToWide(ipc_->configPath + ".process.log");
    HANDLE logFile = CreateFileW(logPath.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                 &security, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (logFile != INVALID_HANDLE_VALUE) {
        startup.dwFlags |= STARTF_USESTDHANDLES;
        startup.hStdOutput = logFile;
        startup.hStdError = logFile;
        startup.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
    }
    PROCESS_INFORMATION process {};
    const std::wstring cwd = utf8ToWide(paths.rvcRoot);
    const BOOL inheritHandles = logFile != INVALID_HANDLE_VALUE;
    const std::wstring application = utf8ToWide(paths.python);
    const BOOL launched = CreateProcessW(application.c_str(), commandBuffer.data(), nullptr, nullptr, inheritHandles,
                                         CREATE_NO_WINDOW | CREATE_SUSPENDED, nullptr, cwd.c_str(), &startup, &process);
    if (logFile != INVALID_HANDLE_VALUE)
        CloseHandle(logFile);
    if (!launched) {
        setStatus(kStatusError, "Python worker launch failed");
        stopWorker();
        return false;
    }
    ipc_->process = process.hProcess;
    ipc_->processThread = process.hThread;
    // Same suspended-create / assign / resume sequence as Microsoft's example.
    if (!AssignProcessToJobObject(ipc_->job, process.hProcess) ||
        ResumeThread(process.hThread) == static_cast<DWORD>(-1)) {
        setStatus(kStatusError, "Worker job assignment or resume failed (Windows error " + std::to_string(GetLastError()) + ")");
        stopWorker();
        return false;
    }
    setStatus(kStatusLoading, "Loading RVC model");
    return true;
}

bool WorkerClient::stopWorker()
{
    invalidateAudio();
    ready_.store(false, std::memory_order_release);
    {
        std::lock_guard<std::mutex> lock(audioResetMutex_);
        convertedGeneration_.store(0, std::memory_order_release);
    }
    if (ipc_) ipc_->stopping = true;
    if (ipc_ && ipc_->view != nullptr && ipc_->requestEvent != nullptr) {
        // Stop is a host-owned command, not a worker-owned response status.
        // A late inference response cannot overwrite this command.
        writeAt<uint32_t>(ipc_->view, kCommandOffset, kCommandStop);
        writeAt<int32_t>(ipc_->view, 8, -2);
        SetEvent(ipc_->requestEvent);
    }
    if (ipc_ && ipc_->process != nullptr) {
        // TerminateProcess is asynchronous; wait for confirmed process exit.
        DWORD wait = WaitForSingleObject(ipc_->process, 1200);
        if (wait == WAIT_TIMEOUT) {
            TerminateProcess(ipc_->process, 0);
            wait = WaitForSingleObject(ipc_->process, 1200);
        }
        if (wait != WAIT_OBJECT_0) {
            setStatus(kStatusError, "Worker termination not confirmed");
            return false; // retain handles; do not start a second Worker
        }
    }
    if(ipc_&&!ipc_->configPath.empty()){
        // Process termination has been confirmed above (or no process was launched).
        // Retain .log and .process.log for diagnostic export; remove only transient configs.
        DeleteFileW(utf8ToWide(ipc_->configPath+".reload").c_str());
        DeleteFileW(utf8ToWide(ipc_->configPath).c_str());
    }
    ipc_.reset();
    return true;
}

bool WorkerClient::reloadModel(const Paths& paths, uint64_t configVersion)
{
    // Same IPC process; the official Python RVC constructor receives last_rvc.
    invalidateAudio();
    ready_.store(false, std::memory_order_release);
    std::string error;
    if (writeWorkerConfig(paths, error, utf8ToWide(ipc_->configPath + ".reload")).empty()) {
        setStatus(kStatusError, error);
        return false;
    }
    const uint32_t sequence = ++ipc_->sequence;
    writeAt<uint32_t>(ipc_->view, 12, sequence);
    writeAt<uint32_t>(ipc_->view, kCommandOffset, kCommandReload);
    setStatus(kStatusLoading, "Switching RVC model");
    // Microsoft Using Event Objects: check SetEvent and report GetLastError.
    if (!SetEvent(ipc_->requestEvent)) {
        setStatus(kStatusError, "SetEvent failed (Windows error " + std::to_string(GetLastError()) + ")");
        return false;
    }
    const auto deadline = std::chrono::steady_clock::now() + kLoadTimeout;
    while (!stopRequested_.load(std::memory_order_acquire) && enabled_.load(std::memory_order_acquire) &&
           configVersion_.load(std::memory_order_acquire) == configVersion) {
        if (std::chrono::steady_clock::now() >= deadline) {
            setStatus(kStatusError, "RVC model switch timed out");
            return false;
        }
        const DWORD wait = WaitForSingleObject(ipc_->responseEvent, 20);
        if (wait == WAIT_OBJECT_0) {
            if (readAt<int32_t>(ipc_->view, 8) == kStatusReady && readAt<uint32_t>(ipc_->view, 16) == sequence)
                return true;
            const char* msg = reinterpret_cast<const char*>(static_cast<unsigned char*>(ipc_->view) + kStatusTextOffset);
            setStatus(kStatusError, msg[0] ? msg : "Model switch failed");
            return false;
        }
        if (wait != WAIT_TIMEOUT || WaitForSingleObject(ipc_->process, 0) == WAIT_OBJECT_0) break;
    }
    return false;
}

bool WorkerClient::processOneBlock()
{
    if (!ipc_ || !ipc_->view)
        return false;
    const auto generation = readyModelVersion_.load(std::memory_order_acquire);
    if (!isCurrentGeneration(generation)) return true;
    const uint32_t frames = blockFrames_.load(std::memory_order_relaxed);
    if (inputRing_.readable() < frames)
        return true;
    if (requestBuffer_.size() < frames) {
        requestBuffer_.resize(frames);
        responseBuffer_.resize(frames);
    }
    if (inputRing_.pop(requestBuffer_.data(), frames) != frames)
        return true;

    const uint32_t sequence = ++ipc_->sequence;
    writeAt<uint32_t>(ipc_->view, 12, sequence);
    writeAt<uint32_t>(ipc_->view, kCommandOffset, kCommandInfer);
    writeAt<uint32_t>(ipc_->view, 20, frames);
    writeAt<uint32_t>(ipc_->view, 24, static_cast<uint32_t>(sampleRate_.load(std::memory_order_relaxed)));
    writeAt<float>(ipc_->view, 32, parameters_[kParamPitch].load(std::memory_order_relaxed));
    writeAt<float>(ipc_->view, 36, parameters_[kParamFormant].load(std::memory_order_relaxed));
    writeAt<float>(ipc_->view, 40, parameters_[kParamIndexRate].load(std::memory_order_relaxed));
    writeAt<float>(ipc_->view, 44, parameters_[kParamRmsMix].load(std::memory_order_relaxed));
    writeAt<float>(ipc_->view, 48, parameters_[kParamThreshold].load(std::memory_order_relaxed));
    writeAt<uint32_t>(ipc_->view, 64, static_cast<uint32_t>(std::round(parameters_[kParamF0Method].load(std::memory_order_relaxed))));
    std::memcpy(static_cast<unsigned char*>(ipc_->view) + kInputOffset, requestBuffer_.data(), frames * sizeof(float));
    const auto auditBegin=GetTickCount64();
    auditStart_.store(auditBegin,std::memory_order_release);
    struct AuditFinish {std::atomic<uint64_t>& start; ~AuditFinish(){start.store(0,std::memory_order_release);}} auditFinish{auditStart_};
    // Microsoft Using Event Objects: check SetEvent and report GetLastError.
    if (!SetEvent(ipc_->requestEvent)) {
        setStatus(kStatusError, "SetEvent failed (Windows error " + std::to_string(GetLastError()) + ")");
        return false;
    }

    const DWORD timeout = std::max<DWORD>(5000, static_cast<DWORD>(parameters_[kParamBlockMs].load() * 8.0f));
    const auto deadline=std::chrono::steady_clock::now()+std::chrono::milliseconds(timeout);
    DWORD wait=WAIT_TIMEOUT;
    while(!stopRequested_.load(std::memory_order_acquire)&&enabled_.load(std::memory_order_acquire)){
        wait=WaitForSingleObject(ipc_->responseEvent,20);
        if(wait!=WAIT_TIMEOUT)break;
        if(WaitForSingleObject(ipc_->process,0)==WAIT_OBJECT_0){setStatus(kStatusError,"Python worker exited during inference");return false;}
        if(std::chrono::steady_clock::now()>=deadline)break;
    }
    if(stopRequested_.load(std::memory_order_acquire)||!enabled_.load(std::memory_order_acquire))return false;
    if(wait!=WAIT_OBJECT_0){
        setStatus(kStatusError,"RVC inference timed out or wait failed");
        return false;
    }
    const int workerState = readAt<int32_t>(ipc_->view, 8);
    if (workerState < 0) {
        const char* const text = reinterpret_cast<const char*>(static_cast<unsigned char*>(ipc_->view) + kStatusTextOffset);
        setStatus(kStatusError, text[0] != '\0' ? text : "Worker error");
        return false;
    }

    // Public recovery patch: AutoGavy/RVC, 9e18532, WorkerClient.cpp:607-611.
    if (readAt<uint32_t>(ipc_->view, 16) != sequence) {
        droppedBlocks_.fetch_add(1, std::memory_order_relaxed);
        setStatus(kStatusError, "RVC response sequence mismatch");
        return false;
    }

    if (!isCurrentGeneration(generation)) return true; // discard superseded output
    inferMs_.store(readAt<float>(ipc_->view, 56), std::memory_order_relaxed);
    auditRoundTrip_.store(GetTickCount64()-auditBegin);auditCompleted_.fetch_add(1);
    std::memcpy(responseBuffer_.data(), static_cast<unsigned char*>(ipc_->view) + kOutputOffset, frames * sizeof(float));
    // Reject the entire block on overflow; do not publish a partial
    // discontinuous result or continue serving the stale queue.
    if (outputRing_.writable() < frames || outputRing_.push(responseBuffer_.data(), frames) != frames) {
        audioOverflow_.store(true, std::memory_order_release);
        droppedBlocks_.fetch_add(1, std::memory_order_relaxed);
    }
    return true;
}

void WorkerClient::threadMain()
{
    uint64_t activeVersion = 0;
    uint64_t activeModel = 0;
    uint64_t retryConfig = 0, retryModel = 0;
    unsigned failures = 0;
    auto loadDeadline = std::chrono::steady_clock::time_point::max();
    while (!stopRequested_.load(std::memory_order_acquire)) {
        const bool enabled = enabled_.load(std::memory_order_acquire);
        const uint64_t requestedVersion = configVersion_.load(std::memory_order_acquire);
        const uint64_t requestedModel = modelVersion_.load(std::memory_order_acquire);
        statusContextModel_=ipc_?activeModel:requestedModel;
        statusContextConfig_=ipc_?activeVersion:requestedVersion;
        if (retryConfig != requestedVersion || retryModel != requestedModel) {
            retryConfig = requestedVersion;
            retryModel = requestedModel;
            failures = 0;
        }
        if (ipc_ && ipc_->stopping) {
            if (!stopWorker()) std::this_thread::sleep_for(std::chrono::milliseconds(300));
            continue;
        }
        if (!enabled) {
            if (ipc_ && !stopWorker()) continue;
            setStatus(kStatusOff, "Off");
            std::this_thread::sleep_for(std::chrono::milliseconds(40));
            continue;
        }

        if (paused_.load(std::memory_order_acquire) && (!ipc_ || activeVersion != requestedVersion)) {
            if (ipc_ && !stopWorker()) continue;
            setStatus(kStatusOff, "Original (no inference)");
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
            continue;
        }
        if (!ipc_ || activeVersion != requestedVersion) {
            if (!stopWorker()) continue;
            // Supervisor BACKOFF -> FATAL rule: initial attempt plus startretries.
            // Retain the error until a different selection or configuration request.
            statusContextModel_=requestedModel;statusContextConfig_=requestedVersion;
            if (failures > kStartRetries) {
                setStatus(kStatusError, "Worker retry limit reached; select original then a character, or re-enable engine",true);
                std::this_thread::sleep_for(std::chrono::milliseconds(500));
                continue;
            }
            Paths paths;
            { std::lock_guard<std::mutex> lock(pathsMutex_); paths = paths_; activeModel = modelVersion_.load(std::memory_order_acquire); }
            statusContextModel_=activeModel;statusContextConfig_=requestedVersion;
            if (paths.model.empty() || paths.rvcRoot.empty() || paths.python.empty()) {
                setStatus(kStatusError, "Select a model and RVC runtime");
                ++failures;
                std::this_thread::sleep_for(std::chrono::milliseconds(200));
                continue;
            }
            activeVersion = requestedVersion;
            statusContextModel_=activeModel;statusContextConfig_=activeVersion;
            blockFrames_.store(calculateBlockFrames(), std::memory_order_relaxed);
            latencyFrames_.store(blockFrames_.load() * 2, std::memory_order_relaxed);
            droppedBlocks_.store(0, std::memory_order_relaxed);
            inferMs_.store(0.0f, std::memory_order_relaxed);
            if (!launchWorker(paths, activeVersion)) {
                ++failures;
                std::this_thread::sleep_for(std::chrono::milliseconds(500));
                continue;
            }
            loadDeadline = std::chrono::steady_clock::now() + kLoadTimeout;
        }

        if (!ready_.load(std::memory_order_acquire)) {
            const int workerState = readAt<int32_t>(ipc_->view, 8);
            const char* const workerText = reinterpret_cast<const char*>(static_cast<unsigned char*>(ipc_->view) + kStatusTextOffset);
            if (workerState == kStatusReady) {
                resetAudio(activeModel, activeVersion);
                setStatus(kStatusReady, workerText[0] != '\0' ? workerText : "Ready");
                ready_.store(true, std::memory_order_release);
            } else if (workerState < 0) {
                setStatus(kStatusError, workerText[0] != '\0' ? workerText : "Model load failed");
                ++failures;
                stopWorker();
                std::this_thread::sleep_for(std::chrono::milliseconds(500));
                continue;
            } else if (std::chrono::steady_clock::now() >= loadDeadline) {
                setStatus(kStatusError, "RVC initial model load timed out");
                ++failures;
                stopWorker();
                std::this_thread::sleep_for(std::chrono::milliseconds(500));
                continue;
            } else if (workerText[0] != '\0') {
                setStatus(kStatusLoading, workerText);
            }
            if (WaitForSingleObject(ipc_->process, 0) == WAIT_OBJECT_0) {
                if (workerState >= 0) {
                    DWORD exitCode = 0;
                    GetExitCodeProcess(ipc_->process, &exitCode);
                    setStatus(kStatusError, "Python worker exited with code " + std::to_string(exitCode));
                }
                ++failures;
                stopWorker();
                std::this_thread::sleep_for(std::chrono::milliseconds(500));
                continue;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
            continue;
        }

        // Reuse official threadMain's process-exit check after readiness.
        if (WaitForSingleObject(ipc_->process, 0) == WAIT_OBJECT_0) {
            DWORD exitCode = 0;
            GetExitCodeProcess(ipc_->process, &exitCode);
            setStatus(kStatusError, "Python worker exited with code " + std::to_string(exitCode));
            ++failures;
            stopWorker();
            std::this_thread::sleep_for(std::chrono::milliseconds(500));
            continue;
        }
        if (paused_.load(std::memory_order_acquire)) {
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
            continue;
        }
        if (activeModel != modelVersion_.load(std::memory_order_acquire) ||
            audioOverflow_.load(std::memory_order_acquire)) {
            Paths paths;
            uint64_t nextModel;
            { std::lock_guard<std::mutex> lock(pathsMutex_); paths = paths_; nextModel = modelVersion_.load(std::memory_order_acquire); }
            statusContextModel_=nextModel;statusContextConfig_=activeVersion;
            if (!reloadModel(paths, activeVersion)) {
                ++failures;
                stopWorker();
                std::this_thread::sleep_for(std::chrono::milliseconds(300));
                continue;
            }
            const bool modelChanged = activeModel != nextModel;
            activeModel = nextModel;
            resetAudio(activeModel, activeVersion);
            setStatus(kStatusReady, modelChanged ? "Model switched" : "Audio stream reset");
            ready_.store(true, std::memory_order_release);
            continue;
        }
        if (!processOneBlock()) {
            ++failures;
            ready_.store(false, std::memory_order_release);
            stopWorker();
            std::this_thread::sleep_for(std::chrono::milliseconds(300));
            continue;
        }
        if (inputRing_.readable() < blockFrames_.load(std::memory_order_relaxed))
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    stopWorker();
}

} // namespace rvc
