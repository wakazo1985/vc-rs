#include "echo/NativeEffects.hpp"
#include <iostream>
#include <vector>
#include <cmath>
int main(){
  for(int rate:{44100,48000,96000}){
    voicebank::NativeVoice v;v.prepare(float(rate));
    std::vector<float> x(rate*2),y(x.size());
    for(size_t i=0;i<x.size();++i)x[i]=.15f*std::sin(2*voicebank::kPi*220.f*float(i)/rate);
    for(size_t p=0;p<x.size();p+=256)v.process(3,x.data()+p,y.data()+p,int(std::min<size_t>(256,x.size()-p)),-8,0,1,1);
    double power=0;int crossing=0;
    for(int i=rate;i<2*rate;++i){if(!std::isfinite(y[i])||std::abs(y[i])>1.f)return 1;power+=y[i]*y[i];if(y[i-1]<=0&&y[i]>0)++crossing;}
    if(power/rate<1e-6||crossing<120||crossing>160)return 2;
    std::cout<<"MALE "<<rate<<" Hz output frequency "<<crossing<<" latency frames "<<v.maleLatency()<<'\n';
    for(size_t p=0;p<x.size();p+=256)v.process(4,x.data()+p,y.data()+p,int(std::min<size_t>(256,x.size()-p)),0,0,1,1);
    double diff=0;power=0;for(int i=rate;i<2*rate;++i){if(!std::isfinite(y[i])||std::abs(y[i])>1.f)return 3;power+=y[i]*y[i];diff+=std::abs(y[i]-x[i]);}
    if(power/rate<1e-8||diff/rate<.005)return 4;
    v.select(0);std::fill(x.begin(),x.end(),0.f);v.process(4,x.data(),y.data(),rate,0,0,1,1);
    for(int i=0;i<rate;++i)if(y[i]!=0)return 5;
    // The old implementation explicitly emitted zeros during every F10
    // priming period. Exercise every block, not only steady-state seconds.
    for(size_t i=0;i<x.size();++i)x[i]=.15f*std::sin(2*voicebank::kPi*180.f*float(i)/rate)+.04f*std::sin(2*voicebank::kPi*360.f*float(i)/rate);
    for(int block:{64,128,256,512,1024}){
      for(int prior:{0,4}){
        v.select(prior);
        bool sawOriginal=false,sawNative=false;
        int remaining=rate/2;
        for(int pos=0;pos<remaining;pos+=block){
          const int n=std::min(block,remaining-pos);
          v.process(3,x.data()+pos,y.data()+pos,n,-8,-4,1,1);
          float peak=0;
          for(int i=0;i<n;++i){
            const float z=y[pos+i];
            if(!std::isfinite(z)||std::abs(z)>1.f)return 9;
            peak=std::max(peak,std::abs(z));
            if(!v.ready()&&z!=x[pos+i])return 10;
          }
          if(peak<1e-5f)return 11;
          sawOriginal|=!v.ready();sawNative|=v.ready();
        }
        if(!sawOriginal||!sawNative)return 12;
      }
    }
    std::cout<<"F10 transition: "<<rate<<" Hz five host sizes, original and robot prior, no silent blocks\n";
    voicebank::HoldReverb r;r.prepare(float(rate));int nonzero=0;
    for(int i=0;i<rate;++i){auto z=r.process(i==0?.5f:0.f,true);if(!std::isfinite(z)||std::abs(z)>1)return 6;if(i>0&&std::abs(z)>1e-6)++nonzero;}
    if(nonzero<rate/100)return 7;
    for(int i=0;i<rate/50;++i)r.process(0,false);
    if(r.process(.25f,false)!=.25f)return 8;
    std::cout<<"ROBOT and REVERB "<<rate<<" impulse active samples "<<nonzero<<'\n';
  }
}
