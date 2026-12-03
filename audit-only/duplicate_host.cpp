#include "../src/http/httplib.h" // Winsock before Windows.h
#include <windows.h>
#pragma comment(lib, "ws2_32.lib")
#include <fstream>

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
#include <stdexcept>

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


bool testDuplicate(AEffect* owner,AEffect* (*make)(audioMasterCallback),std::size_t baseline)
{
    using namespace std::chrono_literals;
    constexpr int n=480;
    auto dispatch=[](){MSG m{};while(PeekMessageW(&m,nullptr,0,0,PM_REMOVE)){TranslateMessage(&m);DispatchMessageW(&m);}std::this_thread::sleep_for(10ms);};
    auto check=[](bool ok,const char* why){if(!ok)throw std::runtime_error(why);};
    auto await=[&](){for(int i=0;i<300;++i){dispatch();httplib::Client cli("127.0.0.1",18765);cli.set_connection_timeout(0,100000);auto res=cli.Get("/status");if(res&&res->status==200&&res->body.find("\"hotkey_active\":true")!=std::string::npos)return;}throw std::runtime_error("owner did not acquire HTTP and hook");};
    AEffect* other=nullptr;
    auto close=[&](){if(other){other->dispatcher(other,effMainsChanged,0,0,nullptr,0.f);other->dispatcher(other,effClose,0,0,nullptr,0.f);other=nullptr;}};
    try{
        await();
        // Test an independent Windows process observing the same named lease.
        wchar_t exe[MAX_PATH]{};check(GetModuleFileNameW(nullptr,exe,MAX_PATH)>0,"host path");
        std::wstring args=L"\""+std::wstring(exe)+L"\" --lease-probe";
        STARTUPINFOW si{};si.cb=sizeof(si);PROCESS_INFORMATION pi{};
        check(CreateProcessW(exe,args.data(),nullptr,nullptr,FALSE,0,nullptr,nullptr,&si,&pi)!=FALSE,"probe spawn");
        const DWORD wait=WaitForSingleObject(pi.hProcess,5000);DWORD exitCode=1;
        if(wait==WAIT_OBJECT_0)GetExitCodeProcess(pi.hProcess,&exitCode);else TerminateProcess(pi.hProcess,1);
        CloseHandle(pi.hThread);CloseHandle(pi.hProcess);check(wait==WAIT_OBJECT_0&&exitCode==0,"cross-process lease missing");
        other=make(hostCallback);check(other!=nullptr,"duplicate creation");
        other->dispatcher(other,effOpen,0,0,nullptr,0.f);
        other->dispatcher(other,effSetSampleRate,0,0,nullptr,48000.f);
        other->dispatcher(other,effSetBlockSize,0,n,nullptr,0.f);
        other->dispatcher(other,effMainsChanged,0,1,nullptr,0.f);
        other->setParameter(other,0,1.f);other->setParameter(other,12,1.f);
        std::vector<float> in(n,0.125f),out(n),right(n);float* ins[]={in.data(),in.data()};float* outs[]={out.data(),right.data()};
        auto pump=[&](){dispatch();other->processReplacing(other,ins,outs,n);for(int i=0;i<n;++i)check(out[i]==in[i]&&right[i]==in[i],"duplicate did not bypass");};
        for(int i=0;i<60;++i)pump();
        check(workerLaunchCount()==baseline,"duplicate launched Python");
        std::cout<<"DUPLICATE_ORIGINAL_ONLY_PASS\n";
        // Existing exact-model functional regression while standby remains alive.
        check(testSelection(owner,baseline),"owner selection regression");
        for(int i=0;i<20;++i)pump();
        check(workerLaunchCount()==baseline+1,"multiple worker launches");
        close();
        std::cout<<"SINGLE_OWNER_WORKER_PASS\n";
        return true;
    }catch(const std::exception& e){close();std::cerr<<"DUPLICATE_FAIL "<<e.what()<<"\n";return false;}
}

} // namespace

int main(int argc, char** argv)
{
    if(argc==2&&std::string(argv[1])=="--lease-probe"){
        HANDLE h=OpenEventW(SYNCHRONIZE,FALSE,L"Local\\RVCRealtime.Rvcr.Rvcp.SingleControl");
        if(!h)return 1;CloseHandle(h);return 0;
    }
    const bool duplicateTest=argc==3&&std::string(argv[2])=="--duplicate";
    const bool switchTest = argc == 3 && std::string(argv[2]) == "--switch";
    const bool htmlTest = argc == 5 && (std::string(argv[2]) == "--html-settings" || std::string(argv[2]) == "--html-restore");
    if (argc != 2 && !switchTest && !htmlTest && !duplicateTest) {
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

    const bool selectionOk = (!duplicateTest || testDuplicate(effect,pluginMain,launchBaseline)) &&
        (!switchTest || testSelection(effect, launchBaseline)) &&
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
