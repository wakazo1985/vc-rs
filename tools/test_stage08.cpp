#include "ShortcutController.hpp"
#include <cstdlib>
#include <iostream>
using namespace voicebank;
int main() {
    auto check=[](bool b){ if(!b){std::cerr<<"Key edge test failed\n";std::exit(1);} };
    // Fixture only, not runtime configuration.
    Keys keys{VK_F7,VK_F8,VK_F9,VK_F10,VK_F11,VK_F12};
    check(KeyEdges::valid(keys));
    auto duplicate=keys; duplicate[1]=duplicate[0]; check(!KeyEdges::valid(duplicate));
    auto empty=keys; empty[5]=0; check(!KeyEdges::valid(empty));
    KeyEdges e(keys);
    for(unsigned i=0;i<5;++i) {
        check(e.event(keys[i],true)==static_cast<int>(i));
        check(e.event(keys[i],true)==-1);
        check(e.event(keys[i],false)==-1);
        check(e.event(keys[i],true)==static_cast<int>(i));
        check(e.event(keys[i],false)==-1);
    }
    check(!e.echoHeld());
    check(e.event(keys[5],true)==5 && e.echoHeld());
    check(e.event(keys[5],true)==-1 && e.echoHeld());
    check(e.event(keys[2],true)==2 && e.echoHeld());
    check(e.event(keys[2],false)==-1 && e.echoHeld());
    check(e.event(keys[5],false)==-1 && !e.echoHeld());
    check(e.event('A',true)==-1);
    keys[1]=VK_F6;
    KeyEdges rebound(keys);
    check(rebound.event(VK_F8,true)==-1);
    check(rebound.event(VK_F6,true)==1);
    ShortcutController c;
    check(!c.active() && !c.echoHeld());
    check(!c.start(duplicate,[](unsigned){return true;}));
    c.stop();
    check(!c.active() && !c.echoHeld());
    std::cout<<"Key edge, duplicate, rebinding, inactive state tests passed. Live hook not tested.\n";
}
