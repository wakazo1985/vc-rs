#include "VoiceKeys.hpp"
#include <cassert>
#include <vector>
int main(){
    voicebank::KeyState k;
    std::array<bool,6> down{};
    std::vector<unsigned> selections;
    auto select=[&](unsigned n){selections.push_back(n);};
    k.seed(down);
    for(unsigned n=0;n<5;++n){
        down[n]=true; assert(!k.poll(down,select)); assert(!k.poll(down,select));
        down[n]=false;assert(!k.poll(down,select));
    }
    assert((selections==std::vector<unsigned>{0,1,2,3,4}));
    down[5]=true; assert(k.poll(down,select)); assert(k.poll(down,select));
    down[5]=false;assert(!k.poll(down,select));
    assert(selections.size()==5);
}
