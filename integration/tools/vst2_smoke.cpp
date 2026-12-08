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
#include <limits>
#include <array>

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

// Test-only metrics. A changed waveform is not proof of valid RVC output.
// Compare the known original and two-block dry delay, reject unwritten or
// nonfinite samples, and use the existing numerical tolerance.
struct Metrics {
    double rms=0,dryError=0,stereoError=0,delayedDryError=0;
    double centeredRms=0,affineDryError=0,affineDelayedError=0;
    bool finite=true,hasDelay=false;
};
constexpr double kTestTolerance=1e-6;
// Residual after fitting y = a*x+b, including constant and gain-only output.
// Test-only least-squares fit: no change to product audio or parameters.
double affineResidual(const std::vector<float>& x,const std::vector<float>& y)
{
    double mx=0,my=0;
    for(size_t i=0;i<x.size();++i){mx+=x[i];my+=y[i];}
    mx/=x.size();my/=x.size();
    double xx=0,xy=0;
    for(size_t i=0;i<x.size();++i){
        const double dx=double(x[i])-mx,dy=double(y[i])-my;
        xx+=dx*dx;xy+=dx*dy;
    }
    const double gain=xx>0?xy/xx:0;
    double error=0;
    for(size_t i=0;i<x.size();++i){
        const double diff=(double(y[i])-my)-gain*(double(x[i])-mx);
        error=std::max(error,std::abs(diff));
    }
    return error;
}
Metrics measure(const std::vector<float>& input,const std::vector<float>& left,
                const std::vector<float>& right,const std::vector<float>* delayed=nullptr)
{
    Metrics m;
    m.hasDelay=delayed!=nullptr;
    if(input.empty()||left.size()!=input.size()||right.size()!=input.size()||
       (delayed&&delayed->size()!=input.size())){m.finite=false;return m;}
    for(size_t i=0;i<input.size();++i){
        if(!std::isfinite(input[i])||!std::isfinite(left[i])||!std::isfinite(right[i])||
           (delayed&&!std::isfinite((*delayed)[i]))){
            m.finite=false;continue;
        }
        m.rms+=double(left[i])*left[i];
        m.dryError=std::max(m.dryError,double(std::abs(left[i]-input[i])));
        m.stereoError=std::max(m.stereoError,double(std::abs(left[i]-right[i])));
        if(delayed)m.delayedDryError=std::max(m.delayedDryError,double(std::abs(left[i]-(*delayed)[i])));
    }
    m.rms=std::sqrt(m.rms/input.size());
    if(m.finite){
        double mean=0;
        for(float v:left)mean+=v;
        mean/=left.size();
        double centered=0;
        for(float v:left){const double d=double(v)-mean;centered+=d*d;}
        m.centeredRms=std::sqrt(centered/left.size());
        m.affineDryError=affineResidual(input,left);
        if(delayed)m.affineDelayedError=affineResidual(*delayed,left);
    }
    return m;
}
bool validDry(const Metrics& m)
{
    return m.finite&&m.stereoError<=kTestTolerance&&m.dryError<=kTestTolerance;
}
bool validWet(const Metrics& m)
{
    return m.finite&&m.stereoError<=kTestTolerance&&m.rms>kTestTolerance&&
        m.centeredRms>kTestTolerance&&m.dryError>kTestTolerance&&m.affineDryError>kTestTolerance&&
        (!m.hasDelay||(m.delayedDryError>kTestTolerance&&m.affineDelayedError>kTestTolerance));
}
bool testDetector()
{
    const float nan=std::numeric_limits<float>::quiet_NaN();
    const std::vector<float> in{.1f,.2f,-.1f,-.2f},delayed{.2f,-.1f,.1f,-.2f},
        wet{.3f,-.1f,.2f,-.3f},zero(4,0.f),bad{.3f,nan,.2f,-.3f},
        inf{.3f,std::numeric_limits<float>::infinity(),.2f,-.3f};
    if(!validDry(measure(in,in,in,&delayed))||validWet(measure(in,in,in,&delayed)))return false;
    if(validWet(measure(in,delayed,delayed,&delayed)))return false;
    if(validWet(measure(in,zero,zero,&delayed)))return false;
    if(validWet(measure(in,wet,in,&delayed)))return false;
    if(validWet(measure(in,bad,bad,&delayed))||validDry(measure(in,bad,bad,&delayed)))return false;
    if(validWet(measure(in,inf,inf,&delayed)))return false;
    if(validWet(measure(in,wet,std::vector<float>{.3f,-.1f},&delayed)))return false;
    const std::vector<float> dc(4,.1f),gain{.05f,.1f,-.05f,-.1f},
        shifted{.2f,.3f,0.f,-.1f}, delayedGain{.1f,-.05f,.05f,-.1f},
        inverted{-.1f,-.2f,.1f,.2f}, dcOffsetGain{.15f,.2f,.05f,0.f};
    const std::vector<float>* fakes[]={&dc,&gain,&shifted,&delayedGain,&inverted,&dcOffsetGain};
    const char* labels[]={"DC","gain","offset","delayed gain","inverted","offset gain"};
    for(unsigned i=0;i<6;++i){
        if(validWet(measure(in,*fakes[i],*fakes[i],&delayed))){std::cerr<<"STAGE13_FALSE_POSITIVE "<<labels[i]<<'\n';return false;}
    }
    if(validWet(measure(in,wet,wet,&bad)))return false;
    if(validWet(measure(in,wet,wet,&inf)))return false;
    if(!validWet(measure(in,wet,wet,&delayed)))return false;
    std::cout<<"STAGE13_DETECTOR_PASS: DC, gain, offset, polarity inversion, delayed gain and invalid reference rejected\n";
    std::cout<<"AUDIO_DETECTOR_PASS: current dry, delayed dry, silence, mismatch, NaN, infinity, short buffer rejected; known wet accepted\n";
    return true;
}

