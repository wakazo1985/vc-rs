#include "echo/NativeEffects.hpp"
#include <fstream>
#include <iostream>
#include <cmath>
#include <vector>
#include <string>
using V=std::vector<float>;
constexpr int R=48000,N=R*5;
constexpr double PI=3.141592653589793;
void save(std::string name,const V& y){std::ofstream f(name+".f32",std::ios::binary);f.write(reinterpret_cast<const char*>(y.data()),y.size()*sizeof(float));if(!f)throw std::runtime_error("write");}
int main(){
  V x(N),y(N);
  voicebank::HoldReverb e;e.prepare(R);
  for(int i=0;i<N;++i)y[i]=e.process(i==R?.5f:0.f,i<3*R);
  save("echo",y);
  for(int i=0;i<N;++i)y[i]=e.process(i==R?.5f:0.f,false);
  save("echo_off",y);
  for(int mode=0;mode<3;++mode){
    const double f=mode==0?137:mode==1?180:220;
    for(int i=0;i<N;++i){
      double v=0;
      for(int h=1;h<=20;++h){double hz=f*h,d=(hz-730)/100,e=(hz-1090)/150;
        v+=(.05+1/(1+d*d)+1/(1+e*e))/h*std::sin(2*PI*hz*i/R);}
      x[i]=v*.3;
    }
    save("dry_"+std::to_string(mode),x);
    for(int k=0;k<5;++k){
      signalsmith::stretch::SignalsmithStretch<float> s{0};
      if(k==3)s.configure(1,int(R*.060f),int(R*.015f),true);
      else s.presetDefault(1,R,true);
      s.setTransposeSemitones(k==4?0:-8);
      s.setFormantSemitones(k==2?-4:0,k==1||k==2);
      s.setFormantBase(0);
      for(int p=0;p<N;p+=512){int c=std::min(512,N-p);const float* in[]={x.data()+p};float* out[]={y.data()+p};s.process(in,c,out,c);}
      save("male_"+std::to_string(mode)+"_"+std::to_string(k),y);
    }
    voicebank::NativeVoice v;v.prepare(R);
    for(int p=0;p<N;p+=512)v.process(3,x.data()+p,y.data()+p,std::min(512,N-p),-8,0,1,1);
    save("male_production_"+std::to_string(mode),y);
  }
  for(int amp=0;amp<3;++amp){
    const float a[]={.05f,.15f,.5f};
    for(int i=0;i<N;++i)x[i]=a[amp]*std::sin(2*PI*180*i/R);
    voicebank::NativeVoice v;v.prepare(R);
    for(int p=0;p<N;p+=512)v.process(4,x.data()+p,y.data()+p,std::min(512,N-p),0,0,1,1);
    save("robot_"+std::to_string(amp),y);
  }
}