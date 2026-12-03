// Audit-only. Compile exact product WorkerClient, use a controlled IPC fixture.
#include "WorkerClient.hpp"
#include "RealtimePolicy.hpp"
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

void fresh(rvc::WorkerClient& w,uint64_t gen,const fs::path& root,Process& child){
    until([&]{return lines(root/"reloads.txt")==1&&w.isCurrentGeneration(gen);},"reset did not complete");
    const auto frames=w.blockFrames();
    const auto prior=lines(root/"inferred.txt");
    std::vector<float> in(frames,0.25f),out(w.latencyFrames()+frames,-1.0f);
    require(w.pushInput(in.data(),frames)==frames,"fresh input refused");
    until([&]{return lines(root/"inferred.txt")>prior;},"fresh inference missing");
    size_t n=0;
    until([&]{n+=w.popOutput(out.data()+n,out.size()-n);return n==out.size();},"fresh output missing");
    for(size_t i=0;i<w.latencyFrames();++i)require(out[i]==0.0f,"old data in priming");
    for(size_t i=w.latencyFrames();i<out.size();++i)require(out[i]==0.25f,"stale data after reset");
    require(starts(root).size()==1&&!child.exited(),"unexpected restart");
    off(w,child);
}
int main(int argc,char**argv){
    if(argc!=3)return 2;
    try{
        const auto base=fs::absolute(argv[1]);const char* python=argv[2];
        const auto expiry=std::chrono::milliseconds(static_cast<int>(rvc::kDefaultMaxLatencyMs))+100ms;
        {
            auto root=base/"late-response";rvc::WorkerClient w;configure(w,root,python);
            auto gen=select(w,root,"input-overflow");w.setEnabled(true);
            Process child(ready(w,gen,root));
            std::vector<float> in(w.blockFrames(),0.125f),out(w.blockFrames(),-1.0f);
            require(w.pushInput(in.data(),in.size())==in.size(),"late fixture input rejected");
            until([&]{return readPid(root/"blocked.pid")!=0;},"fixture did not block");
            std::this_thread::sleep_for(expiry);
            std::ofstream(root/"release-infer")<<"release";
            until([&]{return w.droppedBlocks()>0;},"expired response not rejected");
            fresh(w,gen,root,child);
            std::cout<<"EXPIRED_RESPONSE_PASS public 300ms policy; one Worker\n";
        }
        {
            auto root=base/"late-output";rvc::WorkerClient w;configure(w,root,python);
            auto gen=select(w,root,"output-overflow");w.setEnabled(true);
            Process child(ready(w,gen,root));
            std::vector<float> in(w.blockFrames(),0.125f),prime(w.latencyFrames(),-1.0f),out(w.blockFrames(),-1.0f);
            require(w.popOutput(prime.data(),prime.size())==prime.size(),"priming not drained");
            require(w.pushInput(in.data(),in.size())==in.size(),"queued input rejected");
            until([&]{return lines(root/"inferred.txt")==1;},"queued result missing");
            std::this_thread::sleep_for(expiry);
            require(w.popOutput(out.data(),out.size())==0,"expired output escaped");
            require(w.droppedBlocks()>0,"expired output not counted");
            fresh(w,gen,root,child);
            std::cout<<"EXPIRED_OUTPUT_PASS public 300ms policy; one Worker\n";
        }
        {
            auto root=base/"late-input";rvc::WorkerClient w;configure(w,root,python);
            auto gen=select(w,root,"output-overflow");w.setEnabled(true);
            Process child(ready(w,gen,root));
            std::vector<float> in(w.blockFrames(),0.125f);
            require(w.pushInput(in.data(),in.size()/2)==in.size()/2,"partial input rejected");
            std::this_thread::sleep_for(expiry);
            until([&]{return w.droppedBlocks()>0;},"expired incomplete input not discarded");
            require(lines(root/"inferred.txt")==0,"expired input inferred");
            fresh(w,gen,root,child);
            std::cout<<"EXPIRED_INPUT_PASS public 300ms policy; one Worker\n";
        }
        return 0;
    }catch(const std::exception& e){std::cerr<<"AGE_POLICY_FAIL "<<e.what()<<"\n";return 1;}
}
