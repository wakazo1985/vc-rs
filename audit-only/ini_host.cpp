#include "../src/http/httplib.h" // Winsock before Windows.h
#include <windows.h>
#pragma comment(lib, "ws2_32.lib")
#include <fstream>
#include <iterator>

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
bool testSelection(AEffect* effect, std::size_t startCount)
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
    if (effect->getParameter(effect, engine) < 0.5f) {
        std::cerr << "Configured engine did not automatically start\n";
        return false;
    }
    if (effect->getParameter(effect, engine) < 0.5f) {
        std::cerr << "Engine did not start; check model paths\n";
        return false;
    }
    auto dispatchMessages = []() {
        MSG msg{};
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&msg); DispatchMessageW(&msg);
        }
    };
    // Host message pump is required by the existing iPlug2 idle timer.
    for (int i=0;i<20;++i) {
        dispatchMessages(); pump(); std::this_thread::sleep_for(20ms);
    }
    if (workerLaunchCount() != startCount) {
        std::cerr << "Original mode launched a worker\n"; return false;
    }
    // Verify independent normalized parameters (pitch -24..24, index/RMS 0..1).
    const int ids[] = {1,3,4,13,14,15,16,17,18,19,20,21};
    const float expected[] = {36.f/48.f,0.f,0.5f,39.f/48.f,1.f,0.25f,12.f/48.f,0.f,1.f,8.f/48.f,0.f,1.f};
    for (int i = 0; i < 12; ++i) {
        const float actual = effect->getParameter(effect, ids[i]);
        std::cout << "PARAM id=" << ids[i] << " actual=" << actual << " expected=" << expected[i] << std::endl;
        if (std::abs(actual - expected[i]) > 1e-5f) return false;
    }
    effect->setParameter(effect, 13, 0.5f);
    if (std::abs(effect->getParameter(effect,1)-expected[0]) > 1e-5f ||
        std::abs(effect->getParameter(effect,16)-expected[6]) > 1e-5f ||
        std::abs(effect->getParameter(effect,19)-expected[9]) > 1e-5f) return false;
    effect->setParameter(effect,13,expected[3]);
    const int sequence[] = {1,1,2,2,0,2,3,3,4,4,0,4,1,0};
    bool success = true;
    int prior = 0;
    std::size_t expectedLaunches = 0;
    for (const int slot : sequence) {
        if (slot != 0 && expectedLaunches == 0) ++expectedLaunches;
        const float normalized = float(slot) / 4.0f;
        const auto begin = std::chrono::steady_clock::now();
        effect->setParameter(effect, character, normalized);
        auto fail = [&](const char* reason) { std::cerr << "FAIL slot=" << slot << " prior=" << prior << " reason=" << reason << std::endl; success = false; };
        if (std::abs(effect->getParameter(effect, character) - normalized) > 1e-5f) fail("selection parameter mismatch");
        int valid = 0;
        int dryBlocks = 0;
        int steadySilentBlocks = 0;
        // Reselecting the current voice is not a model transition. Preserve
        // the established conversion phase across this test action.
        bool converted = slot != 0 && slot == prior;
        Metrics last{};
        const auto deadline = begin + 120s;
        while (std::chrono::steady_clock::now() < deadline && valid < 3) {
            dispatchMessages();
            last = pump();
            if (!last.finite || last.stereoError > 1e-6) fail("nonfinite or stereo mismatch");
            const bool dry = last.dryError <= 1e-6;
            if (slot != 0 && dry) {
                ++dryBlocks;
                if (converted || slot == prior) fail("unexpected dry after conversion");
            }
            const bool good = last.finite && last.stereoError <= 1e-6 &&
                (slot == 0 ? dry : last.rms > 1e-6 && !dry);
            if (slot != 0 && good) converted = true;
            // A non-dry silent block before the new model emits audio is not
            // permitted for this non-silent test signal.
            if (slot != 0 && !dry && last.rms <= 1e-6) {
                if (!converted) fail("silent block during switch");
                else ++steadySilentBlocks;
            }
            valid = good ? valid + 1 : 0;
            // CPU functional checks; these deliberately paced intervals are NOT realtime latency.
            const auto waitUntil = std::chrono::steady_clock::now() + 500ms;
            while (std::chrono::steady_clock::now() < waitUntil) {
                dispatchMessages(); std::this_thread::sleep_for(10ms);
            }
        }
        const auto launches = workerLaunchCount() - startCount;
        std::cout << "SWITCH slot=" << slot << " valid_blocks=" << valid
                  << " rms=" << last.rms << " dry_error=" << last.dryError
                  << " stereo_error=" << last.stereoError << " worker_launches=" << launches
                  << " expected=" << expectedLaunches << " dry_blocks=" << dryBlocks
                  << " steady_silent_blocks=" << steadySilentBlocks << std::endl;
        if (valid != 3) fail("no three consecutive valid blocks");
        if (launches != expectedLaunches) fail("unexpected worker launch count");
        if (effect->getParameter(effect, engine) < 0.5f) fail("engine off");
        if (slot != 0 && slot != prior && dryBlocks == 0) fail("missing original output during transition");
        if (!success) break;
        prior = slot;
    }
    // Keep a character selected while disabling the engine. The upstream
    // bypass guard must still emit unmodified mono input, not silence.
    effect->setParameter(effect, character, 0.5f);
    effect->setParameter(effect, engine, 0.0f);
    if (effect->getParameter(effect, character) < 0.49f) return false;
    for (int i = 0; i < 5; ++i) {
        dispatchMessages();
        const auto m = pump();
        if (!m.finite || m.dryError > 1e-6 || m.stereoError > 1e-6) {
            std::cerr << "ENGINE_OFF_BYPASS_FAIL dry_error=" << m.dryError << std::endl;
            return false;
        }
        std::this_thread::sleep_for(20ms);
    }
    std::cout << "ENGINE_OFF_BYPASS_PASS selected character, mono original" << std::endl;
    return success;
}

