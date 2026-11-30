#pragma once
// Official mda Delay is compiled from the locked Steinberg SDK, unchanged.
#include "mdaDelayProcessor.h"
#include <algorithm>
#include <vector>

namespace voicebank {
class HeldEcho final : private Steinberg::Vst::mda::DelayProcessor {
    using Delay = Steinberg::Vst::mda::DelayProcessor;
    bool initialized_=false, held_=false;
    std::vector<float> left_,right_;
    void clear() {
        std::fill_n(buffer,size+2,0.0f);
        ipos=0;fil0=0.0f;
    }
public:
    ~HeldEcho(){if(initialized_)Delay::terminate();}
    bool prepare(double rate,int maxFrames) {
        if(!initialized_) {
            if(Delay::initialize(nullptr)!=Steinberg::kResultOk)return false;
            initialized_=true;
        }
        Steinberg::Vst::ProcessSetup setup{};
        setup.processMode=Steinberg::Vst::kRealtime;
        setup.symbolicSampleSize=Steinberg::Vst::kSample32;
        setup.maxSamplesPerBlock=maxFrames;
        setup.sampleRate=rate;
        if(Delay::setupProcessing(setup)!=Steinberg::kResultOk)return false;
        recalculate();clear();held_=false;
        left_.resize(maxFrames);right_.resize(maxFrames);return true;
    }
    template<class Sample>
    void apply(Sample** outputs,int channels,int frames,bool pressed) {
        if(!initialized_ || channels<=0 || frames<=0 || frames>static_cast<int>(left_.size()))return;
        if(!pressed){if(held_)clear();held_=false;return;}
        if(!held_){clear();held_=true;}
        for(int i=0;i<frames;++i){left_[i]=static_cast<float>(outputs[0][i]);right_[i]=static_cast<float>(outputs[channels>1?1:0][i]);}
        float* stereo[]={left_.data(),right_.data()};
        Steinberg::Vst::AudioBusBuffers in{},out{};
        in.numChannels=out.numChannels=2;
        in.channelBuffers32=out.channelBuffers32=stereo;
        Steinberg::Vst::ProcessData data{};
        data.numSamples=frames;data.numInputs=data.numOutputs=1;
        data.symbolicSampleSize=Steinberg::Vst::kSample32;
        data.inputs=&in;data.outputs=&out;
        Delay::doProcessing(data);
        for(int i=0;i<frames;++i){
            outputs[0][i]=static_cast<Sample>(channels==1?0.5f*(left_[i]+right_[i]):left_[i]);
            for(int ch=1;ch<channels;++ch)outputs[ch][i]=static_cast<Sample>(ch&1?right_[i]:left_[i]);
        }
    }
};
}
