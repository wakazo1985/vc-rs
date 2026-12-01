#include <windows.h>

#include "aeffectx.h"

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <thread>
#include <cmath>
#include <cstdlib>
#include <cstdint>
#include <iostream>
#include <string>
#include <vector>

namespace {

VstIntPtr VSTCALLBACK hostCallback(AEffect*, VstInt32 opcode, VstInt32, VstIntPtr, void*, float)
{
    if (opcode == audioMasterVersion)
        return kVstVersion;
    return 0;
}

std::wstring widen(const char* text)
{
    if (text == nullptr)
        return {};
    const int size = MultiByteToWideChar(CP_UTF8, 0, text, -1, nullptr, 0);
    std::wstring result(static_cast<std::size_t>(size), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text, -1, result.data(), size);
    if (!result.empty())
        result.pop_back();
    return result;
}


std::size_t workerLaunchCount()
{
    wchar_t temp[32768]{};
    const DWORD len = GetTempPathW(32768, temp);
    if (!len || len >= 32768) return 0;
    const auto dir = std::filesystem::path(temp) / L"RVCRealtime" / L"logs";
    if (!std::filesystem::exists(dir)) return 0;
    const auto prefix = L"instance_" + std::to_wstring(GetCurrentProcessId()) + L"_";
    std::size_t count = 0;
    for (const auto& entry : std::filesystem::directory_iterator(dir))
        if (entry.path().extension() == L".json" && entry.path().filename().wstring().rfind(prefix, 0) == 0)
            ++count;
    return count;
}

// Test-only: slow host pumping permits CPU functional checks without claiming realtime throughput.
bool testSelection(AEffect* effect)
{
    using namespace std::chrono_literals;
    constexpr VstInt32 frames = 6240;
    constexpr int engine = 0;
    constexpr int character = 12;
    constexpr double pi = 3.14159265358979323846;
    std::vector<float> in(frames), left(frames), right(frames);
    float* inputs[] = {in.data(), in.data()};
    float* outputs[] = {left.data(), right.data()};
    std::uint64_t offset = 0;
    struct Metrics { double rms, dryError, stereoError; bool finite; };
    auto pump = [&]() {
        for (int i = 0; i < frames; ++i)
            in[i] = float(0.1 * std::sin(2.0 * pi * 220.0 * double(offset + i) / 48000.0));
        offset += frames;
        effect->processReplacing(effect, inputs, outputs, frames);
        Metrics m{0,0,0,true};
        for (int i = 0; i < frames; ++i) {
            m.finite = m.finite && std::isfinite(left[i]) && std::isfinite(right[i]);
            m.rms += double(left[i]) * left[i];
            m.dryError = std::max(m.dryError, double(std::abs(left[i] - in[i])));
            m.stereoError = std::max(m.stereoError, double(std::abs(left[i] - right[i])));
        }
        m.rms = std::sqrt(m.rms / frames);
        return m;
    };
    effect->dispatcher(effect, effMainsChanged, 0, 0, nullptr, 0.0f);
    effect->dispatcher(effect, effSetBlockSize, 0, frames, nullptr, 0.0f);
    effect->dispatcher(effect, effMainsChanged, 0, 1, nullptr, 0.0f);
    if (!effect->setParameter || !effect->getParameter) return false;
    effect->setParameter(effect, character, 0.0f);
    const auto startCount = workerLaunchCount();
    effect->setParameter(effect, engine, 1.0f);
    if (effect->getParameter(effect, engine) < 0.5f) {
        std::cerr << "Engine did not start; check model paths\n";
        return false;
    }
    const auto deadline = std::chrono::steady_clock::now() + 240s;
    while (workerLaunchCount() < startCount + 4 && std::chrono::steady_clock::now() < deadline) {
        pump();
        std::this_thread::sleep_for(3s);
    }
    if (workerLaunchCount() != startCount + 4) {
        std::cerr << "Expected four worker launches, got " << workerLaunchCount() - startCount << '\n';
        return false;
    }
    // Let the last worker finish loading; keep the original slot selected during warmup.
    for (int i = 0; i < 15; ++i) {
        pump();
        std::this_thread::sleep_for(3s);
    }
    const int sequence[] = {1,1,2,2,3,3,4,4,0,4,1,0};
    bool success = true;
    for (const int slot : sequence) {
        const float normalized = float(slot) / 4.0f;
        effect->setParameter(effect, character, normalized);
        if (std::abs(effect->getParameter(effect, character) - normalized) > 1e-5f) success = false;
        int valid = 0;
        Metrics last{};
        for (int block = 0; block < 5; ++block) {
            last = pump();
            const bool good = last.finite && last.stereoError <= 1e-6 &&
                (slot == 0 ? last.dryError <= 1e-6 : last.rms > 1e-6 && last.dryError > 1e-5);
            if (block >= 2 && good) ++valid;
            std::this_thread::sleep_for(3s);
        }
        const auto launches = workerLaunchCount() - startCount;
        std::cout << "SWITCH slot=" << slot << " valid_tail_blocks=" << valid
                  << " rms=" << last.rms << " dry_error=" << last.dryError
                  << " stereo_error=" << last.stereoError << " worker_launches=" << launches << std::endl;
        if (valid != 3 || launches != 4 || effect->getParameter(effect, engine) < 0.5f) success = false;
    }
    effect->setParameter(effect, engine, 0.0f);
    return success;
}

} // namespace

