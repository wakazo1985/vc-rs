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
int main(int argc,char**argv){
    if(argc!=3)return 2;
    try{
        const auto root=fs::absolute(argv[1]);rvc::WorkerClient worker;
        configure(worker,root,argv[2]);
        auto a=select(worker,root,"switch-A");worker.setEnabled(true);
        Process child(ready(worker,a,root));
        auto b=select(worker,root,"switch-B");
        until([&]{return readPid(root/"B-loading.pid")!=0;},"B did not enter loading");
        auto c=select(worker,root,"switch-C");
        auto d=select(worker,root,"switch-D");
        require(!worker.isCurrentGeneration(a)&&!worker.isCurrentGeneration(b)&&!worker.isCurrentGeneration(c)&&!worker.isCurrentGeneration(d),"stale or premature generation");
        std::vector<float> input(6240,0.1f),out(6240,0.0f);
        require(worker.transferAudio(b,input.data(),out.data(),out.size()).read==0,"B audio escaped during switch");
        require(worker.transferAudio(c,input.data(),out.data(),out.size()).read==0,"C audio escaped during switch");
        std::ofstream(root/"release-B")<<"release";
        until([&]{return worker.isCurrentGeneration(d);},"latest selection not ready");
        require(!worker.isCurrentGeneration(a)&&!worker.isCurrentGeneration(b)&&!worker.isCurrentGeneration(c),"stale generation became ready");
        std::ifstream records(root/"reloads.txt");std::vector<std::string> models;std::string value;
        while(records>>value)models.push_back(value);
        require(models==std::vector<std::string>({"switch-B","switch-D"}),"obsolete intermediate C was loaded or final D missing");
        require(starts(root).size()==1&&!child.exited(),"normal switching restarted worker");
        off(worker,child);
        std::cout<<"LATEST_SELECTION_PASS B completed, C coalesced, D current; one worker\n";
        return 0;
    }catch(const std::exception& e){std::cerr<<"SWITCH_TEST_FAIL "<<e.what()<<"\n";return 1;}
}
