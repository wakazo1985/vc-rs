#include "echo/NativeEffects.hpp"
#include <cmath>
#include <iostream>
int main(){
 for(int rate:{44100,48000,96000}){
  for(int ms:{60,120,240}){
   voicebank::HoldEcho e;e.prepare(rate);e.setParameters(ms,.55f,.5f);
   int d=int(std::lround(rate*ms*.001)),fade=int(std::lround(rate*.01));
   if(e.process(.25f,false)!=.25f)return 1;
   for(int i=0;i<rate;++i)if(e.process(0,true)!=0)return 2;
   double first=0,second=0,third=0;
   for(int i=0;i<d*5;++i){
    float y=e.process(i==0?.5f:0.f,true);
    if(!std::isfinite(y)||std::abs(y)>=1)return 3;
    if(i==0&&y!=.5f)return 4;
    if(i>0&&i<d&&y!=0)return 5;
    if(i==d)first=std::abs(y);
    if(i>=2*d&&i<3*d)second=std::max(second,double(std::abs(y)));
    if(i>=3*d&&i<4*d)third=std::max(third,double(std::abs(y)));
   }
   if(std::abs(first-.275)>1e-5||second<.005||second>=first||third>=second)return 6;
   for(int i=0;i<fade;++i)e.process(.25f,false);
   if(e.active()||e.process(.25f,false)!=.25f)return 7;
   for(int i=0;i<d*3;++i)if(e.process(0,true)!=0)return 8;
   std::cout<<"ECHO_WET rate="<<rate<<" ms="<<ms<<" first="<<first<<" second="<<second<<" third="<<third<<'\n';
  }
  // Explicit source reset followed by another hold must never replay the prior voice.
  {
    voicebank::HoldEcho reset;reset.prepare(rate);reset.setParameters(120,.55f,.5f);
    for(int i=0;i<rate/2;++i)reset.process(.25f,true);
    reset.reset();reset.reset();
    for(int i=0;i<rate;++i)if(reset.process(0,true)!=0)return 11;
    reset.prepare(rate*2);reset.setParameters(120,.55f,.5f);
    for(int i=0;i<rate;++i)if(reset.process(0,true)!=0)return 12;
  }
  voicebank::HoldEcho e;e.prepare(rate);e.setParameters(120,0,.5f);
  for(int i=0;i<rate;++i){float x=.2f*std::sin(2*voicebank::kPi*213*i/rate);if(e.process(x,true)!=x)return 9;}
  e.reset();e.setParameters(120,1,0);
  for(int i=0;i<rate;++i)e.process(0,true);
  int d=int(std::lround(rate*.12));for(int i=0;i<=d*2;++i){float y=e.process(i==0?.25f:0.f,true);if(y!=(i==0||i==d?.25f:0.f))return 10;}
 }
 std::cout<<"ECHO_ADJUSTABLE_WET_AND_HOLD_PASS\n";
}
