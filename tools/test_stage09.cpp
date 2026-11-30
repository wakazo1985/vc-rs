#include "HeldEcho.hpp"
#include <cstdlib>
#include <iostream>
#include <vector>
#include <cmath>
using namespace voicebank;
int main() {
    auto check=[](bool b){if(!b){std::cerr<<"echo check failed\n";std::exit(1);}};
    HeldEcho e;
    e.prepare(48000);
    std::vector<float> l(32768),r(32768);
    float* out[]{l.data(),r.data()};
    l[0]=0.25f;r[0]=0.5f;
    e.process(out,2,static_cast<int>(l.size()),false);
    check(l[0]==0.25f && r[0]==0.5f);
    e.process(out,2,static_cast<int>(l.size()),true);
    check(e.leftDelaySamples()==8191);
    check(l[e.leftDelaySamples()]!=0.0f);
    for(size_t i=0;i<l.size();++i) check(l[i]==r[i] && std::isfinite(l[i]));
    std::fill(l.begin(),l.end(),0); std::fill(r.begin(),r.end(),0);
    e.process(out,2,static_cast<int>(l.size()),false);
    for(size_t i=0;i<l.size();++i)check(l[i]==0 && r[i]==0);
    e.process(out,2,static_cast<int>(l.size()),true);
    for(size_t i=0;i<l.size();++i)check(l[i]==0 && r[i]==0);
    e.prepare(44100);
    std::vector<double> mono(32768); mono[0]=0.25;
    double* one[]{mono.data()};
    e.process(one,1,static_cast<int>(mono.size()),true);
    check(mono[e.leftDelaySamples()]!=0);
    std::cout<<"Impulse echo, identical L/R, release and re-press reset, mono tested. No live hook or host tested.\n";
}