int main(int argc, char** argv)
{
    const bool switchTest = argc == 3 && std::string(argv[2]) == "--switch";
    if (argc != 2 && !switchTest) {
        std::cerr << "Usage: rvc-vst2-smoke <plugin.dll>\n";
        return EXIT_FAILURE;
    }

    const std::wstring path = widen(argv[1]);
    HMODULE module = LoadLibraryW(path.c_str());
    if (module == nullptr) {
        std::cerr << "LoadLibraryW failed: " << GetLastError() << '\n';
        return EXIT_FAILURE;
    }

    using PluginMain = AEffect* (VSTCALLBACK*)(audioMasterCallback);
    const auto pluginMain = reinterpret_cast<PluginMain>(GetProcAddress(module, "VSTPluginMain"));
    if (pluginMain == nullptr) {
        std::cerr << "VSTPluginMain export is missing\n";
        FreeLibrary(module);
        return EXIT_FAILURE;
    }

    AEffect* effect = pluginMain(hostCallback);
    if (effect == nullptr || effect->magic != kEffectMagic || effect->dispatcher == nullptr
        || effect->processReplacing == nullptr) {
        std::cerr << "Invalid VST2 effect structure\n";
        FreeLibrary(module);
        return EXIT_FAILURE;
    }

    effect->dispatcher(effect, effOpen, 0, 0, nullptr, 0.0f);
    effect->dispatcher(effect, effSetSampleRate, 0, 0, nullptr, 48000.0f);
    constexpr VstInt32 frames = 512;
    effect->dispatcher(effect, effSetBlockSize, 0, frames, nullptr, 0.0f);
    effect->dispatcher(effect, effMainsChanged, 0, 1, nullptr, 0.0f);

    std::vector<float> left(frames);
    std::vector<float> right(frames);
    std::vector<float> outputLeft(frames, -10.0f);
    std::vector<float> outputRight(frames, -10.0f);
    for (VstInt32 i = 0; i < frames; ++i) {
        left[static_cast<std::size_t>(i)] = static_cast<float>(0.1 * std::sin(i * 0.03));
        right[static_cast<std::size_t>(i)] = static_cast<float>(0.1 * std::cos(i * 0.03));
    }
    float* inputs[] = {left.data(), right.data()};
    float* outputs[] = {outputLeft.data(), outputRight.data()};
    effect->processReplacing(effect, inputs, outputs, frames);

    float maxError = 0.0f;
    for (VstInt32 i = 0; i < frames; ++i) {
        const auto index = static_cast<std::size_t>(i);
        maxError = std::max(maxError, std::abs(outputLeft[index] - left[index]));
        maxError = std::max(maxError, std::abs(outputRight[index] - right[index]));
    }

    const bool selectionOk = !switchTest || testSelection(effect);
    const VstInt32 inputsCount = effect->numInputs;
    const VstInt32 outputsCount = effect->numOutputs;
    const VstInt32 paramsCount = effect->numParams;
    effect->dispatcher(effect, effMainsChanged, 0, 0, nullptr, 0.0f);
    effect->dispatcher(effect, effClose, 0, 0, nullptr, 0.0f);
    FreeLibrary(module);

    if (!selectionOk || inputsCount != 2 || outputsCount != 2 || paramsCount != 13 || maxError > 1e-6f) {
        std::cerr << "Unexpected VST2 behavior: inputs=" << inputsCount
                  << " outputs=" << outputsCount << " params=" << paramsCount
                  << " max_error=" << maxError << '\n';
        return EXIT_FAILURE;
    }

    std::cout << "VST2 OK inputs=" << inputsCount << " outputs=" << outputsCount
              << " params=" << paramsCount << " dry_max_error=" << maxError << '\n';
    if (switchTest) std::cout << "Stage04 selection functional test passed\n";
    return EXIT_SUCCESS;
}
