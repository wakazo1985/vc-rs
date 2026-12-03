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
void verifyFresh(rvc::WorkerClient& w,uint64_t gen,const fs::path& root,std::size_t initial){
    const auto frames=w.blockFrames();
    std::vector<float> in(frames,0.25f),out(frames,-99.0f);
    until([&]{return w.isCurrentGeneration(gen)&&lines(root/"reloads.txt")==1;},"overflow recovery did not complete");
    const auto old=lines(root/"inferred.txt");
    until([&]{return w.pushInput(in.data(),in.size())==in.size();},"fresh input rejected");
    until([&]{return lines(root/"inferred.txt")>old;},"fresh inference missing");
    // First two blocks are official latency priming; then fresh audio only.
    const auto prime=w.latencyFrames();
    std::vector<float> received(prime+frames,-99.0f);
    std::size_t n=0;
    until([&]{n+=w.popOutput(received.data()+n,received.size()-n);return n==received.size();},"fresh output missing");
    for(std::size_t i=0;i<prime;++i)require(received[i]==0.0f,"nonzero priming / stale output");
    for(std::size_t i=prime;i<received.size();++i)require(received[i]==0.25f,"stale or partial audio after overflow");
    require(starts(root).size()==1&&!w.statusText().empty(),"worker restarted");
    require(w.droppedBlocks()>0,"overflow not recorded");
}
int main(int argc,char**argv){
    if(argc!=3)return 2;
    try{
        const auto base=fs::absolute(argv[1]);const char* python=argv[2];
        {
            auto root=base/"input-overflow";rvc::WorkerClient w;configure(w,root,python);
            auto gen=select(w,root,"input-overflow");w.setEnabled(true);
            Process child(ready(w,gen,root));
            auto frames=w.blockFrames();
            std::vector<float> in(frames,0.125f),out(frames,99.0f);
            require(w.pushInput(in.data(),frames)==frames,"first block rejected");
            until([&]{return readPid(root/"blocked.pid")!=0;},"fixture did not block");
            // Fill the real ring while inference is blocked.
            bool rejected=false;
            for(std::size_t i=0;i<(1u<<20)/frames+3;++i){
                w.transferAudio(gen,in.data(),out.data(),frames);
                if(w.droppedBlocks()>0){rejected=true;break;}
            }
            require(rejected&&!w.isCurrentGeneration(gen),"input overflow not invalidated");
            require(w.transferAudio(gen,in.data(),out.data(),frames).read==0,"stale input overflow output exposed");
            require(w.popOutput(out.data(),frames)==0,"legacy pop exposed stale output");
            std::ofstream(root/"release-infer")<<"release";
            verifyFresh(w,gen,root,0);
            require(lines(root/"inferred.txt")==2,"old queued audio was inferred after input overflow");
            off(w,child);std::cout<<"INPUT_OVERFLOW_RECOVERY_PASS\n";
        }
        {
            auto root=base/"output-overflow";rvc::WorkerClient w;configure(w,root,python);
            auto gen=select(w,root,"output-overflow");w.setEnabled(true);
            Process child(ready(w,gen,root));
            const auto frames=w.blockFrames();
            std::vector<float> in(frames,0.125f);
            // Stop consuming output; pace each input by the fixture response.
            const auto blocks=((1u<<20)-w.latencyFrames())/frames+1;
            for(std::size_t i=0;i<blocks;++i){
                until([&]{return w.pushInput(in.data(),frames)==frames;},"output saturation input rejected");
                until([&]{return lines(root/"inferred.txt")>=i+1;},"output saturation inference missing");
            }
            until([&]{return w.droppedBlocks()>0;},"output overflow not recorded");
            verifyFresh(w,gen,root,blocks);
            off(w,child);std::cout<<"OUTPUT_OVERFLOW_RECOVERY_PASS\n";
        }
        return 0;
    }catch(const std::exception& e){std::cerr<<"BUFFER_TEST_FAIL "<<e.what()<<"\n";return 1;}
}
