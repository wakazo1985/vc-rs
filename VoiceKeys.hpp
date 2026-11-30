#pragma once
// Keyboard state semantics: Microsoft GetAsyncKeyState (high bit only).
#include <array>
#include <cstddef>
#include <cstdint>
namespace rvc {
struct VoiceBinding { uint16_t key=0; uint8_t modifiers=0; };
struct VoiceKeys {
    bool enabled=true;
    std::array<VoiceBinding,6> bindings {{{0x76,0},{0x77,0},{0x78,0},{0x79,0},{0x7a,0},{0x7b,0}}};
    bool valid() const {
        for(std::size_t i=0;i<bindings.size();++i) {
            auto a=bindings[i];
            if(a.key>254 || a.modifiers>15) return false;
            for(std::size_t j=0;j<i;++j)
                if(a.key && a.key==bindings[j].key && a.modifiers==bindings[j].modifiers) return false;
        }
        return true;
    }
};
struct VoiceKeyEvents { int voice=-1; bool echo=false; };
class VoiceKeyTracker {
    std::array<VoiceBinding,6> last_{};
    unsigned previousMask_=0;
    bool active_=false;
public:
    template<class Down> VoiceKeyEvents update(const VoiceKeys& config,uint8_t mods,Down down) {
        if(!config.enabled || !config.valid()) { active_=false; previousMask_=0; return {}; }
        unsigned mask=0, changed=0;
        for(unsigned i=0;i<6;++i) {
            auto b=config.bindings[i];
            if(b.key && mods==b.modifiers && down(b.key)) mask|=1u<<i;
            if(b.key!=last_[i].key || b.modifiers!=last_[i].modifiers) changed|=1u<<i;
            last_[i]=b;
        }
        unsigned rising=active_ ? mask & ~previousMask_ & ~changed : 0;
        previousMask_=mask; active_=true;
        VoiceKeyEvents events;
        for(unsigned i=0;i<5;++i) if(rising&(1u<<i)) events.voice=static_cast<int>(i);
        events.echo=(mask&(1u<<5))!=0 && !(changed&(1u<<5));
        return events;
    }
};
}
