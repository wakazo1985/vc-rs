#pragma once
// Port of the existing VoiceBank hotkeys.rs (f0165e99), no new host parameters.
#include <array>
#include <cstddef>
#include <cstdint>
namespace rvc {
struct VoiceBinding {
    uint16_t key = 0;
    uint8_t modifiers = 0;
    bool operator==(const VoiceBinding& b) const { return key == b.key && modifiers == b.modifiers; }
};
struct VoiceKeys {
    bool enabled = true;
    std::array<VoiceBinding,6> bindings {{{0x76,0},{0x77,0},{0x78,0},{0x79,0},{0x7a,0},{0x7b,0}}};
    bool operator==(const VoiceKeys& b) const { return enabled == b.enabled && bindings == b.bindings; }
    static bool supported(uint16_t k) {
        return k==0 || (k>=0x70 && k<=0x87) || (k>=0x41 && k<=0x5a) ||
            (k>=0x30 && k<=0x39) || (k>=0x60 && k<=0x69) ||
            k==0x20 || k==9 || k==13 || k==27 || (k>=0x21 && k<=0x28) || k==0x2d || k==0x2e;
    }
    bool valid() const {
        for (size_t i=0;i<bindings.size();++i) {
            const auto& x=bindings[i];
            if (!supported(x.key) || x.modifiers>15) return false;
            for(size_t j=0;j<i;++j) if(x.key && x==bindings[j]) return false;
        }
        return true;
    }
};
struct VoiceKeyEvents { int voice=-1; bool echo=false; };
class VoiceKeyTracker {
    bool initialized_=false;
    VoiceKeys config_;
    std::array<bool,6> previous_ {};
public:
    template<class Down> VoiceKeyEvents update(const VoiceKeys& config, uint8_t modifiers, Down down) {
        std::array<bool,6> current {};
        if(config.enabled && config.valid())
            for(size_t i=0;i<6;++i) {
                const auto& b=config.bindings[i];
                current[i]=b.key && b.modifiers==modifiers && down(b.key);
            }
        if(!initialized_ || !(config_==config)) {
            initialized_=true; config_=config; previous_=current; return {};
        }
        VoiceKeyEvents e;
        e.echo=current[5];
        for(size_t i=0;i<5;++i) if(current[i] && !previous_[i]) e.voice=static_cast<int>(i);
        previous_=current;
        return e;
    }
};
}
