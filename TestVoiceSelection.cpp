#include "VoiceSelection.hpp"
#include <cassert>
#include <fstream>
#include <iostream>
int main(int argc,char** argv){
    assert(argc==2);
    const auto root=std::filesystem::u8path(argv[1]);
    for(unsigned i=1;i<=4;++i){
        const auto folder=root/std::filesystem::u8path(voicebank::profiles[i-1].folder);
        std::filesystem::create_directories(folder);
        std::ofstream(folder/(i==2?"D.pth":"original.pth"))<<"PTH fixture";
        std::ofstream(folder/(i==2?"D.index":"original.index"))<<"INDEX fixture";
        std::string error;
        assert(voicebank::resolveModel(root,i,error));
        assert(error.empty());
    }
    assert(!voicebank::profiles[0].index.has_value());
    assert(!voicebank::profiles[0].rms.has_value());
    voicebank::SelectionState s;
    assert(s.selected()==0&&s.loaded()==0);
    for(unsigned i=1;i<=4;++i){
        assert(s.needsModel(i));s.commit(i);
        assert(s.selected()==i&&!s.needsModel(i));
        s.commit(0);assert(s.selected()==0&&!s.needsModel(i));
        s.commit(i);assert(s.selected()==i&&!s.needsModel(i));
    }
    s.invalidateModel();assert(s.needsModel(4));
    std::string error;
    assert(!voicebank::resolveModel(root,5,error));
    std::ofstream(root/"models"/"toddler"/"extra.pth")<<"duplicate";
    assert(!voicebank::resolveModel(root,1,error));
    std::cout<<"Selection state and original path fixtures passed\n";
}