// Test-only: slow host pumping permits CPU functional checks without claiming realtime throughput.
using PluginEntry = AEffect* (VSTCALLBACK*)(audioMasterCallback);
bool testSelection(AEffect* effect, std::size_t startCount,bool strictAudio=false,PluginEntry standbyFactory=nullptr)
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
    std::array<std::vector<float>,2> history;
    size_t blocks=0;
    auto pump = [&]() {
        // Test signal only: a non-repeating amplitude envelope makes the
        // known two-block delayed dry different from current dry.
        for (int i = 0; i < frames; ++i) {
            const double t=double(offset+i)/48000.0;
            in[i]=float((0.08+0.02*std::sin(2*pi*0.731*t))*std::sin(2*pi*220*t));
        }
        offset += frames;
        std::fill(left.begin(),left.end(),std::numeric_limits<float>::quiet_NaN());
        std::fill(right.begin(),right.end(),std::numeric_limits<float>::quiet_NaN());
        effect->processReplacing(effect, inputs, outputs, frames);
        auto& old=history[blocks%2];
        const auto m=measure(in,left,right,blocks>=2?&old:nullptr);
        old=in;++blocks;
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
    auto dispatchMessages = []() {
        MSG msg{};
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&msg); DispatchMessageW(&msg);
        }
    };
    // Host message pump is required by the existing iPlug2 idle timer.
    for (int i=0;i<20;++i) {
        dispatchMessages(); if(!validDry(pump()))return false; std::this_thread::sleep_for(20ms);
    }
    if (workerLaunchCount() != startCount) {
        std::cerr << "Original mode launched a worker\n"; return false;
    }
    // Verify independent normalized parameters (pitch -24..24, index/RMS 0..1).
    const int ids[] = {1,3,4,13,14,15,16,17,18,19,20,21};
    const float expected[] = {36.f/48.f,0.f,0.5f,39.f/48.f,1.f,0.25f,16.f/48.f,0.5f,0.5f,24.f/48.f,0.3f,0.5f};
    for (int i = 0; i < 12; ++i) {
        const float actual = effect->getParameter(effect, ids[i]);
        std::cout << "PARAM id=" << ids[i] << " actual=" << actual << " expected=" << expected[i] << std::endl;
        if (!std::isfinite(actual) || std::abs(actual - expected[i]) > 1e-5f) return false;
    }
    effect->setParameter(effect, 13, 0.5f);
    if (std::abs(effect->getParameter(effect,1)-expected[0]) > 1e-5f ||
        std::abs(effect->getParameter(effect,16)-expected[6]) > 1e-5f ||
        std::abs(effect->getParameter(effect,19)-expected[9]) > 1e-5f) return false;
    effect->setParameter(effect,13,expected[3]);
    // Test-only lifetime: close a real competing plugin before releasing the owner.
    struct Standby {
        AEffect* e=nullptr;
        ~Standby(){if(e){e->dispatcher(e,effMainsChanged,0,0,nullptr,0.f);e->dispatcher(e,effClose,0,0,nullptr,0.f);}}
    } standby;
    std::vector<float> standbyLeft(frames),standbyRight(frames);
    float* standbyOutputs[]={standbyLeft.data(),standbyRight.data()};
    auto pumpStandby=[&](){
        if(!standby.e)return true;
        std::fill(standbyLeft.begin(),standbyLeft.end(),std::numeric_limits<float>::quiet_NaN());
        std::fill(standbyRight.begin(),standbyRight.end(),std::numeric_limits<float>::quiet_NaN());
        standby.e->processReplacing(standby.e,inputs,standbyOutputs,frames);
        return validDry(measure(in,standbyLeft,standbyRight));
    };
    const int sequence[] = {1,1,2,2,0,2,3,3,4,4,0,4,1,0};
    bool success = true;
    int totalSilent=0;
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
            if(!pumpStandby())fail("standby did not emit original audio");
            if (!last.finite || last.stereoError > 1e-6) fail("nonfinite or stereo mismatch");
            const bool dry = validDry(last);
            const bool delayedDry=last.hasDelay && last.delayedDryError<=kTestTolerance && !dry;
            if(slot!=0 && delayedDry && last.rms>kTestTolerance)fail("delayed dry mistaken for wet");
            if (slot != 0 && dry) {
                ++dryBlocks;
                if (converted || slot == prior) fail("unexpected dry after conversion");
            }
            const bool good = slot==0?dry:validWet(last);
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
            if(good || (slot!=0 && !dry && last.rms<=kTestTolerance)){
                // HTTP publication is on the idle thread. The previous audio
                // block's output source must agree with the requested slot.
                httplib::Client client("127.0.0.1",18765);
                client.set_connection_timeout(1,0);client.set_read_timeout(1,0);
                const auto state=client.Get("/status");
                std::cout<<"AUDIO_TRACE slot="<<slot<<" prior="<<prior
                    <<" rms="<<last.rms<<" good="<<good<<" state="
                    <<(state?state->body:"HTTP unavailable")<<std::endl;
                if(!good)continue;
                const std::string source="\"output_slot\":"+std::to_string(slot);
                if(!state||state->status!=200||state->body.find(source)==std::string::npos||
                   state->body.find("\"worker_error\":false")==std::string::npos){
                    fail("output source or Worker status mismatch");
                }
            }
        }
        totalSilent+=steadySilentBlocks;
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
        if(standbyFactory && slot==1 && !standby.e){
            standby.e=standbyFactory(hostCallback);
            if(!standby.e||!standby.e->dispatcher||!standby.e->processReplacing)return false;
            standby.e->dispatcher(standby.e,effOpen,0,0,nullptr,0.f);
            standby.e->dispatcher(standby.e,effSetSampleRate,0,0,nullptr,48000.f);
            standby.e->dispatcher(standby.e,effSetBlockSize,0,frames,nullptr,0.f);
            standby.e->dispatcher(standby.e,effMainsChanged,0,1,nullptr,0.f);
            standby.e->setParameter(standby.e,engine,1.f);
            standby.e->setParameter(standby.e,character,.75f);
            for(int j=0;j<25;++j){
                dispatchMessages();if(!pumpStandby())return false;
                std::this_thread::sleep_for(20ms);
            }
            if(workerLaunchCount()!=startCount+1)return false;
            std::cout<<"STAGE12_STANDBY_DRY_PASS owner converting, competing plugin original, one Worker launch"<<std::endl;
        }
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
    std::cout<<"AUDIO_CONTINUITY_"<<(totalSilent==0?"PASS":"FAIL")
             <<" steady_silent_blocks="<<totalSilent<<" paced_cpu_only=1"<<std::endl;
    // Functional tests and continuous-audio acceptance are distinct.
    // Strict mode must fail if any non-silent input produced a silent wet block.
    if(standbyFactory){
        if(!standby.e||workerLaunchCount()!=startCount+1)return false;
        std::cout<<"STAGE12_ONE_WORKER_PASS across actual model selection sequence"<<std::endl;
    }
    return success && (!strictAudio || totalSilent==0);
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
        // Reject invalid updates after a valid save, not only during first setup.
        auto badUpdate=values;
        put(badUpdate,"p13","17"); put(badUpdate,"index0",index+".missing");
        if(!waitSave(badUpdate,"settings_failed"))return false;
        auto preserved=get();
        if(value(preserved,"root")!=root||value(preserved,"index0")!=index||
           std::abs(std::stod(value(preserved,"p13"))-16.0)>1e-6){
            std::cerr<<"Rejected update changed the saved configuration\n";return false;
        }
        std::cout<<"HTML_INVALID_UPDATE_PRESERVED\n";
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
    if(argc==2&&std::string(argv[1])=="--self-test")return testDetector()?EXIT_SUCCESS:EXIT_FAILURE;
    const bool strictAudio=argc==3&&std::string(argv[2])=="--switch-strict";
    const bool ownerTest=argc==3&&std::string(argv[2])=="--switch-owner";
    const bool switchTest=argc==3&&(std::string(argv[2])=="--switch"||strictAudio||ownerTest);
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
    bool finite=true;
    for (VstInt32 i = 0; i < frames; ++i) {
        const auto index = static_cast<std::size_t>(i);
        finite=finite&&std::isfinite(outputLeft[index])&&std::isfinite(outputRight[index]);
        const float mono = 0.5f * (left[index] + right[index]);
        maxError = std::max(maxError, std::abs(outputLeft[index] - mono));
        maxError = std::max(maxError, std::abs(outputRight[index] - mono));
    }

    // Exercise each parameter via the host, and verify edits affect only that ID.
    const int ids[]={1,2,3,4,13,22,14,15,16,23,17,18,19,24,20,21,5,6,7,8,9,10,11,25,26,27,28,29,30};
    constexpr int expectedParams=31;
    static_assert(sizeof(ids)/sizeof(ids[0])==expectedParams-2,"Every non-engine/non-selection parameter must be tested");
    bool independentOk=effect->numParams==expectedParams && effect->getParameter && effect->setParameter;
    if(independentOk){
        float before[expectedParams]{};
        for(int i=0;i<expectedParams;++i) before[i]=effect->getParameter(effect,i);
        for(int id:ids){
            const float change=before[id]<0.5f?1.f:0.f;
            effect->setParameter(effect,id,change);
            if(std::abs(effect->getParameter(effect,id)-change)>1e-5f)independentOk=false;
            for(int other=0;other<expectedParams;++other)if(other!=id&&std::abs(effect->getParameter(effect,other)-before[other])>1e-5f)independentOk=false;
            effect->setParameter(effect,id,before[id]);
            if(std::abs(effect->getParameter(effect,id)-before[id])>1e-5f)independentOk=false;
        }
        std::cout << "VOICE_PARAMETER_ISOLATION_" << (independentOk?"PASS":"FAIL") << " 16 individual + 7 shared + 3 echo + 3 robot host parameters" << std::endl;
    }
    const bool selectionOk = independentOk && (!switchTest || testSelection(effect, launchBaseline,strictAudio,ownerTest?pluginMain:nullptr)) &&
        (!htmlTest || (testHtmlSettings(effect,argv[3],argv[4],std::string(argv[2])=="--html-restore") && workerLaunchCount()==launchBaseline));
    const VstInt32 inputsCount = effect->numInputs;
    const VstInt32 outputsCount = effect->numOutputs;
    const VstInt32 paramsCount = effect->numParams;
    effect->dispatcher(effect, effMainsChanged, 0, 0, nullptr, 0.0f);
    effect->dispatcher(effect, effClose, 0, 0, nullptr, 0.0f);
    FreeLibrary(module);

    if (!finite || !selectionOk || inputsCount != 2 || outputsCount != 2 || paramsCount != 31 || maxError > 1e-6f) {
        std::cerr << "Unexpected VST2 behavior: inputs=" << inputsCount
                  << " outputs=" << outputsCount << " params=" << paramsCount
                  << " max_error=" << maxError << '\n';
        return EXIT_FAILURE;
    }

    std::cout << "VST2 OK inputs=" << inputsCount << " outputs=" << outputsCount
              << " params=" << paramsCount << " dry_max_error=" << maxError << '\n';
    if (switchTest) std::cout << "Single official Worker selection functional test passed (paced CPU; not a realtime or voice quality certificate)\n";
    return EXIT_SUCCESS;
}
