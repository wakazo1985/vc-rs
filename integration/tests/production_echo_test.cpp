#include <cstddef>
#include <atomic>
#include <cmath>
#include <iostream>
#include <memory>
#include "HotkeyState.hpp"
#include "echo/Delay.h"

using sample=float;
// Only the host and key source are stubbed. The production ProcessBlock
// implementation is included verbatim from RVCRealtime.cpp at build time.
struct RVCRealtime {
  int mOutputSource=-1, source=0, channels=2, inputChannels=2;
  std::atomic<int> mAudibleSlot{-1};
  std::atomic<bool> mControlOwner{true};
  std::unique_ptr<Sherbert::Delay> mHoldEcho;
  voicebank::HotkeyEvents mHotkeyCapture;
  uint64_t mLastEchoState=0;
  int mLastEchoSource=-1;
  int NOutChansConnected() const {return channels;}
  int NInChansConnected() const {return inputChannels;}
  void ProcessVoiceBlock(sample** in,sample** out,int n){
    mOutputSource=source;
    for(int c=0;c<channels;++c)
      for(int i=0;i<n;++i) out[c][i]=inputChannels>0?in[0][i]:0.f;
  }
  void ProcessBlock(sample**,sample**,int);
};
#include "production_echo_block.inc"
#define CHECK(x) do {if(!(x)){std::cerr<<"FAIL "<<__LINE__<<" rate="<<rate<<"\n";return 1;}}while(0)
int main(){
 for(int rate:{44100,48000,96000}){
  RVCRealtime p;
  p.mHoldEcho=std::make_unique<Sherbert::Delay>(500,.6f,float(rate));
  const int delay=rate/2;
  auto sampleAt=[&](float x){
    float a=x,b=x,l=-99,r=-99;
    float* in[]={&a,&b}; float* out[]={&l,&r};
    p.ProcessBlock(in,out,1);
    return std::abs(l-r)<1e-6f?l:-999.f;
  };
  auto equal=[](float a,float b){return std::abs(a-b)<1e-6f;};
  CHECK(equal(sampleAt(1.f),1.f));
  p.mHotkeyCapture.Event(5,true);
  CHECK(equal(sampleAt(1.f),.4f));
  for(int i=1;i<delay;++i) CHECK(equal(sampleAt(0),0));
  CHECK(equal(sampleAt(0),.6f));
  p.mHotkeyCapture.Event(5,true); // repeat does not reset buffer
  CHECK(equal(sampleAt(1.f),.4f));
  for(int i=1;i<delay;++i) CHECK(equal(sampleAt(0),0));
  CHECK(equal(sampleAt(0),.6f));
  CHECK(equal(sampleAt(1.f),.4f));
  p.mHotkeyCapture.Event(5,false);
  CHECK(equal(sampleAt(.25f),.25f));
  p.mHotkeyCapture.Event(5,true);
  for(int i=0;i<=delay;++i) CHECK(equal(sampleAt(0),0));
  CHECK(equal(sampleAt(1.f),.4f));
  // Release and repress between callbacks, without a sampled dry block.
  p.mHotkeyCapture.Event(5,false);p.mHotkeyCapture.Event(5,true);
  for(int i=0;i<=delay;++i) CHECK(equal(sampleAt(0),0));
  CHECK(equal(sampleAt(1.f),.4f));
  p.source=2; // old voice must not leak into new voice
  for(int i=0;i<=delay;++i) CHECK(equal(sampleAt(0),0));
  CHECK(p.mAudibleSlot.load()==2);
  CHECK(equal(sampleAt(1.f),.4f));
  // Missing key-up: Stage08 recovery must turn off the production effect.
  p.mHotkeyCapture.Reconcile(0);p.mHotkeyCapture.Reconcile(0);
  CHECK(equal(sampleAt(.25f),.25f));
  p.mHotkeyCapture.Event(5,true);
  for(int i=0;i<=delay;++i) CHECK(equal(sampleAt(0),0));
  CHECK(equal(sampleAt(1.f),.4f));
  p.inputChannels=0;CHECK(equal(sampleAt(0),0));p.inputChannels=2;
  for(int i=0;i<=delay;++i) CHECK(equal(sampleAt(0),0));
  std::cout<<"STAGE09_ECHO_PASS rate="<<rate<<"\n";
 }
}
