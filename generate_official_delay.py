"""Use the pinned SDK mda Delay's original equations and defaults."""
from pathlib import Path
import subprocess
import sys
sdk=Path(sys.argv[1]).resolve()/"RVCRealtimeVST/third_party/vst3sdk/public.sdk"
actual=subprocess.check_output(["git","-C",str(sdk),"rev-parse","HEAD"],text=True).strip()
if actual!="a3911a4615dabbfdfd9d181ee26b05c70c289a95":
    raise RuntimeError("Unexpected VST3 SDK source: "+actual)
source=(sdk/"samples/vst/mda-vst3/source/mdaDelayProcessor.cpp").read_text(encoding="utf-8")
def body(signature):
    start=source.index("{",source.index(signature))
    depth=0
    for i in range(start,len(source)):
        depth+=(source[i]=="{")-(source[i]=="}")
        if depth==0: return source[start:i+1]
    raise ValueError(signature)
license=source[:source.index('#include')]
defaults="\n".join(line.strip() for line in body("DelayProcessor::initialize (").splitlines() if "params[" in line or "size = " in line)
assert defaults.count("params[")==6
header=license+"""#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>
namespace rvc {
class OfficialMdaDelay {
    using int32=std::int32_t;
    struct Bus { float** channelBuffers32; };
    struct ProcessData { int32 numSamples; Bus* inputs; Bus* outputs; };
    double rate=48000;
    double params[7]={};
    std::vector<float> storage;
    float* buffer=nullptr;
    int32 size=0,ipos=0,ldel=0,rdel=0;
    float wet=0,dry=0,fbk=0,lmix=0,hmix=0,fil=0,fil0=0;
    bool wasHeld=false;
    double getSampleRate() const { return rate; }
    void recalculate () """+body("DelayProcessor::recalculate ()")+"""
    void doProcessing (ProcessData& data) """+body("DelayProcessor::doProcessing (")+"""
public:
    void reset(unsigned sampleRate) {
        rate=sampleRate;
        """+defaults+"""
        storage.assign(size+2,0.f);
        buffer=storage.data();
        clear();
        recalculate();
    }
    void clear() noexcept {
        std::fill(storage.begin(),storage.end(),0.f);
        ipos=0; fil0=0.f; wasHeld=false;
    }
    template<class Sample> void process(Sample** channels,int count,int frames,bool held) noexcept {
        if(!held) { if(wasHeld) clear(); return; }
        if(!buffer || count<1 || frames<=0) return;
        wasHeld=true;
        // Padded scratch for the original SDK's pre-decrement pointer idiom.
        std::array<float,257> left{},right{},outL{},outR{};
        float* in[]={left.data()+1,right.data()+1};
        float* out[]={outL.data()+1,outR.data()+1};
        Bus input{in},output{out};
        for(int pos=0;pos<frames;) {
            int n=std::min(256,frames-pos);
            for(int j=0;j<n;++j) {
                in[0][j]=static_cast<float>(channels[0][pos+j]);
                in[1][j]=static_cast<float>(channels[count>1?1:0][pos+j]);
            }
            ProcessData data{n,&input,&output};
            doProcessing(data);
            for(int j=0;j<n;++j) {
                channels[0][pos+j]=static_cast<Sample>(out[0][j]);
                if(count>1) channels[1][pos+j]=static_cast<Sample>(out[1][j]);
            }
            pos+=n;
        }
    }
};
}
"""
Path("OfficialMdaDelay.hpp").write_text(header,encoding="utf-8")
print("Generated exact SDK delay equations and defaults; retained upstream copyright")
