#include "echo/NativeEffects.hpp"
#include <cmath>
#include <iostream>
int main(){
  for(int rate:{44100,48000,96000}){
    voicebank::HoldReverb r;r.prepare(float(rate));
    if(r.process(.25f,false)!=.25f)return 1;
    double tail=0;
    for(int i=0;i<rate;++i){float y=r.process(i==0?.5f:0.f,true);if(!std::isfinite(y)||std::abs(y)>=1)return 2;if(i>rate/50)tail+=y*y;}
    if(tail<1e-10)return 3;
    r.reset();
    for(int i=0;i<rate/2;++i)if(r.process(0,true)!=0)return 4;
    for(int i=0;i<rate/50;++i)r.process(0,false);
    if(r.active()||r.process(.25f,false)!=.25f)return 5;
  }
  std::cout<<"Current HoldReverb impulse, reset, release and bypass passed\n";
}
