// Audit-only. Compile exact product WorkerClient, use a controlled IPC fixture.
#include "WorkerClient.hpp"
#include <windows.h>
#include <mmsystem.h>
#pragma comment(lib, "winmm.lib")
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <thread>
#include <vector>
using namespace std::chrono_literals;
namespace fs=std::filesystem;
void require(bool ok,const char* message){if(!ok)throw std::runtime_error(message);}
template<class F> void until(F condition,const char* message){
    auto deadline=std::chrono::steady_clock::now()+15s; // test deadline only
    while(std::chrono::steady_clock::now()<deadline){
        if(condition())return;
        std::this_thread::sleep_for(20ms);
    }
    throw std::runtime_error(message);
}
DWORD readPid(const fs::path& p){DWORD pid=0;std::ifstream in(p);in>>pid;return pid;}
std::vector<DWORD> starts(const fs::path& root){
    std::vector<DWORD> out;std::ifstream in(root/"starts.txt");DWORD pid;
    while(in>>pid)out.push_back(pid);return out;
}
struct Process{
    HANDLE h=nullptr;
    explicit Process(DWORD pid):h(OpenProcess(SYNCHRONIZE|PROCESS_TERMINATE|PROCESS_QUERY_LIMITED_INFORMATION,FALSE,pid)){
        require(h!=nullptr,"OpenProcess failed");
    }
    ~Process(){if(h)CloseHandle(h);}
    bool exited()const{return WaitForSingleObject(h,0)==WAIT_OBJECT_0;}
    void kill(){require(TerminateProcess(h,99)!=FALSE,"injected TerminateProcess failed");}
    void wait(){until([&]{return exited();},"worker did not exit");}
    bool inJob()const{BOOL yes=FALSE;return IsProcessInJob(h,nullptr,&yes)&&yes;}
};
uint64_t select(rvc::WorkerClient& worker,const fs::path& root,const char* mode){
    return worker.selectModel((root/mode).string().c_str(),"");
}
void configure(rvc::WorkerClient& worker,const fs::path& root,const char* python){
    fs::create_directories(root);
    worker.setPath(rvc::kStateRvcRoot,root.string().c_str());
    worker.setPath(rvc::kStatePythonPath,python);
    worker.setSampleRate(48000);
}
DWORD ready(rvc::WorkerClient& worker,uint64_t gen,const fs::path& root){
    until([&]{return worker.isCurrentGeneration(gen)&&readPid(root/"ready.pid")!=0;},"ready generation missing");
    return readPid(root/"ready.pid");
}
void off(rvc::WorkerClient& worker,Process& child){
    worker.setEnabled(false);child.wait();
    until([&]{return worker.status()==rvc::kStatusOff&&!worker.isReady();},"worker not off");
}
std::size_t lines(const fs::path& p){
    std::ifstream f(p);std::string line;std::size_t n=0;while(std::getline(f,line))++n;return n;
}


int main(int argc,char**argv){
    if(argc!=3)return 2;
    try{
        struct TimerResolution {
            UINT period=0;
            TimerResolution(){
                TIMECAPS caps{};
                require(timeGetDevCaps(&caps,sizeof(caps))==TIMERR_NOERROR,"timer capabilities unavailable");
                period=caps.wPeriodMin;
                require(timeBeginPeriod(period)==TIMERR_NOERROR,"timer resolution unavailable");
            }
            ~TimerResolution(){timeEndPeriod(period);}
        } timer;
        auto root=fs::absolute(argv[1]);rvc::WorkerClient w;configure(w,root,argv[2]);
        const auto gen=select(w,root,"underflow");w.setEnabled(true);
        Process child(ready(w,gen,root));
        const size_t frames=480; // 10ms host callback at 48kHz, not a product setting
        std::vector<float> in(frames,0.125f),out(frames,-1.0f);
        require(w.blockFrames()==6240 && w.latencyFrames()==12480,"unexpected product geometry");
        auto next=std::chrono::steady_clock::now();
        bool established=false;
        for(int i=0;i<36;++i){
            auto r=w.transferAudio(gen,in.data(),out.data(),frames);
            if(r.converted)established=true;
            if(established)require(r.converted,"unexpected original after first wet");
            next+=10ms;std::this_thread::sleep_until(next);
        }
        require(established&&readPid(root/"blocked.pid")!=0,"could not establish conversion before injected delay");
        // Saturate the existing input ring with the second IPC request held.
        // This is deliberate fault injection, not a wall-clock latency test.
        for(size_t i=0;i<(1u<<20)/frames+4 && w.droppedBlocks()==0;++i){
            auto r=w.transferAudio(gen,in.data(),out.data(),frames);
            require(r.converted,"overflow incorrectly selected original");
        }
        require(w.droppedBlocks()>0&&!w.isCurrentGeneration(gen),"real ring overflow not induced");
        std::ofstream(root/"release-infer")<<"release";
        until([&]{return readPid(root/"recovery-loading.pid")!=0;},"same-model recovery not entered");
        for(int i=0;i<10;++i){
            auto r=w.transferAudio(gen,in.data(),out.data(),frames);
            require(r.read==0&&r.converted&&w.hasConvertedGeneration(gen),"same-generation recovery returned original or stale samples");
            std::this_thread::sleep_for(10ms);
        }
        std::ofstream(root/"release-recovery")<<"release";
        until([&]{return w.isCurrentGeneration(gen);},"same-model recovery did not finish");
        std::fill(in.begin(),in.end(),0.25f);
        bool fresh=false;next=std::chrono::steady_clock::now();
        for(int i=0;i<60;++i){
            auto r=w.transferAudio(gen,in.data(),out.data(),frames);
            require(r.converted,"same model returned original during priming or recovery");
            for(size_t j=0;j<r.read;++j){
                require(out[j]==0.0f||out[j]==0.25f,"stale audio after recovery");
                fresh=fresh||out[j]==0.25f;
            }
            next+=10ms;std::this_thread::sleep_until(next);
        }
        require(fresh,"fresh audio missing after recovery");
        require(starts(root).size()==1&&!child.exited(),"unexpected process restart");
        const auto newgen=select(w,root,"switch-B");
        require(!w.hasConvertedGeneration(gen)&&!w.hasConvertedGeneration(newgen),"wet selection history leaked to new model");
        until([&]{return readPid(root/"B-loading.pid")!=0;},"new model load not entered");
        auto r=w.transferAudio(newgen,in.data(),out.data(),frames);
        require(r.read==0&&!r.converted,"new model did not permit original during switch");
        std::ofstream(root/"release-B")<<"release";
        until([&]{return w.isCurrentGeneration(newgen);},"new model not ready");
        w.pauseModel();
        require(!w.hasConvertedGeneration(newgen),"explicit original did not clear selection");
        off(w,child);
        std::cout<<"OVERFLOW_STATE_NO_DRY_PASS; 480-frame host callbacks; genuine model switch and original retained; one Worker\n";
        return 0;
    }catch(const std::exception& e){std::cerr<<"RECOVERY_STATE_FAIL "<<e.what()<<"\n";return 1;}
}
