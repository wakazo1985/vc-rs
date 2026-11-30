#include "VoiceKeys.hpp"
#include "HoldEcho.hpp"
#include <cmath>
#include <vector>
#include <iostream>
using namespace rvc;
int main() {
    VoiceKeys c; VoiceKeyTracker tracker;
    auto none=[](uint16_t){return false;};
    if(!c.valid()||tracker.update(c,0,none).voice!=-1) return 1;
    for(int i=0;i<5;++i) {
        if(c.bindings[i].key!=0x76+i) return 2;
        auto down=[&](uint16_t k){return k==c.bindings[i].key;};
        if(tracker.update(c,0,down).voice!=i || tracker.update(c,0,down).voice!=-1) return 3;
        tracker.update(c,0,none);
    }
    auto f12=[](uint16_t k){return k==0x7b;};
    if(!tracker.update(c,0,f12).echo || tracker.update(c,0,none).echo) return 4;
    c.bindings[0]={0x41,0};
    tracker.update(c,0,none);
    if(tracker.update(c,0,[](uint16_t k){return k==0x41;}).voice!=0) return 5;
    c.bindings[1]=c.bindings[0]; if(c.valid()) return 6;
    HoldEcho e; e.reset(1000);
    std::vector<float> l(181),r(181); l[0]=1;
    float* out[]={l.data(),r.data()};
    e.process(out,2,181,true);
    if(std::abs(l[0]-.78f)>1e-6 || std::abs(l[180]-.143f)>1e-6 || r[180]!=0) return 7;
    l[0]=.3f; e.process(out,2,1,false); if(l[0]!=.3f) return 8;
    std::fill(l.begin(),l.end(),0); e.process(out,2,181,true);
    for(float x:l) if(x!=0) return 9;
    std::cout<<"F7-F12, repeat, remap, duplicate, hold, stereo and release passed\n";
}
