#include "WorkerClient.hpp"
#include <array>
#include <iostream>
namespace rvc {
struct StabilityRegression {
    static int Run(){
        WorkerClient w;
        w.stopRequested_.store(true);
        w.thread_.join();
        constexpr uint64_t gen=3,version=4;
        w.modelVersion_=gen;w.configVersion_=version;
        w.enabled_=true;w.paused_=false;w.ready_=true;
        w.latencyFrames_=8;
        w.resetAudio(gen,version);
        std::array<float,4> input{.1f,.2f,.3f,.4f},out{};
        std::array<float,8> wet{.4f,.5f,.6f,.7f,.8f,.9f,.1f,.2f};
        if(w.outputRing_.push(wet.data(),8)!=8)return 1;
        auto a=w.transferAudio(gen,input.data(),out.data(),4);
        if(!a.converted||a.read!=4||out[0]!=wet[0])return 2;
        a=w.transferAudio(gen,input.data(),out.data(),4);
        if(a.read!=4)return 3;
        if(w.outputRing_.push(wet.data(),2)!=2)return 4;
        a=w.transferAudio(gen,input.data(),out.data(),4);
        if(a.read!=0||w.outputRing_.readable()!=2||w.primeRemaining_!=8)return 5;
        if(w.outputRing_.push(wet.data()+2,4)!=4)return 6;
        a=w.transferAudio(gen,input.data(),out.data(),4);
        if(a.read!=0||w.outputRing_.readable()!=6)return 7;
        if(w.outputRing_.push(wet.data()+6,2)!=2)return 8;
        a=w.transferAudio(gen,input.data(),out.data(),4);
        if(a.read!=4||out[0]!=wet[0])return 9;
        w.statusContextModel_=gen-1;w.statusContextConfig_=version;
        w.setStatus(kStatusError,"old generation");
        if(w.errorForGeneration(gen))return 10;
        w.statusContextModel_=gen;w.setStatus(kStatusError,"current generation");
        if(!w.errorForGeneration(gen)||w.terminalErrorForGeneration(gen))return 11;
        w.setStatus(kStatusError,"retry exhausted",true);
        if(!w.terminalErrorForGeneration(gen))return 14;
        w.configVersion_=version+1;
        if(w.errorForGeneration(gen)||w.terminalErrorForGeneration(gen))return 12;
        if(w.auditAudio(0).find("generation=0")==std::string::npos)return 13;
        std::cout<<"STABILITY_RING_REPRIME_AND_GENERATION_PASS\n";
        return 0;
    }
};
}
int main(){return rvc::StabilityRegression::Run();}
