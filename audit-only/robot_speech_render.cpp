// Compile the exact shipped DSP against a full spoken-speech fixture.
#include "../integration/src/echo/NativeEffects.hpp"
#include <fstream>
#include <vector>
#include <iostream>
#include <string>
#include <cstdint>
int main(int argc,char** argv){
 if(argc!=3)return 1;
 std::ifstream in(argv[1],std::ios::binary);
 std::vector<float> speech;int16_t s;
 while(in.read(reinterpret_cast<char*>(&s),sizeof(s)))speech.push_back(s/32768.f);
 if(speech.size()<48000)return 2;
 const int rate=48000;
 voicebank::NativeVoice v;v.prepare(rate);voicebank::HoldEcho e;e.prepare(rate);
 e.setParameters(120,.55f,.5f);
 std::vector<float> robot(speech.size()),echo(speech.size());
 for(size_t i=0;i<speech.size();i+=512)v.process(4,speech.data()+i,robot.data()+i,int(std::min<size_t>(512,speech.size()-i)),0,0,1,1);
 for(size_t i=0;i<speech.size();++i)echo[i]=e.process(speech[i],true);
 const auto save=[&](const char* name,const auto& a){
   std::ofstream out(std::string(argv[2])+"/"+name,std::ios::binary);
   out.write(reinterpret_cast<const char*>(a.data()),a.size()*sizeof(float));return bool(out);
 };
 if(!save("original.f32",speech)||!save("robot.f32",robot)||!save("echo.f32",echo))return 3;
 std::ofstream info(std::string(argv[2])+"/latency.txt");info<<v.robotLatency();if(!info)return 4;
 std::cout<<"PRODUCTION_SPEECH_RENDER samples="<<speech.size()<<" latency="<<v.robotLatency()<<'\n';
}
