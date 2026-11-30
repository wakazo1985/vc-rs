#pragma once
#include <array>
#include <cstddef>
namespace voicebank {
using KeyMap=std::array<int,6>;
using KeyLevels=std::array<bool,6>;

// Key assignments from the unchanged stage 01 lock. Windows VK_F7 ... VK_F12.
inline constexpr KeyMap initialKeys{{0x76,0x77,0x78,0x79,0x7A,0x7B}};
inline bool validKeys(const KeyMap& keys) noexcept {
    for(size_t i=0;i<keys.size();++i){
        if(keys[i]<1||keys[i]>254)return false;
        for(size_t j=0;j<i;++j)if(keys[i]==keys[j])return false;
    }
    return true;
}

class ShortcutState {
    KeyMap priorKeys_{};
    KeyLevels priorDown_{};
    bool initialized_=false;
public:
    template<class Select>
    bool update(const KeyMap& keys,const KeyLevels& down,Select select){
        if(initialized_){
            for(unsigned i=0;i<5;++i){
                if(keys[i]==priorKeys_[i]&&down[i]&&!priorDown_[i])select(i);
            }
        }
        priorKeys_=keys;
        priorDown_=down;
        initialized_=true;
        // Echo is a physical held state, not a toggle or a voice selection.
        return down[5];
    }
};
}
