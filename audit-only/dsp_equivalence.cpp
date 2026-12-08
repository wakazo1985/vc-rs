// Build twice against immutable baseline and candidate headers, same compiler/options.
#include DSP_HEADER
#include <cstdint>
#include <cstdio>
#include <chrono>
#include <cmath>
#include <vector>
#include <iostream>
int main(int argc,char** argv){
  if(argc!=2)return 1;
  auto* out=std::fopen(argv[1],"wb");if(!out)return 2;
  using clock=std::chrono::steady_clock;
  auto started=clock::now();
  uint64_t frames=0;
  for(int sr:{44100,48000,96000,192000}){
    voicebank::NativeVoice v;v.prepare(float(sr));voicebank::HoldEcho e;e.prepare(float(sr));
    std::vector<float> in(512),y(512);
    uint32_t state=12345;
    // Static and dynamically changing parameters; switch away and back;
    // both native effects, echo hold/release, wet/dry extremes, silence.
    for(int section=0;section<8;++section){
      int slot=section==3||section==6?3:4;
      if(section==4)v.select(0);
      int count=sr/3;
      for(int pos=0;pos<count;pos+=512){
        int n=std::min(512,count-pos);
        for(int i=0;i<n;++i){
          state=state*1664525u+1013904223u;
          float noise=float(state>>8)/8388608.f-1.f;
          float t=float(pos+i)/sr;
          in[i]=section==7?0.f:.19f*std::sin(2*voicebank::kPi*173*t)+.04f*noise;
        }
        float pitch=section==1?12.f:section==2?float(pos%4096)/512.f-4.f:0.f;
        float formant=section==2?6.f:0.f;
        float mix=section==5?0.f:1.f;
        float strength=section==1?.7f:1.f,metal=section==1?.8f:0.f,clarity=section==2?.3f:1.f;
        v.process(slot,in.data(),y.data(),n,slot==3?-8.f:pitch,formant,mix,1.f,strength,metal,clarity);
        if(pos==0&&(section==2||section==3||section==6))e.reset();
        e.setParameters(section==6?60:120,.55f,.5f);
        for(int i=0;i<n;++i){
          const bool held=section==2||section==3||(section==6&&(pos+i)%2048<1800);
          y[i]=e.process(y[i],held);
          if(!std::isfinite(y[i]))return 3;
        }
        if(std::fwrite(y.data(),sizeof(float),n,out)!=size_t(n))return 4;
        frames+=n;
      }
    }
  }
  if(std::fclose(out))return 5;
  std::cerr<<"frames="<<frames<<" elapsed_ms="<<std::chrono::duration<double,std::milli>(clock::now()-started).count()<<'\n';
}