// Integration test only: dummy files are used to validate setup and persistence.
// No character is selected and no dummy model is loaded by the worker.
bool testHtmlSettings(AEffect* effect,const char* root,const char* python,bool restore)
{
    using namespace std::chrono_literals;
    httplib::Client client("127.0.0.1",18765);
    client.set_connection_timeout(1,0);
    client.set_read_timeout(2,0);
    const httplib::Headers origin{{"Origin","http://127.0.0.1:18765"}};
    auto pump=[](){
        MSG msg{};
        while(PeekMessageW(&msg,nullptr,0,0,PM_REMOVE)){TranslateMessage(&msg);DispatchMessageW(&msg);}
        std::this_thread::sleep_for(20ms);
    };
    auto get=[&](){
        httplib::Params values;
        if(auto res=client.Get("/settings");res&&res->status==200)
            httplib::detail::parse_query_text(res->body,values);
        return values;
    };
    auto value=[](const httplib::Params& values,const std::string& key){
        const auto it=values.find(key);return it==values.end()?std::string{}:it->second;
    };
    auto put=[](httplib::Params& values,const std::string& key,const std::string& v){
        values.erase(key);values.emplace(key,v);
    };
    httplib::Params values;
    for(int i=0;i<250&&values.empty();++i){pump();values=get();}
    if(values.empty()){std::cerr<<"HTML settings endpoint not available\n";return false;}
    const auto folder=std::filesystem::u8path(root)/std::filesystem::u8path("HTML test 日本語 &");
    const auto model=(folder/"model.pth").u8string();
    const auto index=(folder/"model.index").u8string();
    if(!restore){
        if(!value(values,"root").empty()){std::cerr<<"Fresh setup unexpectedly has a root\n";return false;}
        std::filesystem::create_directories(folder);
        std::ofstream(folder/"model.pth")<<"test fixture only";
        std::ofstream(folder/"model.index")<<"test fixture only";
        auto key=client.Post("/keys","k0=1&k1=2&k2=3&k3=4&k4=5&k5=6","application/x-www-form-urlencoded");
        if(!key||key->status!=202)return false;
        bool keysSaved=false;
        for(int i=0;i<250&&!keysSaved;++i){
            pump();auto st=client.Get("/status");
            keysSaved=st&&st->body.find("\"result\":\"saved\"")!=std::string::npos;
        }
        if(!keysSaved)return false;
        put(values,"root",root);put(values,"python",python);
        for(int i=0;i<4;++i){put(values,"model"+std::to_string(i),model);put(values,"index"+std::to_string(i),index);}
        put(values,"p0","1");put(values,"p13","16");
        for(const char* field:{"detail","save_id","save_state"})values.erase(field);
        auto waitSave=[&](const httplib::Params& submitted,const char* outcome){
            auto res=client.Post("/settings",origin,httplib::detail::params_to_query_str(submitted),"application/x-www-form-urlencoded");
            if(!res||res->status!=202)return false;
            const std::string id=res->body;
            for(int i=0;i<250;++i){
                pump();auto state=get();
                if(value(state,"save_id")==id&&value(state,"save_state")!="pending"){
                    if(value(state,"save_state")!=outcome)
                        std::cerr<<"HTML save result "<<value(state,"save_state")<<": "<<value(state,"detail")<<"\n";
                    return value(state,"save_state")==outcome;
                }
            }
            return false;
        };
        auto invalid=values;put(invalid,"model0",model+".missing");
        if(!waitSave(invalid,"settings_failed")||!value(get(),"root").empty()){
            std::cerr<<"Invalid path was not rejected without changing runtime state\n";return false;
        }
        if(!waitSave(values,"settings_saved"))return false;
        const auto ini=std::filesystem::path(_wgetenv(L"LOCALAPPDATA"))/L"RVCRealtime"/L"settings.ini";
        auto readBytes=[&](){
            std::ifstream f(ini,std::ios::binary);
            return std::vector<char>(std::istreambuf_iterator<char>(f),{});
        };
        auto before=readBytes();
        if(before.size()<2 || static_cast<unsigned char>(before[0])!=0xff ||
           static_cast<unsigned char>(before[1])!=0xfe)return false;
        wchar_t preserved[128]{};
        GetPrivateProfileStringW(L"Other",L"Sentinel",L"",preserved,128,ini.c_str());
        if(std::wstring(preserved)!=L"preserve-me")return false;
        // A valid edit cannot replace an INI opened without FILE_SHARE_DELETE.
        auto update=values;put(update,"p13","17");
        HANDLE locked=CreateFileW(ini.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,
                                 OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
        if(locked==INVALID_HANDLE_VALUE)return false;
        const bool rejected=waitSave(update,"settings_failed");
        CloseHandle(locked);
        if(!rejected || readBytes()!=before ||
           std::abs(effect->getParameter(effect,13)-40.f/48.f)>1e-5 ||
           std::abs(std::stod(value(get(),"p13"))-16.0)>1e-6){
            std::cerr<<"INI_LOCK_FAILURE changed original bytes or runtime\n";return false;
        }
        std::cout<<"INI_LOCK_ROLLBACK_PASS\n";
        // Read-only destination also preserves the current mapping and settings.
        const DWORD attr=GetFileAttributesW(ini.c_str());
        if(attr==INVALID_FILE_ATTRIBUTES||!SetFileAttributesW(ini.c_str(),attr|FILE_ATTRIBUTE_READONLY))return false;
        auto post=client.Post("/keys","k0=7&k1=8&k2=9&k3=10&k4=11&k5=12","application/x-www-form-urlencoded");
        bool failure=false;
        if(post&&post->status==202)for(int i=0;i<250&&!failure;++i){
            pump();auto st=client.Get("/status");
            failure=st&&st->body.find("\"result\":\"save_failed\"")!=std::string::npos&&
                    st->body.find("\"keys\":[1,2,3,4,5,6]")!=std::string::npos;
        }
        const bool restored=SetFileAttributesW(ini.c_str(),attr)!=FALSE;
        if(!failure||!restored||readBytes()!=before)return false;
        std::cout<<"INI_READONLY_HOTKEY_ROLLBACK_PASS\n";
        // Successful overwrite, then restore the expected value for the restart.
        if(!waitSave(update,"settings_saved")||readBytes()==before||
           std::abs(effect->getParameter(effect,13)-41.f/48.f)>1e-5)return false;
        if(!waitSave(values,"settings_saved")||
           std::abs(effect->getParameter(effect,13)-40.f/48.f)>1e-5)return false;
        GetPrivateProfileStringW(L"Other",L"Sentinel",L"",preserved,128,ini.c_str());
        if(std::wstring(preserved)!=L"preserve-me")return false;
        for(const auto& e:std::filesystem::directory_iterator(ini.parent_path()))
            if(e.path().filename().wstring().rfind(L"rvc",0)==0 && e.path().extension()==L".tmp")return false;
        std::cout<<"INI_OVERWRITE_AND_ANSI_MIGRATION_PASS\n";
    }
    auto state=get();
    if(value(state,"root")!=root||value(state,"python")!=python||
       value(state,"model0")!=model||value(state,"index3")!=index||
       std::abs(std::stod(value(state,"p13"))-16.0)>1e-6||
       std::abs(effect->getParameter(effect,13)-40.f/48.f)>1e-5||
       effect->getParameter(effect,0)<0.5f||effect->getParameter(effect,12)>1e-5f){
        std::cerr<<"HTML configuration readback or plugin parameter mismatch\n";return false;
    }
    auto status=client.Get("/status");
    if(!status||status->body.find("\"keys\":[1,2,3,4,5,6]")==std::string::npos)return false;
    std::cout<<(restore?"HTML_RESTORE_PASS":"HTML_SETUP_PASS")<<" original mode, Unicode paths, parameter and key persistence\n";
    return true;
}

} // namespace

