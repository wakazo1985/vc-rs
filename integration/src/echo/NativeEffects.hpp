#pragma once
// Native voice effects: Signalsmith Stretch (MIT, see bundled licenses);
// fixed-carrier channel vocoder; single feedback delay for held echo.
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
  // U/V Blend: preserve actual high-frequency consonants rather than
  // synthesizing hiss or forcing all speech to the periodic carrier.
  int highBandStart=18;
  float uvBlend=0,uvSmooth=0,uvHpCoef=0,uvLow1=0,uvLow2=0;
  static constexpr size_t waveSize=2048;
  std::array<std::array<float,waveSize>,49> waves{};
  std::array<float,49> carrierHz{};
  int carrierIndex=24,previousCarrierIndex=24;
  float carrierBlend=1,carrierFrequency=100,bandShift=0,bandStep=1;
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
    highBandStart=0;
    for(size_t i=0;i<analysis.size();++i){
      const float high=std::min(rate*.40f,8000.f);
      const float f=150.f*std::pow(high/150.f,float(i)/float(analysis.size()-1));
      analysis[i].setup(f,3.f,rate);carrier[i].setup(f,3.f,rate);
      if(f<2500.f)highBandStart=int(i)+1;
    }
    // A prebuilt, band-limited oscillator table for every legacy Pitch value.
    // No allocation, table synthesis or alias-prone frequency changes on the
    // realtime thread. At Pitch 0 retain the previously verified carrier.
    const float high=std::min(rate*.40f,8000.f);
    bandStep=std::log2(high/150.f)/float(analysis.size()-1);
    for(int t=0;t<49;++t){
      auto& wave=waves[t];wave.fill(0);
      const float hz=100.f*std::exp2(float(t-24)/12.f);carrierHz[t]=hz;
      const int harmonics=std::max(1,int(std::min(8000.f,rate*.42f)/hz));
      // Recurrence uses double precision, with trig evaluated per harmonic.
      for(int k=1;k<=harmonics;++k){
        const double angle=-3.141592653589793*k*(k-1)/harmonics;
        const double step=2*3.141592653589793*k/waveSize;
        const double cs=std::cos(step),sn=std::sin(step),amp=.5/std::sqrt(double(k));
        double re=std::cos(angle),im=std::sin(angle);
        for(size_t i=0;i<waveSize;++i){
          wave[i]+=float(amp*re);
          const double next=re*cs-im*sn;im=im*cs+re*sn;re=next;
        }
      }
      double energy=0;for(float sample:wave)energy+=double(sample)*sample;
      const float norm=.40f/std::sqrt(energy/waveSize);
      for(auto& sample:wave)sample*=norm;
    }
    carrierIndex=previousCarrierIndex=24;carrierBlend=1;carrierFrequency=100;bandShift=0;
    attack=1-std::exp(-1/(rate*.003f));release=1-std::exp(-1/(rate*.022f));smooth=1-std::exp(-1/(rate*.010f));
    uvSmooth=1-std::exp(-1/(rate*.004f));uvHpCoef=1-std::exp(-2*kPi*2000.f/rate);
    uvBlend=uvLow1=uvLow2=0;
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
    if(next==4){for(auto& b:analysis)b.reset();for(auto& b:carrier)b.reset();env.fill(0);uvBlend=uvLow1=uvLow2=0;phase=0;priming=0;carrierIndex=previousCarrierIndex=24;carrierBlend=1;carrierFrequency=100;bandShift=0;}
  }
  void process(int next,const float* input,float* output,int n,float semitones,float formantShift,float mix,float gain){
    select(next);
    mix=std::clamp(mix,0.f,1.f);
    if(firstSettings){
      smoothedMix=mix;smoothedGain=gain;
      if(next==4){
        carrierIndex=previousCarrierIndex=std::clamp(int(std::lround(semitones))+24,0,48);
        carrierFrequency=carrierHz[carrierIndex];carrierBlend=1;
        bandShift=std::clamp(formantShift,-12.f,12.f)/(12.f*bandStep);
      }
      firstSettings=false;
    }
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
    const int targetCarrier=std::clamp(int(std::lround(semitones))+24,0,48);
    if(targetCarrier!=carrierIndex){
      previousCarrierIndex=carrierIndex;carrierIndex=targetCarrier;carrierBlend=0;
    }
    const float targetShift=std::clamp(formantShift,-12.f,12.f)/(12.f*bandStep);
    for(int i=0;i<n;++i){
      updateLevels();
      carrierFrequency+=(carrierHz[carrierIndex]-carrierFrequency)*smooth;
      carrierBlend=std::min(1.f,carrierBlend+1/(rate*.010f));
      bandShift+=(targetShift-bandShift)*smooth;
      const float x=clean(input[i]);
      const auto p=static_cast<size_t>(phase);
      const auto sampleTable=[&](int index){
        const auto& table=waves[index];
        return table[p]+(phase-float(p))*(table[(p+1)%waveSize]-table[p]);
      };
      const float carrierSample=carrierBlend>=1?sampleTable(carrierIndex):
        (1-carrierBlend)*sampleTable(previousCarrierIndex)+carrierBlend*sampleTable(carrierIndex);
      phase+=carrierFrequency*float(waveSize)/rate;if(phase>=float(waveSize))phase-=float(waveSize);
      float totalPower=0,highPower=0,largestHigh=0;
      for(size_t k=0;k<env.size();++k){
        const float v=std::abs(analysis[k].tick(x));
        env[k]+=(v-env[k])*(v>env[k]?attack:release);
        if(env[k]<1e-9f)env[k]=0;
        const float power=env[k]*env[k];totalPower+=power;
        if(int(k)>=highBandStart){highPower+=power;largestHigh=std::max(largestHigh,power);}
      }
      // Apple's EVOC U/V Blend principle: use high-pass-filtered input for
      // unvoiced speech. Broadband high-band dominance AND spread are
      // required, so a high-frequency single tone remains vocoded.
      // Thresholds are measured candidate values, not Apple's proprietary DSP.
      const float highRatio=highPower/(totalPower+1e-20f);
      const float spread=highPower/(largestHigh+1e-20f);
      const float targetUv=std::clamp((highRatio-.5f)/.3f,0.f,1.f)*
                           std::clamp((spread-2.5f)/1.5f,0.f,1.f);
      uvBlend=zeroTiny(uvBlend+(targetUv-uvBlend)*uvSmooth);
      uvLow1=zeroTiny(uvLow1+uvHpCoef*(x-uvLow1));
      float consonant=x-uvLow1;
      uvLow2=zeroTiny(uvLow2+uvHpCoef*(consonant-uvLow2));
      consonant-=uvLow2;
      // Move the voice's spectral envelope relative to the carrier filters.
      // At Formant=0 this is exactly the original per-band mapping.
      float y=0;
      for(size_t k=0;k<env.size();++k){
        const float index=float(k)-bandShift;
        const int lo=int(std::floor(index));const float frac=index-lo;
        const auto envelope=[&](int b){return b>=0&&b<int(env.size())?env[size_t(b)]:0.f;};
        y+=((1-frac)*envelope(lo)+frac*envelope(lo+1))*carrier[k].tick(carrierSample);
      }
      // The voiced path retains the fixed-pitch robotic carrier. Only the
      // detected unvoiced part uses actual high-pass consonant energy.
      // No generated noise, no reverb, no extra unfiltered dry path.
      fade=std::min(1.f,fade+1/(rate*.008f));
      const float robot=(1-uvBlend)*(y*3.5f)+uvBlend*(consonant*1.1f);
      const float processed=(1-smoothedMix)*x+smoothedMix*smoothedGain*robot;
      output[i]=smoothedMix==0.f?input[i]:protect((1-fade)*x+fade*processed);
    }
    nativeOutput=smoothedMix>1e-4f;
  }
};
// Short, filtered vocal feedback delay. No reverb or modulation.
// Filter only the repeated sound, not the direct voice.
class HoldEcho {
  std::vector<float> delay;
  size_t pos=0;
  int ramp=0,rampLength=1;
  bool wasHeld=false;
  float hpState=0,lpState=0,hpCoef=0,lpCoef=0;
  static constexpr float feedback=.22f,repeatGain=.20f;
  void clearHistory() noexcept {
    std::fill(delay.begin(),delay.end(),0.f);pos=0;hpState=lpState=0;
  }
public:
  void prepare(float sr){
    const float rate=std::max(8000.f,sr);
    delay.assign(size_t(std::max(1,int(std::lround(double(rate)*.055)))),0.f);
    rampLength=std::max(1,int(std::lround(rate*.010f)));
    hpCoef=1-std::exp(-2*kPi*150.f/rate);
    lpCoef=1-std::exp(-2*kPi*3000.f/rate);
    reset();
  }
  void reset() noexcept {clearHistory();ramp=0;wasHeld=false;}
  bool active() const noexcept {return ramp>0;}
  float process(float input,bool held) noexcept {
    if(delay.empty())return input;
    if(held&&!wasHeld)clearHistory();
    wasHeld=held;
    if(!held&&ramp==0)return input;
    ramp=std::clamp(ramp+(held?1:-1),0,rampLength);
    const float delayed=delay[pos];
    hpState=zeroTiny(hpState+hpCoef*(delayed-hpState));
    const float high=delayed-hpState;
    lpState=zeroTiny(lpState+lpCoef*(high-lpState));
    delay[pos]=held?zeroTiny(clean(input)+feedback*lpState):0.f;
    if(++pos==delay.size())pos=0;
    const float wet=repeatGain*float(ramp)/float(rampLength)*lpState;
    return wet==0.f?input:protect(input+wet);
  }
};
}
