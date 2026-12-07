#include "echo/NativeEffects.hpp"
#include <algorithm>
#include <cmath>
#include <iostream>
#include <vector>
#include <iomanip>
#include <string>
#include <numeric>
struct Metrics {double rms,min,max,db,peak,frequency;};
Metrics measure(const std::vector<float>& y,int rate){
  int start=rate,end=int(y.size()),window=rate/20;
  double sum=0,lo=1e9,hi=0,peak=0;int crossings=0,n=0;
  for(int p=start;p+window<=end;p+=window){
    double e=0;for(int i=p;i<p+window;++i){
      if(!std::isfinite(y[i]))throw std::runtime_error("nonfinite");
      e+=double(y[i])*y[i];peak=std::max(peak,std::abs(double(y[i])));
      if(y[i-1]<=0 && y[i]>0)++crossings;
    }
    sum+=e;n+=window;double rms=std::sqrt(e/window);lo=std::min(lo,rms);hi=std::max(hi,rms);
  }
  return {std::sqrt(sum/n),lo,hi,20*std::log10(std::max(hi,1e-20)/std::max(lo,1e-20)),peak,double(crossings)*rate/n};
}
void print(std::string mode,int rate,int freq,int block,const std::vector<float>& y){
  auto m=measure(y,rate);
  std::cout<<mode<<" rate="<<rate<<" input_hz="<<freq<<" host_block="<<block<<" rms="<<m.rms<<" rms_min="<<m.min<<" rms_max="<<m.max<<" ripple_db="<<m.db<<" peak="<<m.peak<<" zero_cross_hz="<<m.frequency<<'\n';
}
int main(){
  std::cout<<std::setprecision(9);
  for(int rate:{44100,48000,96000}){
    int n=rate*5;
    std::vector<float> x(n),y(n);
    for(int freq:{110,137,180,220,330}){
      for(int i=0;i<n;++i)x[i]=.15f*std::sin(2*voicebank::kPi*freq*double(i)/rate);
      for(int block:{128,512}){
        voicebank::NativeVoice v;v.prepare(rate);
        for(int p=0;p<n;p+=block)v.process(3,x.data()+p,y.data()+p,std::min(block,n-p),-8,-4,1,1);
        print("MALE_PRODUCTION",rate,freq,block,y);
      }
      // Isolate library parameters: current configuration, official default,
      // fixed known fundamental, no independent formant shifting, pitch only.
      for(int mode=0;mode<5;++mode){
        signalsmith::stretch::SignalsmithStretch<float> s{0};
        if(mode==1||mode==4)s.presetDefault(1,float(rate),true);
        else s.configure(1,int(rate*.060f),int(rate*.015f),true);
        s.setTransposeSemitones(-8);
        if(mode!=3&&mode!=4)s.setFormantSemitones(-4,true);
        s.setFormantBase(mode==2?float(freq)/rate:0);
        for(int p=0;p<n;p+=512){int c=std::min(512,n-p);const float* in[]={x.data()+p};float* out[]={y.data()+p};s.process(in,c,out,c);}
        print("MALE_LIBRARY_"+std::to_string(mode),rate,freq,512,y);
      }
    }
    // Sustained vowels: harmonic-rich periodic input with fixed vocal-tract resonances.
    // Report input RMS ripple too, so normal cycles cannot be called a defect.
    for(int f0:{100,137,180,220})for(int vowel:{0,1,2}){
      const float formants[3][3]={{730,1090,2440},{300,870,2240},{270,2290,3010}};
      double norm=0;
      for(int i=0;i<n;++i){
        double v=0;for(int h=1;h<=40;++h){
          double f=f0*h;if(f>=rate/2)break;
          double weight=.02;for(int k=0;k<3;++k){double d=(f-formants[vowel][k])/(80+40*k);weight+=1/(1+d*d);}
          v+=weight/h*std::sin(2*3.141592653589793*f*i/rate);
        }x[i]=v;norm=std::max(norm,std::abs(v));
      }
      for(auto& v:x)v*=.35/norm;
      print("VOWEL_DRY_"+std::to_string(vowel),rate,f0,512,x);
      for(int mode=0;mode<6;++mode){
        signalsmith::stretch::SignalsmithStretch<float> s{0};
        if(mode==1||mode==4)s.presetDefault(1,float(rate),true);
        else s.configure(1,int(rate*.060f),int(rate*.015f),true);
        s.setTransposeSemitones(-8);
        if(mode!=3&&mode!=4)s.setFormantSemitones(mode==5?0:-4,true);
        s.setFormantBase(mode==2?float(f0)/rate:0);
        for(int p=0;p<n;p+=512){int c=std::min(512,n-p);const float* in[]={x.data()+p};float* out[]={y.data()+p};s.process(in,c,out,c);}
        print("VOWEL_"+std::to_string(vowel)+"_MODE_"+std::to_string(mode),rate,f0,512,y);
      }
    }
    for(int freq:{180,500,1000,2000,4000,6000,8000}){
      for(int i=0;i<n;++i)x[i]=.15f*std::sin(2*voicebank::kPi*freq*double(i)/rate);
      voicebank::NativeVoice v;v.prepare(rate);
      for(int p=0;p<n;p+=512)v.process(4,x.data()+p,y.data()+p,std::min(512,n-p),0,0,1,1);
      print("ROBOT_PRODUCTION",rate,freq,512,y);
    }
  }
}
