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
    voicebank::HoldEcho r;r.prepare(float(rate));int nonzero=0;
    for(int i=0;i<rate;++i){auto z=r.process(i==0?.5f:0.f,true);if(!std::isfinite(z)||std::abs(z)>1)return 6;if(i>0&&std::abs(z)>1e-6)++nonzero;}
    if(nonzero==0||nonzero>=rate/2)return 7;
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
    // Separate periodic vowels from broadband unvoiced consonants on
    // the actual production DSP. A fixed carrier alone fails the latter.
    for(int kind:{0,1}){
      v.select(0);uint32_t seed=123;float low=0;
      for(int i=0;i<rate*2;++i){
        seed=1664525u*seed+1013904223u;
        const float noise=float(seed>>8)/8388608.f-1;
        low+=.2f*(noise-low);
        x[i]=kind?.2f*(noise-low):.15f*std::sin(2*3.141592653589793*180*i/rate);
      }
      for(int p=0;p<rate*2;p+=512)v.process(4,x.data()+p,y.data()+p,std::min(512,rate*2-p),0,0,1,1);
      double energy=0,lagError=0;
      for(int i=rate;i<rate*2;++i){
        if(!std::isfinite(y[i]))return 36;
        energy+=double(y[i])*y[i];
        const double delta=y[i]-y[i-rate/100];lagError+=delta*delta;
      }
      const double rms=std::sqrt(energy/rate),periodError=std::sqrt(lagError/energy);
      std::cout<<"ROBOT_UV rate="<<rate<<" unvoiced="<<kind<<" rms="<<rms<<" lag10ms="<<periodError<<'\n';
      if(rms<.015||rms>.2||(kind?periodError<.65:periodError>.15))return 37;
    }
    // A short voiced burst must not create an extended artificial syllable.
    v.select(0);
    for(int i=0;i<rate;++i)x[i]=i<rate/100?.15f*std::sin(2*3.141592653589793*180*i/rate):0.f;
    v.process(4,x.data(),y.data(),rate,0,0,1,1);
    double tail=0;for(int i=rate/20;i<rate;++i)tail+=double(y[i])*y[i];
    std::cout<<"ROBOT_BURST_TAIL rate="<<rate<<" energy_per_sample="<<tail/(rate-rate/20)<<'\n';
    // Actual production robot response: 7 equal-level sine inputs.
    // Regression against the former 20–22 dB spectral imbalance.
    double lowest=1e9,highest=0;
    for(int hz:{180,500,1000,2000,4000,6000,8000}){
      v.select(0);
      for(int i=0;i<rate*2;++i)x[i]=.15f*std::sin(2*3.141592653589793*hz*double(i)/rate);
      for(int p=0;p<rate*2;p+=512)v.process(4,x.data()+p,y.data()+p,std::min(512,rate*2-p),0,0,1,1);
      double sum=0;
      for(int i=rate;i<rate*2;++i){
        if(!std::isfinite(y[i])||std::abs(y[i])>=1.f)return 26;
        sum+=double(y[i])*y[i];
      }
      const double rms=std::sqrt(sum/rate);
      lowest=std::min(lowest,rms);highest=std::max(highest,rms);
      if(rms<.045||rms>.16)return 27;
      std::cout<<"ROBOT_RESPONSE rate="<<rate<<" hz="<<hz<<" rms="<<rms<<'\n';
    }
    const double spread=20*std::log10(highest/lowest);
    std::cout<<"ROBOT_SPREAD rate="<<rate<<" db="<<spread<<'\n';
    if(spread>7.0)return 28;
    // At 48 kHz, a tenfold input amplitude change must not create
    // nonlinear shape changes below the overload knee. This reproduces the
    // previously isolated tanh stage; envelopes are otherwise unchanged.
    if(rate==48000){
      std::vector<float> quiet(x.size()),loud(x.size());
      for(int pass=0;pass<2;++pass){
        v.select(0);
        for(int i=0;i<rate*2;++i)x[i]=(pass?.5f:.05f)*std::sin(2*3.141592653589793*180*i/rate);
        auto& out=pass?loud:quiet;
        for(int p=0;p<rate*2;p+=512)v.process(4,x.data()+p,out.data()+p,std::min(512,rate*2-p),0,0,1,1);
      }
      double error=0,power=0;float peak=0;
      for(int i=rate;i<rate*2;++i){
        const double d=loud[i]-10*quiet[i];error+=d*d;power+=double(loud[i])*loud[i];
        peak=std::max(peak,std::abs(loud[i]));
      }
      const double ratio=std::sqrt(error/power);
      std::cout<<"ROBOT_LINEARITY residual="<<ratio<<" peak="<<peak<<'\n';
      if(power<1e-6||peak>.85f||ratio>1e-3)return 32;
    }
    if(rate==48000){
      // Verify the actual robot DSP responds to both UI-backed parameters.
      // Unlike a mere waveform-difference test, check the oscillator period.
      std::vector<float> base(x.size()),higher(x.size()),shifted(x.size());
      for(int i=0;i<rate*2;++i)x[i]=.15f*std::sin(2*3.141592653589793*180*i/rate);
      const auto render=[&](float pitch,float formant,std::vector<float>& out){
        v.select(0);
        for(int p=0;p<rate*2;p+=512)v.process(4,x.data()+p,out.data()+p,std::min(512,rate*2-p),pitch,formant,1,1);
      };
      render(0,0,base);render(12,0,higher);render(0,6,shifted);
      const auto lagError=[&](const std::vector<float>& out,int lag){
        double err=0,energy=0;for(int i=rate+lag;i<rate*2;++i){
          double d=out[i]-out[i-lag];err+=d*d;energy+=double(out[i])*out[i];
        }return std::sqrt(err/energy);
      };
      const double base5=lagError(base,240),higher5=lagError(higher,240);
      double shape=0,energy=0,dryError=0;
      for(int i=rate;i<rate*2;++i){
        shape+=double(shifted[i]-base[i])*(shifted[i]-base[i]);
        energy+=double(base[i])*base[i];
        dryError+=double(base[i]-x[i])*(base[i]-x[i]);
      }
      std::cout<<"ROBOT_CONTROLS base_5ms="<<base5<<" plus12_5ms="<<higher5<<" formant_delta="<<std::sqrt(shape/energy)<<" dry_delta="<<std::sqrt(dryError/energy)<<'\n';
      if(energy<1e-6||base5<.3||higher5>.2||shape/energy<.01||dryError/energy<.3)return 33;
      v.select(0);v.process(4,x.data(),y.data(),512,0,0,0,1);
      if(v.ready())return 34;
      for(int i=0;i<512;++i)if(y[i]!=x[i])return 35;
    }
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
