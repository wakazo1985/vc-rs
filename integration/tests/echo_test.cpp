#include <cstddef>
#include "echo/Delay.h"
#include "HotkeyState.hpp"
#include <cmath>
#include <iostream>
int main(){
  for(int rate:{48000,96000}){
    Sherbert::Delay d(500,0.6f,static_cast<float>(rate));
    voicebank::HotkeyEvents keys;
    keys.Event(5,true);
    if(!keys.EchoHeld())return 1;
    if(std::abs(d.ProcessSample(1.f)-0.4f)>1e-6f)return 2;
    for(int i=1;i<rate/2;++i)if(d.ProcessSample(0.f)!=0.f)return 3;
    if(std::abs(d.ProcessSample(0.f)-0.6f)>1e-6f)return 4;
    keys.Event(5,false);
    if(keys.EchoHeld())return 5;
    d.reset();
    for(int i=0;i<=rate/2;++i)if(d.ProcessSample(0.f)!=0.f)return 6;
  }
  // Production tuning: 250ms, 40% total wet, 45% feedback.
  for(int rate:{44100,48000,96000}){
    Sherbert::Delay d(250,0.4f,static_cast<float>(rate),0.45f);
    const int delay=rate/4;
    if(std::abs(d.ProcessSample(1.f)-0.6f)>1e-6f)return 7;
    for(int repeat=0;repeat<6;++repeat){
      for(int i=1;i<delay;++i)if(std::abs(d.ProcessSample(0.f))>1e-8f)return 8;
      const float expected=0.22f*std::pow(0.45f,static_cast<float>(repeat));
      const float actual=d.ProcessSample(0.f);
      if(std::abs(actual-expected)>1e-6f)return 9;
      std::cout<<"Feedback impulse "<<rate<<"Hz repeat="<<repeat+1<<" amplitude="<<actual<<"\n";
    }
    d.reset();
    for(int i=0;i<delay*3;++i)if(d.ProcessSample(0.f)!=0.f)return 10;
    for(int i=0;i<delay*12;++i){const auto y=d.ProcessSample(1.f);if(!std::isfinite(y)||y>1.000001f||y<0.f)return 11;}
  }
  std::cout<<"Original delay compatibility, six decaying repeats, reset and bounded gain passed\n";
}
