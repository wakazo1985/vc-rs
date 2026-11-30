#pragma once
// Exact coefficients and delay from existing VoiceBank echo.rs (f0165e99).
#include <algorithm>
#include <array>
#include <cstddef>
#include <vector>
namespace rvc {
class HoldEcho {
    std::vector<std::array<float,2>> delay_;
    size_t position_=0, valid_=0;
public:
    void reset(unsigned rate) {
        delay_.assign(std::max<size_t>(1,static_cast<size_t>(rate)*180/1000),{0.f,0.f});
        clear();
    }
    void clear() noexcept { position_=0; valid_=0; }
    template<class Sample> void process(Sample** channels,int count,int frames,bool held) noexcept {
        if(!held || delay_.empty()) { clear(); return; }
        if(count<=0 || frames<=0) return;
        for(int i=0;i<frames;++i) {
            const auto prev=valid_==delay_.size()?delay_[position_]:std::array<float,2>{0.f,0.f};
            for(int c=0;c<std::min(count,2);++c) {
                const float dry=static_cast<float>(channels[c][i]);
                delay_[position_][c]=0.65f*dry+0.35f*prev[c];
                channels[c][i]=static_cast<Sample>(0.78f*dry+0.22f*prev[c]);
            }
            if(count==1) delay_[position_][1]=0.f;
            position_=(position_+1)%delay_.size();
            valid_=std::min(valid_+1,delay_.size());
        }
    }
};
}