int main(int argc, char** argv)
{
    const bool switchTest = argc == 3 && std::string(argv[2]) == "--switch";
    const bool htmlTest = argc == 5 && (std::string(argv[2]) == "--html-settings" || std::string(argv[2]) == "--html-restore");
    if (argc != 2 && !switchTest && !htmlTest) {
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

    const auto launchBaseline = workerLaunchCount();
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
        const float mono = 0.5f * (left[index] + right[index]);
        maxError = std::max(maxError, std::abs(outputLeft[index] - mono));
        maxError = std::max(maxError, std::abs(outputRight[index] - mono));
    }

    const bool selectionOk = (!switchTest || testSelection(effect, launchBaseline)) &&
        (!htmlTest || (testHtmlSettings(effect,argv[3],argv[4],std::string(argv[2])=="--html-restore") && workerLaunchCount()==launchBaseline));
    const VstInt32 inputsCount = effect->numInputs;
    const VstInt32 outputsCount = effect->numOutputs;
    const VstInt32 paramsCount = effect->numParams;
    effect->dispatcher(effect, effMainsChanged, 0, 0, nullptr, 0.0f);
    effect->dispatcher(effect, effClose, 0, 0, nullptr, 0.0f);
    FreeLibrary(module);

    if (!selectionOk || inputsCount != 2 || outputsCount != 2 || paramsCount != 22 || maxError > 1e-6f) {
        std::cerr << "Unexpected VST2 behavior: inputs=" << inputsCount
                  << " outputs=" << outputsCount << " params=" << paramsCount
                  << " max_error=" << maxError << '\n';
        return EXIT_FAILURE;
    }

    std::cout << "VST2 OK inputs=" << inputsCount << " outputs=" << outputsCount
              << " params=" << paramsCount << " dry_max_error=" << maxError << '\n';
    if (switchTest) std::cout << "Single official Worker selection functional test passed\n";
    return EXIT_SUCCESS;
}
