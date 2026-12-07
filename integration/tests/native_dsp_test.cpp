#include "echo/NativeEffects.hpp"
#include <iostream>
#include <vector>
#include <cmath>
int main(){
  for(int rate:{44100,48000,96000}){
    voicebank::SourceTransition transition;transition.prepare(float(rate));
    if(transition.process(.25f,3,0)!=.25f)return 18;
    if(std::abs(transition.process(-.25f,0,0)-.25f)>1e-6f)return 19;
    for(int i=0;i<rate/100;++i)transition.process(-.25f,0,0);
    if(transition.process(-.25f,0,0)!=-.25f)return 20;
    // Reproduce the former additive overshoot, alternate signs and change generations.
    transition.prepare(float(rate));
    transition.process(.9f,3,1);transition.process(-.9f,0,2);
    for(int i=0;i<rate/100;++i){
      const float z=transition.process(i%2?.9f:-.9f,0,2);
      if(!std::isfinite(z)||std::abs(z)>.900001f)return 22;
    }
    if(transition.process(NAN,0,2)!=0)return 23;
    // Disconnect/reconnect input bus: no old anchor is allowed on restart.
    transition.prepare(float(rate));
    transition.process(.75f,3,1);
    transition.reset();
    if(transition.process(0.f,-1,2)!=0.f)return 24;
    if(transition.process(0.f,-1,2)!=0.f)return 25;
    std::cout<<"TRANSITION_BOUND_PASS "<<rate<<'\n';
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
    // Full-scale stress, true silence and the absence of hard clipping.
    // This is a numerical regression, not a subjective listening test.
    for(int slot:{3,4}){
      v.select(0);
      double maximum=0,noise=0,steadyMin=1e9,steadyMax=0,windowPower=0;int windowSamples=0;
      for(int i=0;i<rate*2;++i){
        x[i]=i<rate?.65f*std::sin(2*voicebank::kPi*180.f*i/rate)+.30f*std::sin(2*voicebank::kPi*360.f*i/rate):0.f;
      }
      for(int p=0;p<rate*2;p+=256){
        int n=std::min(256,rate*2-p);
        v.process(slot,x.data()+p,y.data()+p,n,-8,-4,1,3.9810717f);
        for(int i=p;i<p+n;++i){
          if(!std::isfinite(y[i])||std::abs(y[i])>=1.f)return 13;
          maximum=std::max(maximum,double(std::abs(y[i])));
          if(i>rate*1.8)noise=std::max(noise,double(std::abs(y[i])));
        }
        // 50ms RMS windows remove carrier-phase and block-size bias.
        for(int i=p;i<p+n;++i)if(i>=rate/2&&i<rate){
          windowPower+=double(y[i])*y[i];++windowSamples;
          if(windowSamples>=rate/20){
            const double rms=std::sqrt(windowPower/windowSamples);
            steadyMin=std::min(steadyMin,rms);steadyMax=std::max(steadyMax,rms);
            windowPower=0;windowSamples=0;
          }
        }
      }
      std::cout<<"DSP_STRESS "<<rate<<" slot "<<slot<<" peak "<<maximum<<" silence_peak "<<noise<<" block_rms_min "<<steadyMin<<" max "<<steadyMax<<'\n';
      if(maximum<.01||noise>1e-4||steadyMin<1e-5||steadyMax/steadyMin>2.0)return 14;
      v.select(0);
      std::fill(x.begin(),x.end(),0.f);
      v.process(slot,x.data(),y.data(),rate, -8,-4,1,1);
      for(int i=0;i<rate;++i)if(std::abs(y[i])>1e-7)return 15;
    }
    // Reverb must decay to exact bypass and must not inject a random signal.
    r.prepare(float(rate));double peak=0;
    for(int i=0;i<rate*2;++i){
      const float in=.95f*std::sin(2*voicebank::kPi*180.f*i/rate);
      const float z=r.process(in,true);
      if(!std::isfinite(z)||std::abs(z)>=1)return 16;
      peak=std::max(peak,double(std::abs(z)));
    }
    r.reset();
    for(int i=0;i<rate;++i)if(r.process(0,true)!=0)return 21;
    for(int i=0;i<rate/20;++i)r.process(0,false);
    for(int i=0;i<rate;++i)if(r.process(0,true)!=0)return 17;
    std::cout<<"REVERB_STRESS "<<rate<<" peak "<<peak<<" silence=0\n";
  }
}
