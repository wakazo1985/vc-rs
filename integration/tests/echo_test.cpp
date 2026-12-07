#include "echo/NativeEffects.hpp"
#include <cmath>
#include <iostream>
int main(){
  for(int rate:{44100,48000,96000}){
    voicebank::HoldEcho e;e.prepare(float(rate));
    if(e.process(.25f,false)!=.25f)return 1;
    const int D=int(std::lround(rate*.300)),fade=int(std::lround(rate*.010));
    for(int i=0;i<rate;++i)if(e.process(0,true)!=0)return 2;
    // Exact dry impulse, then only equally spaced -6.02 dB repeats.
    for(int i=0;i<=D*6;++i){
      const float y=e.process(i==0?.5f:0.f,true);
      const float expected=i==0?.5f:i%D==0?.15f*std::pow(.5f,i/D-1):0.f;
      if(!std::isfinite(y)||std::abs(y-expected)>1e-6f)return 3;
      if(i%D==0)std::cout<<"ECHO_IMPULSE rate="<<rate<<" sample="<<i<<" amplitude="<<y<<'\n';
    }
    // Release while speech continues: dry remains at unity, no tail
    // after the existing 10 ms ramp, and no stale echo on re-press.
    for(int i=0;i<fade;++i)e.process(.25f,false);
    if(e.active()||e.process(.25f,false)!=.25f)return 4;
    for(int i=0;i<D*2;++i)if(e.process(0,true)!=0)return 5;
    e.process(.5f,true);e.reset();
    for(int i=0;i<D*2;++i)if(e.process(0,true)!=0)return 6;
    // Very short taps never let the delayed sample leak into the next hold.
    e.reset();e.process(.5f,true);e.process(0,false);
    for(int i=0;i<D*2;++i)if(e.process(0,true)!=0)return 7;
  }
  std::cout<<"ECHO_FIXED_INTERVAL_DECAY_PASS\n";
}
