// Audit-only. Compile exact product WorkerClient, use a controlled IPC fixture.
#include "WorkerClient.hpp"
#include <windows.h>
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
void probeUnderflow(const fs::path& root,const char* python,bool partial){
    rvc::WorkerClient w;configure(w,root,python);
    const auto gen=select(w,root,"underflow");w.setEnabled(true);
    Process child(ready(w,gen,root));
    const auto frames=w.blockFrames();
    require(w.latencyFrames()==2*frames,"unexpected existing priming");
    std::vector<float> input(frames,0.125f),fresh(frames,0.25f),out(frames,-99.0f);
    require(w.pushInput(input.data(),frames)==frames,"first input not queued");
    until([&]{return lines(root/"inferred.txt")==1;},"first result absent");
    auto prime=w.transferAudio(gen,input.data(),out.data(),frames);
    require(prime.read==frames&&!prime.converted,"first priming result invalid");
    until([&]{return readPid(root/"blocked.pid")!=0;},"second request not blocked");
    prime=w.transferAudio(gen,input.data(),out.data(),frames);
    require(prime.read==frames&&!prime.converted,"second priming result invalid");
    const auto take=partial?frames/2:frames;
    auto wet=w.transferAudio(gen,input.data(),out.data(),take);
    require(wet.read==take&&wet.converted,"converted audio was not established");
    for(size_t i=0;i<take;++i)require(out[i]==0.125f,"incorrect first converted samples");
    std::fill(out.begin(),out.end(),-99.0f);
    const auto shortage=w.transferAudio(gen,fresh.data(),out.data(),frames);
    const auto expected=partial?frames/2:0;
    require(shortage.read==expected&&shortage.converted,"unexpected shortage state");
    for(size_t i=0;i<expected;++i)require(out[i]==0.125f,"wrong partial result");
    for(size_t i=expected;i<frames;++i)require(out[i]==-99.0f,"transfer wrote beyond returned samples");
    std::cout<<(partial?"PARTIAL_UNDERRUN_OBSERVED":"FULL_UNDERRUN_OBSERVED")<<" frames_requested="<<frames<<" frames_returned="<<shortage.read<<" converted_flag="<<shortage.converted<<" missing="<<(frames-shortage.read)<<"\n";
    // Do not treat this known shortage as a repaired condition. RVCRealtime
    // zero-fills these missing samples, so the wet-only output has a gap.
    std::ofstream(root/"release-infer")<<"release";
    until([&]{return lines(root/"inferred.txt")>=2;},"late inference did not complete");
    std::fill(out.begin(),out.end(),-99.0f);
    std::size_t got=0;
    until([&]{got+=w.popOutput(out.data()+got,frames-got);return got==frames;},"late result absent");
    for(float v:out)require(v==0.125f,"unexpected late-result payload");
    require(starts(root).size()==1&&!child.exited(),"underrun restarted worker");
    std::cout<<"LATE_AUDIO_OBSERVED_AFTER_UNDERRUN old_result_samples="<<frames<<"\n";
    off(w,child);
}
int main(int argc,char**argv){
    if(argc!=3)return 2;
    try{
        const auto base=fs::absolute(argv[1]);
        probeUnderflow(base/"full",argv[2],false);
        probeUnderflow(base/"partial",argv[2],true);
        return 0;
    }catch(const std::exception& e){std::cerr<<"UNDERRUN_PROBE_FAIL "<<e.what()<<"\n";return 1;}
}
