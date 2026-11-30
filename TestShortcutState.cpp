#include "ShortcutState.hpp"
#include <cassert>
#include <vector>

int main(){
    using namespace voicebank;
    ShortcutState state;
    auto keys=initialKeys;
    KeyLevels down{};
    std::vector<unsigned> calls;
    auto select=[&](unsigned n){calls.push_back(n);};

    down[2]=true; // already held at startup, not a new selection
    assert(!state.update(keys,down,select));
    assert(calls.empty());
    down[2]=false;
    state.update(keys,down,select);
    for(unsigned i=0;i<5;++i){
        down[i]=true;
        assert(!state.update(keys,down,select));
        assert(calls.back()==i);
        auto n=calls.size();
        for(int j=0;j<100;++j)state.update(keys,down,select);
        assert(calls.size()==n);
        down[i]=false;
        state.update(keys,down,select);
    }
    assert(calls.size()==5);
    down[5]=true;
    for(int i=0;i<100;++i)assert(state.update(keys,down,select));
    assert(calls.size()==5);
    down[5]=false;
    assert(!state.update(keys,down,select));
    keys[0]=0x41;
    down[0]=true;
    state.update(keys,down,select);
    assert(calls.size()==5); // remapped key already held
    down[0]=false;state.update(keys,down,select);
    down[0]=true;state.update(keys,down,select);
    assert(calls.size()==6&&calls.back()==0);
    assert(validKeys(keys));
    keys[1]=keys[0];assert(!validKeys(keys));
    keys[1]=0;assert(!validKeys(keys));
}
