#include "echo/NativeEffects.hpp"
#include <cmath>
#include <iostream>
#include <array>
int main(){
  for(int rate:{44100,48000,96000}){
    voicebank::HoldEcho e;e.prepare(float(rate));
    const int D=int(std::lround(rate*.055)),fade=int(std::lround(rate*.010));
    if(e.process(.25f,false)!=.25f)return 1;
    for(int i=0;i<rate;++i)if(e.process(0,true)!=0)return 2;
    std::array<double,6> peaks{};
    for(int i=0;i<rate;++i){
      const float y=e.process(i==0?.5f:0.f,true);
      if(!std::isfinite(y))return 3;
      if(i==0&&y!=.5f)return 4;
      if(i>0&&i<D&&y!=0)return 5;
      if(i>=D){const int k=i/D-1;if(k<6)peaks[k]=std::max(peaks[k],double(std::abs(y)));}
      if(i>rate*.30&&std::abs(y)>.0001f)return 6;
    }
    if(peaks[0]<.01||peaks[0]>.10)return 7;
    for(int k=1;k<6;++k)if(peaks[k]>peaks[k-1]*.35)return 8;
    for(int i=0;i<fade;++i)e.process(.25f,false);
    if(e.active()||e.process(.25f,false)!=.25f)return 9;
    for(int i=0;i<D*3;++i)if(e.process(0,true)!=0)return 10;
    // Filter response is measured on the actual effect's wet component.
    auto wetRms=[&](int hz){
      e.reset();double sum=0;
      for(int i=0;i<rate*2;++i){
        float x=.1f*std::sin(2*3.141592653589793*hz*double(i)/rate);
        float y=e.process(x,true)-x;
        if(i>=rate)sum+=double(y)*y;
      }
      return std::sqrt(sum/rate);
    };
    const double low=wetRms(50),mid=wetRms(1000),high=wetRms(10000);
    if(mid<.005||low>=mid*.65||high>=mid*.65)return 11;
    e.reset();e.process(.5f,true);e.process(0,false);
    for(int i=0;i<D*3;++i)if(e.process(0,true)!=0)return 12;
    std::cout<<"ECHO_FILTERED rate="<<rate<<" delay_ms="<<1000.*D/rate<<" peaks=";
    for(double p:peaks)std::cout<<p<<",";
    std::cout<<" wet_rms_50_1000_10000="<<low<<","<<mid<<","<<high<<'\n';
  }
  std::cout<<"ECHO_SHORT_FILTER_DECAY_PASS\n";
}
