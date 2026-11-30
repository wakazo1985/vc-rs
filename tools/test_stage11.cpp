#include "VoiceRouting.hpp"
#include <cstdlib>
#include <iostream>
int main(){
 auto check=[](bool ok){if(!ok){std::cerr<<"Routing failed\n";std::exit(1);}};
 float l[]{0.25f,-0.5f},r[]{0.75f,0.25f};
 float* out[]{l,r};
 voicebank::convertedMono(out,2,2,false);
 check(l[0]==0.25f&&r[0]==0.75f&&l[1]==-0.5f&&r[1]==0.25f);
 voicebank::convertedMono(out,2,2,true);
 check(l[0]==0.5f&&r[0]==0.5f&&l[1]==-0.125f&&r[1]==-0.125f);
 double mono[]{0.75,-0.25};double* m[]{mono};
 voicebank::convertedMono(m,1,2,true);
 check(mono[0]==0.75&&mono[1]==-0.25);
 voicebank::convertedMono<float>(nullptr,0,0,true);
 std::cout<<"Original bypass and converted mono routing passed. Host activation not tested here.\n";
}
