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
    if(argc<3)return 2;
    try{
        const fs::path base=fs::absolute(argv[1]);const char* python=argv[2];
        if(argc==4){
            auto root=base/"parent-crash";
            rvc::WorkerClient worker;configure(worker,root,python);
            auto gen=select(worker,root,"ready");worker.setEnabled(true);
            Process child(ready(worker,gen,root));require(child.inJob(),"worker not in job");
            std::ofstream(root/"host-ready.pid")<<readPid(root/"ready.pid");
            while(true)std::this_thread::sleep_for(1s);
        }
        {
            auto root=base/"startup-hang";rvc::WorkerClient worker;configure(worker,root,python);
            select(worker,root,"hang-start");worker.setEnabled(true);
            until([&]{return readPid(root/"startup.pid")!=0;},"hang injection did not start");
            Process child(readPid(root/"startup.pid"));require(child.inJob(),"startup worker not in job");
            off(worker,child);
            auto gen=select(worker,root,"ready");worker.setEnabled(true);
            Process next(ready(worker,gen,root));require(child.exited(),"overlapping worker");off(worker,next);
            require(starts(root).size()==2,"unexpected startup count");
            std::cout<<"STARTUP_HANG_CANCEL_PASS\n";
        }
        {
            auto root=base/"paused-exit";rvc::WorkerClient worker;configure(worker,root,python);
            auto gen=select(worker,root,"ready");worker.setEnabled(true);
            DWORD pid=ready(worker,gen,root);Process child(pid);
            worker.pauseModel();child.kill();child.wait();
            until([&]{return worker.status()==rvc::kStatusOff&&!worker.isReady();},"paused death not observed");
            require(starts(root).size()==1,"restarted while in original mode");
            fs::remove(root/"ready.pid");
            gen=select(worker,root,"ready");Process next(ready(worker,gen,root));
            require(starts(root).size()==2&&child.exited(),"paused recovery did not use one worker");off(worker,next);
            std::cout<<"PAUSED_EXIT_RECOVERY_PASS\n";
        }
        {
            auto root=base/"fail-once";rvc::WorkerClient worker;configure(worker,root,python);
            auto gen=select(worker,root,"fail-once");worker.setEnabled(true);
            Process child(ready(worker,gen,root));auto pids=starts(root);
            require(pids.size()==2&&pids[0]!=pids[1],"expected exactly one controlled retry");
            HANDLE old=OpenProcess(SYNCHRONIZE,FALSE,pids[0]);
            if(old){bool dead=WaitForSingleObject(old,0)==WAIT_OBJECT_0;CloseHandle(old);require(dead,"previous failed worker alive");}
            off(worker,child);std::cout<<"STARTUP_FAILURE_RETRY_PASS\n";
        }
        {
            auto root=base/"reload-hang";rvc::WorkerClient worker;configure(worker,root,python);
            auto gen=select(worker,root,"ready");worker.setEnabled(true);
            Process child(ready(worker,gen,root));
            select(worker,root,"hang-reload");
            until([&]{return readPid(root/"reload.pid")!=0;},"reload injection did not start");
            require(readPid(root/"reload.pid")==readPid(root/"ready.pid"),"reload started second worker");
            off(worker,child);fs::remove(root/"ready.pid");
            gen=select(worker,root,"ready");worker.setEnabled(true);
            Process next(ready(worker,gen,root));require(starts(root).size()==2&&child.exited(),"reload recovery failed");off(worker,next);
            std::cout<<"RELOAD_HANG_CANCEL_PASS\n";
        }
        {
            auto root=base/"auto-startup-hang";rvc::WorkerClient worker;configure(worker,root,python);
            auto gen=select(worker,root,"hang-once");worker.setEnabled(true);
            until([&]{return readPid(root/"startup.pid")!=0;},"automatic hang injection missing");
            Process first(readPid(root/"startup.pid"));
            Process second(ready(worker,gen,root));
            require(first.exited()&&starts(root).size()==2,"startup automatic recovery failed");
            off(worker,second);std::cout<<"AUTO_STARTUP_HANG_PASS\n";
        }
        {
            auto root=base/"auto-reload-hang";rvc::WorkerClient worker;configure(worker,root,python);
            auto gen=select(worker,root,"ready");worker.setEnabled(true);
            DWORD pid=ready(worker,gen,root);Process first(pid);
            gen=select(worker,root,"hang-reload");
            until([&]{return readPid(root/"reload.pid")==pid;},"automatic reload injection missing");
            until([&]{return worker.isCurrentGeneration(gen)&&readPid(root/"ready.pid")!=pid;},"reload automatic recovery failed");
            Process second(readPid(root/"ready.pid"));require(first.exited()&&starts(root).size()==2,"reload overlapped or restarted repeatedly");
            off(worker,second);std::cout<<"AUTO_RELOAD_HANG_PASS\n";
        }
        {
            auto root=base/"persistent-failure";rvc::WorkerClient worker;configure(worker,root,python);
            select(worker,root,"always-fail");worker.setEnabled(true);
            until([&]{return worker.statusText().find("Worker retry limit reached")!=std::string::npos;},"retry budget not enforced");
            auto pids=starts(root);require(pids.size()==4&&!worker.isReady(),"expected one attempt plus three retries");
            for(DWORD pid:pids){
                HANDLE h=OpenProcess(SYNCHRONIZE,FALSE,pid);
                if(h){bool exited=WaitForSingleObject(h,0)==WAIT_OBJECT_0;CloseHandle(h);require(exited,"failed worker survived");}
            }
            std::this_thread::sleep_for(2500ms);
            require(starts(root).size()==4,"persistent retry loop");
            auto gen=select(worker,root,"ready");Process next(ready(worker,gen,root));
            require(starts(root).size()==5,"new selection failed to reset budget");
            off(worker,next);std::cout<<"PERSISTENT_FAILURE_BUDGET_PASS\n";
        }
        return 0;
    }catch(const std::exception& e){std::cerr<<"FAULT_TEST_FAIL "<<e.what()<<"\n";return 1;}
}
