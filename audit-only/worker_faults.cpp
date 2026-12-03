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

void runCase(const fs::path& root,const char* python,bool partial){
    rvc::WorkerClient w;configure(w,root,python);
    auto gen=select(w,root,"underflow");w.setEnabled(true);
    Process child(ready(w,gen,root));
    const size_t n=w.blockFrames();
    require(w.latencyFrames()==2*n,"unexpected nominal latency");
    std::vector<float> a(n,0.125f),b(n,0.25f),c(n,0.375f),d(n,0.5f),e(n,0.625f),out(n,-1.0f);
    auto r=w.transferAudio(gen,a.data(),out.data(),n);
    require(r.read==n&&r.priming==n&&!r.converted,"first prime invalid");
    until([&]{return lines(root/"inferred.txt")==1;},"first inference missing");
    r=w.transferAudio(gen,b.data(),out.data(),n);
    require(r.read==n&&r.priming==n&&!r.converted,"second prime invalid");
    until([&]{return readPid(root/"blocked.pid")!=0;},"second inference not blocked");
    auto take=partial?n/2:n;
    r=w.transferAudio(gen,c.data(),out.data(),take);
    require(r.read==take&&r.priming==0&&r.converted,"first wet not established");
    for(size_t i=0;i<take;++i)require(out[i]==0.125f,"first wet incorrect");
    r=w.transferAudio(gen,d.data(),out.data(),n);
    const auto available=n-take;
    require(r.read==available&&r.converted,"unexpected shortage");
    for(size_t i=0;i<available;++i)require(out[i]==0.125f,"wrong partial output");
    std::ofstream(root/"release-infer")<<"release";
    until([&]{return lines(root/"inferred.txt")>=3;},"delayed inference not returned");
    std::this_thread::sleep_for(40ms); // fixture synchronization only
    r=w.transferAudio(gen,e.data(),out.data(),n);
    require(r.read==n&&r.converted&&r.priming==0,"fresh matched result unavailable");
    for(size_t i=0;i<n;++i){
        const float expected=partial&&i<n/2?0.25f:0.375f;
        require(out[i]==expected,"late result played instead of matching position");
    }
    require(starts(root).size()==1&&!child.exited(),"worker restarted");
    off(w,child);
    std::cout<<(partial?"PARTIAL":"FULL")<<"_UNDERRUN_TIMELINE_PASS discarded_frames="<<take<<" matched_frames="<<n<<"\n";
}
int main(int argc,char**argv){
    if(argc!=3)return 2;
    try{
        const auto base=fs::absolute(argv[1]);
        runCase(base/"full",argv[2],false);
        runCase(base/"partial",argv[2],true);
        return 0;
    }catch(const std::exception& e){std::cerr<<"TIMELINE_FAIL "<<e.what()<<"\n";return 1;}
}
