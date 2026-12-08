#pragma once
// Native voice effects: Signalsmith Stretch (MIT, see bundled licenses);
// LPC TalkBox with unvoiced input preservation; independent held echo.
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
// MIT license: mda-TalkBox-LICENSE.txt (included with the source and distribution).
// mda TalkBox (Paul Kellett / mda, MIT port by Shane Dunne).
// Upstream: pluginguru/mda-effects @ 66d0536c142af567bb2fe4f547aa61379faaca00
// mda-vst/src/mdaTalkBox.cpp. The LPC/Durbin code is vendored below.
// Adapter: sample-wise mono processing, bounded state, carrier, formant
// analysis resampling and level alignment. No previous 18-band vocoder.
class RobotTalkBox {
  std::array<float,3200> car0{},car1{},window{},buf0{},buf1{},warped{};
  int N=1,O=1,pos=0,K=0;
  float emphasis=0,FX=0,formantRatio=1;
  float cachedPitch=1000.f,cachedFormant=1000.f,wanted=100.f;
  float unvoiced0=0,unvoiced1=0,unvoicedOut=0;
  float strength=1,metal=0,clarity=1,metalPhase=0,controlCoef=0;
  bool firstControls=true;
  // Score the original analysis frame BEFORE applying formant warping.
  // Periodicity rather than a high-frequency level threshold distinguishes
  // a voiced harmonic tone from aperiodic consonants. Reference: UIUC
  // ECE401 LPC vocoder exercise, autocorrelation criterion 0.25.
  // The upper transition threshold is an adapter design choice.
  float unvoicedWeight(const float* samples,int n)const noexcept{
    const float fs=rate*.5f;
    const int stride=std::max(1,int(fs/6000.f));
    const int firstLag=std::max(1,int(fs/400.f));
    const int lastLag=std::min(n/2,int(fs/70.f));
    float best=0.f;
    for(int lag=firstLag;lag<=lastLag;lag+=stride){
      double xy=0,xx=0,yy=0;
      for(int i=0;i<n-lag;i+=stride){const double a=samples[i],b=samples[i+lag];xy+=a*b;xx+=a*a;yy+=b*b;}
      if(xx>1e-12&&yy>1e-12)best=std::max(best,float(xy/std::sqrt(xx*yy)));
    }
    const float t=std::clamp((best-.25f)/.35f,0.f,1.f);
    return 1.f-t*t*(3.f-2.f*t);
  }
  float d0=0,d1=0,d2=0,d3=0,d4=0,u0=0,u1=0,u2=0,u3=0,u4=0;
  float rate=48000,phase=0,frequency=100,levelCoef=0,wetPower=0,dryPower=0;
  std::vector<float> dry;
  size_t dryPos=0;
  int warm=0;
  bool first=true;
void lpc(float* buf, float* car, int n, int o)
{
    float z[50]{}, r[50]{}, k[50]{}, G=0, x;
    int i, j, nn = n;

    // Optional formant shift: resample the analysis window before calculating
    // autocorrelation. The excitation pitch is independently controlled.
    // At zero semitones this is the unmodified upstream analysis.
    const float* analysis = buf;
    if (formantRatio != 1.f) {
        const float centre = .5f * (n - 1);
        for (int i=0;i<n;++i) {
            const float p=centre+(i-centre)*formantRatio;
            const int a=int(std::floor(p));
            const float f=p-a;
            const float l=a>=0&&a<n?buf[a]:0.f;
            const float r=a+1>=0&&a+1<n?buf[a+1]:0.f;
            warped[i]=(1-f)*l+f*r;
        }
        analysis=warped.data();
    }
    for (j = 0; j <= o; j++, nn--)  //buf[] is already emphasized and windowed
    {
        z[j] = r[j] = 0.0f;
        for (i = 0; i < nn; i++) r[j] += analysis[i] * analysis[i + j]; //autocorrelation
    }
    r[0] *= 1.001f;  //stability fix

    float min = 0.00001f;
    if (r[0] < min) { for (i = 0; i < n; i++) buf[i] = 0.0f; return; }

    lpc_durbin(r, o, k, &G);  //calc reflection coeffs

    for (i = 1; i <= o; i++)
    {
        if (k[i] > 0.995f) k[i] = 0.995f; else if (k[i] < -0.995f) k[i] = -.995f;
    }

    for (i = 0; i < n; i++)
    {
        x = G * car[i];
        for (j = o; j > 0; j--)  //lattice filter
        {
            x -= k[j] * z[j - 1];
            z[j] = z[j - 1] + k[j] * x;
        }
        buf[i] = z[0] = x;  //output buf[] will be windowed elsewhere
    }
}


void lpc_durbin(float* r, int p, float* k, float* g)
{
    int i, j;
    float a[50], at[50], e = r[0];

    for (i = 0; i <= p; i++) a[i] = at[i] = 0.0f; //probably don't need to clear at[] or k[]

    for (i = 1; i <= p; i++)
    {
        k[i] = -r[i];

        for (j = 1; j < i; j++)
        {
            at[j] = a[j];
            k[i] -= a[j] * r[i - j];
        }
        if (std::fabs(e) < 1.0e-20f) { e = 0.0f;  break; }
        k[i] /= e;

        a[i] = k[i];
        for (j = 1; j < i; j++) a[j] = at[j] + k[i] * at[i - j];

        e *= 1.0f - k[i] * k[i];
    }

    if (e < 1.0e-20f) e = 0.0f;
    *g = std::sqrt(e);
}

public:
  void prepare(float sr){
    rate=std::max(8000.f,sr);
    N=std::clamp(int(.01633f*rate),2,int(window.size()));
    O=std::clamp(int(.0005f*rate),1,std::min(49,N-1));
    for(int i=0;i<N;++i)window[i]=.5f-.5f*std::cos(2*kPi*i/N);
    dry.assign(size_t(2*N),0.f);
    levelCoef=1-std::exp(-1/(rate*.060f));
    controlCoef=1-std::exp(-1/(rate*.010f));
    reset();
  }
  int latency()const noexcept{return 2*N;}
  bool ready()const noexcept{return warm<=0;}
  void reset()noexcept{
    buf0.fill(0);buf1.fill(0);car0.fill(0);car1.fill(0);
    d0=d1=d2=d3=d4=u0=u1=u2=u3=u4=0;pos=K=0;emphasis=FX=0;
    phase=0;frequency=100;dryPos=0;wetPower=dryPower=0;
    cachedPitch=cachedFormant=1000.f;wanted=100.f;formantRatio=1.f;
    unvoiced0=unvoiced1=unvoicedOut=0;
    strength=clarity=1;metal=metalPhase=0;firstControls=true;
    std::fill(dry.begin(),dry.end(),0.f);warm=2*N;first=true;
  }
  // Polynomial band-limited saw oscillator, continuous phase, no random noise.
  // The carrier is a new signal; speech is resynthesized by LPC.
  float tick(float voice,float semitones,float formant,float mix,float gain,
             float strengthTarget=1,float metalTarget=0,float clarityTarget=1)noexcept{
    strengthTarget=std::clamp(strengthTarget,0.f,1.f);
    metalTarget=std::clamp(metalTarget,0.f,1.f);
    clarityTarget=std::clamp(clarityTarget,0.f,1.f);
    if(firstControls){strength=strengthTarget;metal=metalTarget;clarity=clarityTarget;firstControls=false;}
    else{
      strength+=(strengthTarget-strength)*controlCoef;
      metal+=(metalTarget-metal)*controlCoef;
      clarity+=(clarityTarget-clarity)*controlCoef;
    }
    if(semitones!=cachedPitch){
      cachedPitch=semitones;
      wanted=100.f*std::exp2(std::clamp(semitones,-24.f,24.f)/12.f);
    }
    if(formant!=cachedFormant){
      cachedFormant=formant;
      formantRatio=std::exp2(std::clamp(formant,-12.f,12.f)/12.f);
    }
    if(first){frequency=wanted;first=false;}else frequency+=(wanted-frequency)*levelCoef;
    const float dt=frequency/rate,t=phase;
    float saw=2*t-1;
    if(t<dt){const float a=t/dt;saw-=a+a-a*a-1;}
    else if(t>1-dt){const float a=(t-1)/dt;saw-=a*a+a+a+1;}
    phase+=dt;if(phase>=1)phase-=1;
    float x=.8f*saw;
    const float h0=.3f,h1=.77f;
    float p=d0+h0*x;d0=d1;d1=zeroTiny(x-h0*p);
    float q=d2+h1*d4;d2=d3;d3=zeroTiny(d4-h1*q);d4=x;x=p+q;
    // Original mda processReplacing: half-rate 50% overlap and LPC lattice.
    if(K++){
      K=0;
      int p0=pos,p1=(pos+N/2)%N;
      car0[p0]=car1[p1]=x;
      x=voice-emphasis;emphasis=voice;
      float w=window[p0];FX=buf0[p0]*w*(1-clarity*unvoiced0);buf0[p0]=x*w;
      unvoicedOut=clarity*(w*unvoiced0+(1-w)*unvoiced1);
      if(++p0>=N){unvoiced0=unvoicedWeight(buf0.data(),N);lpc(buf0.data(),car0.data(),N,O);p0=0;}
      w=1-w;FX+=buf1[p1]*w*(1-clarity*unvoiced1);buf1[p1]=x*w;
      if(++p1>=N){unvoiced1=unvoicedWeight(buf1.data(),N);lpc(buf1.data(),car1.data(),N,O);}
      pos=p0;
    }
    p=u0+h0*FX;u0=u1;u1=zeroTiny(FX-h0*p);
    q=u2+h1*u4;u2=u3;u3=zeroTiny(u4-h1*q);u4=FX;
    const float wet=.5f*(p+q); // upstream full-wet parameter taper
    const float delayed=dry[dryPos];dry[dryPos]=voice;if(++dryPos==dry.size())dryPos=0;
    // Do not increase the voiced gain because the unvoiced portion was
    // deliberately removed from the periodic excitation. Compare like energy.
    const float voicedDry=delayed*(1-unvoicedOut);
    wetPower=zeroTiny(wetPower+levelCoef*(wet*wet-wetPower));
    dryPower=zeroTiny(dryPower+levelCoef*(voicedDry*voicedDry-dryPower));
    if(warm>0){--warm;return voice;}
    // Match average speech energy, but never amplify by more than 12 dB.
    // Unlike a hard gate, this preserves onset/consonants without new hiss.
    const float normal=std::clamp(std::sqrt((dryPower+1e-10f)/(wetPower+1e-10f)),.25f,4.f);
    // The actual delayed consonant is retained, not recreated by the
    // fixed oscillator. Complementary overlap weights preserve timing;
    // no synthetic noise or second independently delayed dry signal.
    // Ring modulation adds sum/difference sidebands to voiced LPC output.
    // Keep consonants outside the ring modulation path; no noise source.
    // 137 Hz is an initial design choice, not a vendor preset.
    const float ring=metal==0.f?0.f:std::sin(2*kPi*metalPhase);
    metalPhase+=137.f/rate;if(metalPhase>=1)metalPhase-=1;
    const float voiced=wet*normal*((1-metal)+metal*ring);
    const float processed=voiced+unvoicedOut*delayed;
    const float robotSignal=(1-strength)*delayed+strength*processed;
    return mix==0?voice:protect((1-mix)*delayed+mix*gain*robotSignal);
  }
};

