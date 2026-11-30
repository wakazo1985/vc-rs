#pragma once
namespace voicebank {
// Routing only. Original stereo remains untouched; converted mode is dual mono.
template<class Sample>
void convertedMono(Sample** out,int channels,int frames,bool converted) noexcept {
    if (!converted || channels<2 || frames<=0) return;
    for(int n=0;n<frames;++n) {
        const Sample mono=static_cast<Sample>(0.5*(out[0][n]+out[1][n]));
        for(int ch=0;ch<channels;++ch)out[ch][n]=mono;
    }
}
}
