#include "pluginterfaces/base/ipluginbase.h"
#include "pluginterfaces/vst/ivstcomponent.h"
#include "pluginterfaces/vst/ivstaudioprocessor.h"
#include "pluginterfaces/vst/ivsteditcontroller.h"
#include "pluginterfaces/vst/vstspeaker.h"
#include "public.sdk/source/vst/hosting/hostclasses.h"
#include <windows.h>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <fstream>
#include <filesystem>
#include <algorithm>
#include <thread>
#include <stdexcept>
#include <cstring>
using namespace Steinberg;
using namespace Steinberg::Vst;
using namespace std::chrono_literals;
using Clock=std::chrono::steady_clock;
static void need(bool ok,const char* what){if(!ok)throw std::runtime_error(what);}
static void messages(){MSG msg;while(PeekMessageW(&msg,nullptr,0,0,PM_REMOVE)){TranslateMessage(&msg);DispatchMessageW(&msg);}}
int wmain(int argc,wchar_t** argv){
  if(argc!=3){std::cerr<<"usage: deployed_host actual-vst3-binary stop-file\n";return 2;}
  try{
    HMODULE dll=LoadLibraryW(argv[1]);need(dll!=nullptr,"LoadLibraryW");
    using Init=bool (*)();using Factory=IPluginFactory* (PLUGIN_API*)();
    auto init=reinterpret_cast<Init>(GetProcAddress(dll,"InitDll"));
    auto exitDll=reinterpret_cast<Init>(GetProcAddress(dll,"ExitDll"));
    auto get=reinterpret_cast<Factory>(GetProcAddress(dll,"GetPluginFactory"));
    need(get!=nullptr,"GetPluginFactory");
    if(init)need(init(),"InitDll");
    auto factory=get();need(factory!=nullptr,"factory");
    IComponent* component=nullptr;
    for(int i=0;i<factory->countClasses();++i){
      PClassInfo info{};if(factory->getClassInfo(i,&info)!=kResultOk)continue;
      if(std::strcmp(info.category,kVstAudioEffectClass)==0){
        need(factory->createInstance(info.cid,IComponent::iid,(void**)&component)==kResultOk&&component,"create audio component");break;
      }
    }
    need(component!=nullptr,"component class");
    auto* host=new HostApplication;
    need(component->initialize(host)==kResultOk,"initialize");
    IAudioProcessor* proc=nullptr;
    need(component->queryInterface(IAudioProcessor::iid,(void**)&proc)==kResultOk&&proc,"processor");
    IEditController* controller=nullptr;
    need(component->queryInterface(IEditController::iid,(void**)&controller)==kResultOk&&controller,"combined edit controller");
    SpeakerArrangement inArr=SpeakerArr::kStereo,outArr=SpeakerArr::kStereo;
    need(proc->setBusArrangements(&inArr,1,&outArr,1)==kResultOk,"stereo buses");
    need(component->activateBus(kAudio,kInput,0,true)==kResultOk,"input bus");
    need(component->activateBus(kAudio,kOutput,0,true)==kResultOk,"output bus");
    ProcessSetup setup{};setup.processMode=kRealtime;setup.symbolicSampleSize=kSample32;setup.maxSamplesPerBlock=512;setup.sampleRate=48000.;
    need(proc->setupProcessing(setup)==kResultOk,"setupProcessing");
    need(component->setActive(true)==kResultOk,"setActive");
    need(proc->setProcessing(true)==kResultOk,"setProcessing");
    float left[512],right[512],ol[512],orr[512];float* ins[]={left,right};float* outs[]={ol,orr};
    AudioBusBuffers ib{},ob{};ib.numChannels=2;ib.channelBuffers32=ins;ob.numChannels=2;ob.channelBuffers32=outs;
    ProcessData data{};data.processMode=kRealtime;data.symbolicSampleSize=kSample32;data.numSamples=512;data.numInputs=1;data.numOutputs=1;data.inputs=&ib;data.outputs=&ob;
    uint64_t frames=0,blocks=0,invalid=0,nonmono=0,quiet=0,dryMismatch=0,overrun=0;
    double peak=0,maxProcessMs=0;uint64_t lastReport=0;
    uint32_t lastLatency=proc->getLatencySamples();
    std::cout<<"HOST_LATENCY "<<lastLatency<<std::endl;
    const auto start=Clock::now();
    auto next=start;
    std::cout<<"DEPLOYED_HOST_READY 48000Hz 512 frames"<<std::endl;
    const std::filesystem::path stop=argv[2];
    while(!std::filesystem::exists(stop)&&Clock::now()-start<12min){
      messages();
      const auto latency=proc->getLatencySamples();
      if(latency!=lastLatency){std::cout<<"HOST_LATENCY "<<latency<<std::endl;lastLatency=latency;}
      for(int i=0;i<512;++i){
        const double t=double(frames+i)/48000.0;
        const double e=.10+.03*std::sin(6.283185307*2.1*t);
        const float tone=float(e*(std::sin(6.283185307*180*t)+.3*std::sin(6.283185307*360*t)));
        // Alternate right-only, left-only and asymmetric stereo; test downmix, not merely equal inputs.
        const auto mode=(blocks/94)%3;
        left[i]=mode==0?0.f:tone;right[i]=mode==1?0.f:mode==2?tone*.3f:tone;
        ol[i]=orr[i]=NAN;
      }
      const auto before=Clock::now();
      const auto result=proc->process(data);
      const double ms=std::chrono::duration<double,std::milli>(Clock::now()-before).count();
      maxProcessMs=std::max(maxProcessMs,ms);if(ms>512./48.)++overrun;
      need(result==kResultOk,"process returned error");
      double blockPeak=0,err=0;
      for(int i=0;i<512;++i){
        if(!std::isfinite(ol[i])||!std::isfinite(orr[i])){++invalid;continue;}
        if(std::abs(ol[i]-orr[i])>1e-6f)++nonmono;
        err=std::max(err,double(std::abs(ol[i]-(left[i]+right[i])*.5f)));
        blockPeak=std::max(blockPeak,double(std::abs(ol[i])));
      }
      if(blockPeak<1e-5)++quiet;
      if(err>1e-5)++dryMismatch;
      if(blocks<94)need(err<=1e-5,"startup asymmetric stereo downmix mismatch");
      peak=std::max(peak,blockPeak);frames+=512;++blocks;
      if(blocks-lastReport>=94){
        std::cout<<"AUDIO blocks="<<blocks<<" quiet="<<quiet<<" invalid="<<invalid<<" nonmono="<<nonmono<<" different_from_dry="<<dryMismatch<<" process_overrun="<<overrun<<" max_process_ms="<<maxProcessMs<<" peak="<<peak<<std::endl;lastReport=blocks;
      }
      next+=std::chrono::microseconds(10667);
      if(next<Clock::now()-100ms)next=Clock::now();
      while(Clock::now()<next){messages();std::this_thread::sleep_for(1ms);}
    }
    need(std::filesystem::exists(stop),"scenario timeout");
    proc->setProcessing(false);component->setActive(false);
    controller->release();proc->release();component->terminate();component->release();host->release();factory->release();
    if(exitDll)exitDll();FreeLibrary(dll);
    std::cout<<"AUDIO_FINAL blocks="<<blocks<<" quiet="<<quiet<<" invalid="<<invalid<<" nonmono="<<nonmono<<" different_from_dry="<<dryMismatch<<" process_overrun="<<overrun<<" max_process_ms="<<maxProcessMs<<" peak="<<peak<<std::endl;
    return blocks>0&&invalid==0&&nonmono==0&&quiet==0&&overrun==0&&peak<=1.0?0:1;
  }catch(const std::exception& e){std::cerr<<"HOST_FAIL "<<e.what()<<std::endl;return 1;}
}
