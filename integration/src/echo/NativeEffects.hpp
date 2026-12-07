#pragma once
// Native voice effects: Signalsmith Stretch (MIT, see bundled licenses);
// fixed-carrier channel vocoder; Schroeder/Moorer-style damped reverb.
#include <algorithm>
#include <array>
#include <cmath>
#include <vector>
#include <cstddef>
#include <cstdint>
#include "signalsmith-stretch.h"
namespace voicebank {
constexpr float kPi=3.14159265358979323846f;
inline float clean(float x) noexcept {return std::isfinite(x)?std::clamp(x,-1.f,1.f):0.f;}
// Avoid hard clipping on effects output; leave normal amplitudes and dry
// bypass unchanged. Smooth overload knee, strictly below full scale.
inline float protect(float x) noexcept {
  if(!std::isfinite(x))return 0;
  constexpr float knee=.85f, margin=.149f;
  const float a=std::abs(x);
  return a<=knee?x:std::copysign(knee+margin*std::tanh((a-knee)/margin),x);
}
inline float zeroTiny(float x) noexcept {return std::abs(x)<1e-20f?0.f:x;}
// Short de-click correction, no delayed copy of the outgoing voice.
class SourceTransition {
  float last=0,anchor=0;
  int left=0,length=1,slot=-1;uint64_t generation=0;bool seen=false;
public:
  void prepare(float sr) noexcept {length=std::max(1,int(sr*.005f));last=anchor=0;left=0;slot=-1;generation=0;seen=false;}
  void reset() noexcept {last=anchor=0;left=0;slot=-1;generation=0;seen=false;}
  float process(float x,int source,uint64_t gen) noexcept {
    x=clean(x);
    if(!seen){seen=true;slot=source;generation=gen;last=x;return x;}
    if(source!=slot||gen!=generation){slot=source;generation=gen;anchor=last;left=length;}
    // Convex interpolation: both terms are bounded; no additive overshoot,
    // no replay of historical speech. The anchor fades to the new live signal.
    if(left>0){const float w=float(left--)/float(length);last=clean(w*anchor+(1-w)*x);}
    else last=x;
    return last;
  }
};
class NativeVoice {
  struct Band {
    float b0=0,b2=0,a1=0,a2=0,z1=0,z2=0;
    void setup(float f,float q,float rate){
      const float w=2*kPi*f/rate, a=std::sin(w)/(2*q), norm=1/(1+a);
      b0=a*norm;b2=-b0;a1=-2*std::cos(w)*norm;a2=(1-a)*norm;reset();
    }
    float tick(float x) noexcept {const float y=b0*x+z1;z1=zeroTiny(z2-a1*y);z2=zeroTiny(b2*x-a2*y);return y;}
    void reset() noexcept {z1=z2=0;}
  };
  signalsmith::stretch::SignalsmithStretch<float> stretch{0};
  std::array<Band,18> analysis{},carrier{};
  std::array<float,18> env{};
  std::array<float,2048> wave{};
  std::vector<float> dry;
  size_t dryPos=0;
  float rate=48000,phase=0,attack=0,release=0,fade=0;
  int slot=0,latency=0,priming=0;
  bool nativeOutput=false;
  float pitch=1000,formant=1000,smoothedMix=1,smoothedGain=1,smooth=0;
  bool firstSettings=true;
public:
  void prepare(float sr){
    rate=std::max(8000.f,sr);
    // Official quality preset; keep split computation for live audio.
    stretch.presetDefault(1,rate,true);
    latency=stretch.inputLatency()+stretch.outputLatency();
    dry.assign(size_t(std::max(1,latency)),0.f);
    stretch.setFormantBase(0);
    for(size_t i=0;i<analysis.size();++i){
      const float high=std::min(rate*.40f,8000.f);
      const float f=150.f*std::pow(high/150.f,float(i)/float(analysis.size()-1));
      analysis[i].setup(f,3.f,rate);carrier[i].setup(f,3.f,rate);
    }
    // Band-limited 100 Hz multisine with Schroeder phase offsets.
    // A shallower spectrum preserves consonant bands without random noise.
    const int harmonics=std::min(80,int(rate*.42f/100.f));
    double energy=0;
    for(size_t i=0;i<wave.size();++i){
      float y=0;for(int k=1;k<=harmonics;++k)y+=std::cos(2*kPi*k*float(i)/float(wave.size())-kPi*k*(k-1)/harmonics)/std::sqrt(float(k));
      wave[i]=y*.50f;energy+=double(wave[i])*wave[i];
    }
    const float normalization=.40f/std::sqrt(energy/wave.size());
    for(auto& sample:wave)sample*=normalization;
    attack=1-std::exp(-1/(rate*.006f));release=1-std::exp(-1/(rate*.035f));smooth=1-std::exp(-1/(rate*.010f));
    select(0);
  }
  int maleLatency() const noexcept{return latency;}
  bool ready() const noexcept{return nativeOutput;}
  void select(int next) {
    if(next==slot)return;
    slot=next;fade=0;nativeOutput=false;firstSettings=true;
    if(next==3){
      stretch.reset();std::fill(dry.begin(),dry.end(),0.f);dryPos=0;priming=latency;
      pitch=formant=1000;
    }
    if(next==4){for(auto& b:analysis)b.reset();for(auto& b:carrier)b.reset();env.fill(0);phase=0;priming=0;}
  }
  void process(int next,const float* input,float* output,int n,float semitones,float formantShift,float mix,float gain){
    select(next);
    mix=std::clamp(mix,0.f,1.f);
    if(firstSettings){smoothedMix=mix;smoothedGain=gain;firstSettings=false;}
    const auto updateLevels=[&](){smoothedMix+=(mix-smoothedMix)*smooth;smoothedGain+=(gain-smoothedGain)*smooth;};
    if(next==3){
      if(pitch!=semitones){stretch.setTransposeSemitones(semitones);pitch=semitones;}
      if(formant!=formantShift){stretch.setFormantSemitones(formantShift,false);formant=formantShift;}
      // Prime the stretcher using real input, but keep this entire host
      // block on the original voice until enough history exists.
      const bool warming=priming>0;
      nativeOutput=!warming;
      for(int p=0;p<n;){
        const int count=std::min(512,n-p);
        const float* in[]={input+p};float* out[]={output+p};
        stretch.process(in,count,out,count);
        for(int i=p;i<p+count;++i){
          updateLevels();
          const float delayed=dry[dryPos];dry[dryPos]=clean(input[i]);dryPos=(dryPos+1)%dry.size();
          if(priming>0)--priming;
          if(warming){output[i]=input[i];continue;}
          const float processed=smoothedMix*output[i]*smoothedGain+(1-smoothedMix)*delayed;
          // Both wet and dry refer to the same delayed input; never blend live speech with delayed speech.
          output[i]=protect(processed);
        }
        p+=count;
      }
      return;
    }
    nativeOutput=true;
    for(int i=0;i<n;++i){
      updateLevels();
      const float x=clean(input[i]);
      const auto p=static_cast<size_t>(phase);
      const float carrierSample=wave[p]+(phase-float(p))*(wave[(p+1)%wave.size()]-wave[p]);
      phase+=100.f*float(wave.size())/rate;if(phase>=float(wave.size()))phase-=float(wave.size());
      float y=0;
      for(size_t k=0;k<env.size();++k){
        const float v=std::abs(analysis[k].tick(x));
        env[k]+=(v-env[k])*(v>env[k]?attack:release);
        if(env[k]<1e-9f)env[k]=0;
        y+=env[k]*carrier[k].tick(carrierSample);
      }
      // A deterministic carrier is shaped by speech envelopes, never mixed
      // with artificial noise or the untreated original at 100% wet.
      fade=std::min(1.f,fade+1/(rate*.008f));
      const float processed=(1-smoothedMix)*x+smoothedMix*smoothedGain*std::tanh(y*3.5f);
      output[i]=protect((1-fade)*x+fade*processed);
    }
  }
};
class HoldReverb {
  struct Line {
    std::vector<float> data;size_t pos=0;float low=0;
    void prepare(int n){data.assign(size_t(std::max(1,n)),0.f);pos=0;low=0;}
    void clear(){std::fill(data.begin(),data.end(),0.f);pos=0;low=0;}
    float comb(float x) noexcept {const float y=data[pos];low=zeroTiny(.35f*y+.65f*low);data[pos]=zeroTiny(x+.76f*low);if(++pos==data.size())pos=0;return y;}
    float allpass(float x) noexcept {const float y=data[pos]-.5f*x;data[pos]=zeroTiny(x+.5f*y);if(++pos==data.size())pos=0;return y;}
  };
  std::array<Line,8> combs;std::array<Line,4> diffusers;
  float rate=48000,wet=0;
  bool wasHeld=false;
public:
  void prepare(float sr){
    rate=std::max(8000.f,sr);
    const int comb[]={1116,1188,1277,1356,1422,1491,1557,1617};
    const int ap[]={556,441,341,225};
    for(size_t i=0;i<combs.size();++i)combs[i].prepare(int(comb[i]*rate/44100));
    for(size_t i=0;i<diffusers.size();++i)diffusers[i].prepare(int(ap[i]*rate/44100));
    wet=0;wasHeld=false;
  }
  void reset() noexcept {for(auto& c:combs)c.clear();for(auto& a:diffusers)a.clear();wet=0;wasHeld=false;}
  bool active() const noexcept {return wet>0;}
  float process(float input,bool held) noexcept {
    if(held&&!wasHeld&&wet==0){for(auto& c:combs)c.clear();for(auto& a:diffusers)a.clear();}
    wasHeld=held;
    if(!held&&wet==0)return input;
    const float increment=1/(rate*.010f);
    wet=std::clamp(wet+(held?increment:-increment),0.f,1.f);
    float y=0;
    for(auto& c:combs)y+=c.comb(held?clean(input)*.30f:0.f);
    y*=.25f;for(auto& a:diffusers)y=a.allpass(y);
    return wet==0?input:protect(input*(1-.22f*wet)+y*.95f*wet);
  }
};
}
