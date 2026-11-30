#include "WorkerClient.hpp"
#include <cstdlib>
#include <iostream>

int main() {
    rvc::WorkerClient w;
    using P = rvc::WorkerClient::CharacterProfile;
    // No model files or runtime paths are supplied. This exercises requests, not inference.
    auto check=[](bool ok){ if(!ok){std::cerr<<"selection check failed\n";std::exit(1);} };
    check(w.selectCharacter(0));
    auto version=w.requestedVersion();
    check(w.selectCharacter(0) && w.requestedVersion()==version);
    check(!w.selectCharacter(1,"fixture.pth","fixture.index",std::nullopt));
    check(w.requestedVersion()==version);
    check(w.selectCharacter(1,"fixture.pth","fixture.index",P{12,0,0.5f,0}));
    version=w.requestedVersion();
    check(w.characterSlot()==1);
    check(w.selectCharacter(1,"fixture.pth","fixture.index",P{12,0,0.5f,0}));
    check(w.requestedVersion()==version);
    check(!w.selectCharacter(2,"other.pth","",P{15,1,0.25f,0}));
    check(w.requestedVersion()==version);
    check(w.selectCharacter(2,"other.pth","other.index",P{15,1,0.25f,0}));
    check(w.characterSlot()==2 && w.requestedVersion()!=version);
    check(!w.characterReady());
    check(w.selectCharacter(0) && w.characterSlot()==0);
    check(!w.characterReady());
    w.setEnabled(false);
    check(w.characterSlot()==-1);
    std::cout<<"Selection requests verified (no GPU or audio test)\n";
}
