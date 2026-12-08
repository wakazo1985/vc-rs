#include "echo/NativeEffects.hpp"
#include <iostream>
#include <vector>
#include <cmath>
int main(){
  {
    voicebank::RobotTalkBox r;r.prepare(192000.f);
    if(r.latency()!=2*int(.01633f*192000.f))return 42;
    for(int i=0;i<192000;++i){const float x=.1f*std::sin(2*voicebank::kPi*173*i/192000.f);const float y=r.tick(x,0,0,1,1);if(!std::isfinite(y)||std::abs(y)>1)return 43;}
  }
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
    voicebank::HoldEcho r;r.prepare(float(rate));int nonzero=0;
    for(int i=0;i<rate;++i){auto z=r.process(i==0?.5f:0.f,true);if(!std::isfinite(z)||std::abs(z)>1)return 6;if(i>0&&std::abs(z)>1e-6)++nonzero;}
    if(nonzero==0||nonzero>=rate)return 7;
    for(int i=0;i<rate/50;++i)r.process(0,false);
    if(r.process(.25f,false)!=.25f)return 8;
    std::cout<<"ROBOT and ECHO "<<rate<<" impulse active samples "<<nonzero<<'\n';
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
    // Test specifically the missing consonant path. A reproducible
    // aperiodic, high-frequency signal represents an unvoiced segment;
    // the previous fixed oscillator cannot retain its actual waveform.
    v.select(0);
    uint32_t noiseSeed=123456789;float previousNoise=0;
    for(int i=0;i<rate*2;++i){
      noiseSeed=noiseSeed*1664525u+1013904223u;
      const float z=float(noiseSeed>>8)/8388608.f-1.f;
      x[i]=.08f*(z-previousNoise);previousNoise=z;
    }
    for(int p=0;p<rate*2;p+=256)v.process(4,x.data()+p,y.data()+p,std::min(256,rate*2-p),0,0,1,1);
    double xy=0,xx=0,yy=0,periodError=0;
    for(int i=rate;i<2*rate;++i){
      const double a=x[i-v.robotLatency()],b=y[i];
      if(!std::isfinite(b))return 38;
      xx+=a*a;yy+=b*b;xy+=a*b;
      const double d=b-y[i-rate/100];periodError+=d*d;
    }
    const double consonantCorr=xy/std::sqrt(xx*yy);
    std::cout<<"ROBOT_UNVOICED rate="<<rate<<" delayed_input_correlation="<<consonantCorr<<" periodic_error="<<std::sqrt(periodError/yy)<<'\n';
    if(!std::isfinite(consonantCorr)||consonantCorr<.8||std::sqrt(periodError/yy)<.8||yy/xx<.25)return 39;
    // Robot-only controls must change actual DSP, not merely UI values.
    // Hold the other two controls constant for each comparison.
    {
      voicebank::RobotTalkBox r;r.prepare(float(rate));
      uint32_t seed=4321;float prev=0;
      std::vector<float> src(rate),base(rate),less(rate),metallic(rate),unclear(rate);
      for(int i=0;i<rate;++i){
        seed=seed*1664525u+1013904223u;const float z=float(seed>>8)/8388608.f-1;
        src[i]=i<rate/2?.18f*std::sin(2*voicebank::kPi*173*i/rate)+.04f*std::sin(2*voicebank::kPi*346*i/rate):.08f*(z-prev);prev=z;
      }
      auto renderControl=[&](auto& out,float strength,float metal,float clarity){
        r.reset();for(int i=0;i<rate;++i)out[i]=r.tick(src[i],0,0,1,1,strength,metal,clarity);
      };
      renderControl(base,1,0,1);renderControl(less,0,0,1);
      renderControl(metallic,1,1,1);renderControl(unclear,1,0,0);
      double strengthDiff=0,metalDiff=0,clarityDiff=0,dryError=0;
      for(int i=rate/5;i<rate;++i){
        for(float y:{base[i],less[i],metallic[i],unclear[i]})if(!std::isfinite(y)||std::abs(y)>=1)return 40;
        dryError=std::max(dryError,double(std::abs(less[i]-src[i-r.latency()])));
        if(i<rate/2){strengthDiff+=std::pow(base[i]-less[i],2);metalDiff+=std::pow(base[i]-metallic[i],2);}
        if(i>rate*3/4)clarityDiff+=std::pow(base[i]-unclear[i],2);
      }
      if(dryError>1e-6||strengthDiff/rate<1e-6||metalDiff/rate<1e-6||clarityDiff/rate<1e-6)return 41;
      std::cout<<"ROBOT_CONTROLS rate="<<rate<<" dry_error="<<dryError<<" strength_mse="<<strengthDiff/rate<<" metal_mse="<<metalDiff/rate<<" clarity_mse="<<clarityDiff/rate<<'\n';
    }
    // The former fixed-band tests do not apply to an LPC resynthesizer.
    // Verify different vowels remain distinct, output is finite and audible,
    // carrier pitch controls the resynthesis and Formant changes its envelope.
    std::vector<float> vowelA(x.size()),vowelI(x.size()),higher(x.size()),shifted(x.size());
    const auto vowel=[&](float f1,float f2,float f0){
      for(int i=0;i<rate*2;++i){
        double value=0;
        for(int k=1;k<=40;++k){
          const double f=k*f0;if(f>=rate*.45)break;
          const double a=(f-f1)/100,b=(f-f2)/150;
          value+=(.05+1/(1+a*a)+1/(1+b*b))*std::sin(2*3.141592653589793*f*i/rate)/std::sqrt(double(k));
        }x[i]=float(.16*value);
      }
    };
    const auto render=[&](std::vector<float>& out,float p,float f){
      v.select(0);for(int i=0;i<rate*2;i+=256)v.process(4,x.data()+i,out.data()+i,std::min(256,rate*2-i),p,f,1,1);
    };
    vowel(730,1090,173);render(vowelA,0,0);render(higher,12,0);render(shifted,0,6);
    vowel(270,2290,213);render(vowelI,0,0);
    auto energy=[&](const auto& a){double e=0;for(int i=rate;i<2*rate;++i){if(!std::isfinite(a[i])||std::abs(a[i])>=1)return -1.;e+=double(a[i])*a[i];}return e/rate;};
    auto diffEnergy=[&](const auto& a,const auto& b){double e=0;for(int i=rate;i<2*rate;++i){double d=a[i]-b[i];e+=d*d;}return e/rate;};
    const double ea=energy(vowelA),ei=energy(vowelI),ep=energy(higher),ef=energy(shifted);
    if(std::min({ea,ei,ep,ef})<1e-5||diffEnergy(vowelA,vowelI)<1e-5||diffEnergy(vowelA,higher)<1e-5||diffEnergy(vowelA,shifted)<1e-5)return 36;
    std::cout<<"ROBOT_LPC rate="<<rate<<" vowel_a_rms="<<std::sqrt(ea)<<" vowel_i_rms="<<std::sqrt(ei)<<" pitch_diff="<<diffEnergy(vowelA,higher)<<" formant_diff="<<diffEnergy(vowelA,shifted)<<'\n';
    v.select(0);v.process(4,x.data(),y.data(),512,0,0,0,1);
    for(int i=0;i<512;++i)if(y[i]!=x[i])return 35;
    // Switch from active wet to zero and verify exact settled bypass, not just status.
    for(int p=0;p<rate;p+=256)v.process(4,x.data()+p,y.data()+p,std::min(256,rate-p),0,0,1,1);
    for(int p=0;p<rate;p+=256)v.process(4,x.data()+p,y.data()+p,std::min(256,rate-p),0,0,0,1);
    if(v.ready())return 44;
    for(int i=rate/2;i<rate;++i)if(y[i]!=x[i])return 45;
    // Reproduce the harmonic vowel case from the audit with production F10.
    // The control input's natural cycle fluctuations are not treated as bugs.
    for(int f0:{100,137,180,220})for(int vowel:{0,1,2}){
      const float formants[3][3]={{730,1090,2440},{300,870,2240},{270,2290,3010}};
      double norm=0;
      for(int i=0;i<rate*2;++i){
        double z=0;for(int h=1;h<=40;++h){
          double f=f0*h;if(f>=rate/2)break;
          double weight=.02;for(int k=0;k<3;++k){double d=(f-formants[vowel][k])/(80+40*k);weight+=1/(1+d*d);}
          z+=weight/h*std::sin(2*3.141592653589793*f*i/rate);
        }x[i]=z;norm=std::max(norm,std::abs(z));
      }
      for(auto& sample:x)sample*=.35/norm;
      v.select(0);
      for(int p=0;p<rate*2;p+=512)v.process(3,x.data()+p,y.data()+p,std::min(512,rate*2-p),-8,0,1,1);
      double lo=1e9,hi=0;int window=rate/20;
      for(int p=rate;p+window<=rate*2;p+=window){
        double sum=0;for(int i=p;i<p+window;++i){if(!std::isfinite(y[i]))return 29;sum+=double(y[i])*y[i];}
        double rms=std::sqrt(sum/window);lo=std::min(lo,rms);hi=std::max(hi,rms);
      }
      if(lo<1e-5)return 30;
      const double ripple=20*std::log10(hi/lo);
      std::cout<<"MALE_VOWEL rate="<<rate<<" f0="<<f0<<" vowel="<<vowel<<" ripple_db="<<ripple<<'\n';
      if(ripple>1.0)return 31;
    }
    // Echo must decay to exact bypass and must not inject a random signal.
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
    std::cout<<"ECHO_STRESS "<<rate<<" peak "<<peak<<" silence=0\n";
  }
}
