#include <cstddef>
#include "echo/Delay.h"
#include "HotkeyState.hpp"
#include <cmath>
#include <iostream>
int main(){
  for(int rate:{48000,96000}){
    Sherbert::Delay d(500,0.6f,static_cast<float>(rate));
    voicebank::HotkeyState keys;
    if(!keys.Update(32,0).echo)return 1;
    if(std::abs(d.ProcessSample(1.f)-0.4f)>1e-6f)return 2;
    for(int i=1;i<rate/2;++i)if(d.ProcessSample(0.f)!=0.f)return 3;
    if(std::abs(d.ProcessSample(0.f)-0.6f)>1e-6f)return 4;
    if(keys.Update(0,0).echo)return 5;
    d.reset();
    for(int i=0;i<=rate/2;++i)if(d.ProcessSample(0.f)!=0.f)return 6;
  }
  std::cout<<"Original echo impulse and reset passed\n";
}