class NativeVoice {
  signalsmith::stretch::SignalsmithStretch<float> stretch{0};
  RobotTalkBox robot;
  std::vector<float> dry;
  size_t dryPos=0;
  float rate=48000,smooth=0;
  int slot=0,latency=0,priming=0;
  bool nativeOutput=false,firstSettings=true;
  float pitch=1000,formant=1000,smoothedMix=1,smoothedGain=1;
public:
  void prepare(float sr){
    rate=std::max(8000.f,sr);
    stretch.presetDefault(1,rate,true);
    latency=stretch.inputLatency()+stretch.outputLatency();
    dry.assign(size_t(std::max(1,latency)),0.f);
    stretch.setFormantBase(0);
    robot.prepare(rate);
    smooth=1-std::exp(-1/(rate*.010f));
    slot=-1;select(0);
  }
  int maleLatency()const noexcept{return latency;}
  int robotLatency()const noexcept{return robot.latency();}
  bool ready()const noexcept{return nativeOutput;}
  void select(int next){
    if(next==slot)return;
    slot=next;nativeOutput=false;firstSettings=true;
    if(next==3){stretch.reset();std::fill(dry.begin(),dry.end(),0.f);dryPos=0;priming=latency;pitch=formant=1000;}
    if(next==4)robot.reset();
  }
  void process(int next,const float* input,float* output,int n,float semitones,float formantShift,float mix,float gain,
               float robotStrength=1,float robotMetal=0,float robotClarity=1){
    select(next);mix=std::clamp(mix,0.f,1.f);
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
          const float delayed=dry[dryPos];dry[dryPos]=clean(input[i]);if(++dryPos==dry.size())dryPos=0;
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
    const bool warming=!robot.ready();
    for(int i=0;i<n;++i){
      updateLevels();
      if(mix==0.f&&smoothedMix<=1e-4f)smoothedMix=0.f;
      const float y=robot.tick(clean(input[i]),semitones,formantShift,smoothedMix,smoothedGain,robotStrength,robotMetal,robotClarity);
      output[i]=warming||smoothedMix==0.f?input[i]:y;
    }
    nativeOutput=!warming&&smoothedMix>1e-4f;
  }
};
// Independent vocal echo, adjustable time/level/feedback; no reverb.
// Reference: Roland COSM Vocal Echo, Audacity Echo (feedback recurrence).
class HoldEcho {
  std::vector<float> history;
  size_t write=0,delay=1;
  float rate=48000,wet=.55f,feedback=.5f,wetTarget=.55f,fbTarget=.5f,timeMs=120.f;
  float damp=0,hp=0,lpCoef=0,hpCoef=0,smooth=0;
  int ramp=0,rampLength=1;
  bool wasHeld=false,historyClean=true;
  void clearHistory()noexcept{if(!historyClean)std::fill(history.begin(),history.end(),0.f);historyClean=true;write=0;damp=hp=0;}
public:
  void prepare(float sr){
    rate=std::max(8000.f,sr);history.assign(size_t(std::ceil(rate*.500))+2,0.f);historyClean=true;
    rampLength=std::max(1,int(std::lround(rate*.010f)));
    lpCoef=1-std::exp(-2*kPi*4500.f/rate);hpCoef=1-std::exp(-2*kPi*120.f/rate);
    smooth=1-std::exp(-1/(rate*.010f));reset();
  }
  // Time is latched for each hold to avoid pitch jumps during a live echo.
  void setParameters(float ms,float level,float fb)noexcept{
    timeMs=std::clamp(ms,30.f,500.f);wetTarget=std::clamp(level,0.f,1.f);fbTarget=std::clamp(fb,0.f,.85f);
  }
  void reset()noexcept{clearHistory();ramp=0;wasHeld=false;wet=wetTarget;feedback=fbTarget;}
  bool active()const noexcept{return ramp>0;}
  float process(float input,bool held)noexcept{
    if(history.empty())return input;
    if(held&&!wasHeld){
      clearHistory();delay=std::clamp(size_t(std::lround(rate*timeMs*.001)),size_t(1),history.size()-1);
      wet=wetTarget;feedback=fbTarget;
    }
    wasHeld=held;
    if(!held&&ramp==0)return input;
    ramp=std::clamp(ramp+(held?1:-1),0,rampLength);
    wet+=(wetTarget-wet)*smooth;feedback+=(fbTarget-feedback)*smooth;
    const size_t read=write>=delay?write-delay:write+history.size()-delay;
    const float repeat=history[read];
    hp=zeroTiny(hp+hpCoef*(repeat-hp));
    damp=zeroTiny(damp+lpCoef*(repeat-hp-damp));
    history[write]=held?zeroTiny(clean(input)+feedback*damp):0.f;
    historyClean=false;
    if(++write==history.size())write=0;
    const float added=wet*float(ramp)/rampLength*repeat;
    return added==0.f?input:protect(input+added);
  }
};
}
