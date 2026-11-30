#include "SwitchTiming.hpp"
#include <cstdlib>
#include <iostream>
int main(){
 auto check=[](bool ok){if(!ok){std::cerr<<"Timing check failed\n";std::exit(1);}};
 using namespace voicebank;
 LARGE_INTEGER freq{};check(QueryPerformanceFrequency(&freq)!=0);
 const int64_t start=clockTicks();check(start>0);
 const auto step=freq.QuadPart;
 SwitchTiming t;
 t.accepted(1,start);
 check(t.read(1).readyMs<0);
 t.ready(1,8,start+step);
 t.result(1,start+2*step);
 t.popped(1,8,start+2*step);
 check(t.read(1).deliveryMs<0);
 t.popped(1,1,start+3*step);
 auto v=t.read(1);
 check(v.readyMs==1000 && v.resultMs==2000 && v.deliveryMs==3000);
 t.accepted(2,start+4*step);
 check(t.read(2).readyMs<0 && t.read(2).resultMs<0 && t.read(2).deliveryMs<0);
 t.ready(2,0,start+5*step);
 t.popped(2,1,start+6*step);
 check(t.read(2).deliveryMs==2000);
 check(elapsedMs(0,start)<0);
 std::cout<<"Generation timing and prefill exclusion tests passed. No real latency measured.\n";
}
