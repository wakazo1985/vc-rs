#include "VoiceKeys.hpp"
#include "OfficialMdaDelay.hpp"
#include <cmath>
#include <vector>
#include <iostream>
using namespace rvc;
int main(){
    VoiceKeys keys; VoiceKeyTracker t;
    auto none=[](uint16_t){return false;};
    if(!keys.valid() || t.update(keys,0,none).voice!=-1) return 1;
    for(unsigned i=0;i<5;++i){
        if(keys.bindings[i].key!=0x76+i) return 2;
        auto down=[&](uint16_t k){return k==keys.bindings[i].key;};
        if(t.update(keys,0,down).voice!=int(i) || t.update(keys,0,down).voice!=-1) return 3;
        t.update(keys,0,none);
    }
    if(!t.update(keys,0,[](uint16_t k){return k==0x7b;}).echo || t.update(keys,0,none).echo) return 4;
    keys.bindings[0]={0x41,0}; t.update(keys,0,none);
    if(t.update(keys,0,[](uint16_t k){return k==0x41;}).voice!=0) return 5;
    keys.bindings[1]=keys.bindings[0]; if(keys.valid()) return 6;
    OfficialMdaDelay delay; delay.reset(48000);
    std::vector<float> l(10000),r(10000);
    l[0]=1; float* audio[]={l.data(),r.data()};
    delay.process(audio,2,10000,true);
    // SDK default normalized parameters: L 0.5, R 0.27, mix 0.33, output 0.5.
    if(std::abs(l[0]-(1.f-.33f*.33f))>1e-5f || std::abs(l[8191]-.27555f)>1e-5f) return 7;
    for(float x:l) if(!std::isfinite(x)) return 8;
    l[0]=.3f; delay.process(audio,2,1,false); if(l[0]!=.3f) return 9;
    std::fill(l.begin(),l.end(),0); std::fill(r.begin(),r.end(),0);
    delay.process(audio,2,10000,true);
    for(float x:l) if(x!=0) return 10;
    for(float x:r) if(x!=0) return 11;
    std::cout<<"Windows key-state logic and official SDK delay defaults passed\n";
}
