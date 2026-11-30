/*
 *  mdaDelayProcessor.cpp
 *  mda-vst3
 *
 *  Created by Arne Scheffler on 6/14/08.
 *
 *  mda VST Plug-ins
 *
 *  Copyright (c) 2008 Paul Kellett
 *
 *  Permission is hereby granted, free of charge, to any person obtaining a copy of this software
 * and associated documentation files (the "Software"), to deal in the Software without restriction,
 * including without limitation the rights to use, copy, modify, merge, publish, distribute,
 * sublicense, and/or sell copies of the Software, and to permit persons to whom the Software is
 * furnished to do so, subject to the following conditions: The above copyright notice and this
 * permission notice shall be included in all copies or substantial portions of the Software.
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT
 * NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND
 * NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM,
 * DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
 * OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.
 *
 */

#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>

namespace voicebank {
// Adapter of SDK mda Delay, pinned public.sdk a3911a4615dabbfdfd9d181ee26b05c70c289a95.
// Original DSP coefficients and parameter defaults retained; host/hold and mono routing are new.
class HeldEcho {
public:
    void prepare(double sampleRate) noexcept {
        sampleRate_=sampleRate;
        prepared_=std::isfinite(sampleRate) && sampleRate>0;
        if (prepared_) recalculate();
        clear();
    }
    // On the audio thread only, after the original voice path.
    // Off means no sample modifications, including gain.
    template<class Sample>
    void process(Sample** out,int channels,int frames,bool held) noexcept {
        if (!prepared_ || !held) {
            if (wasHeld_) clear();
            return;
        }
        if (channels<=0 || frames<=0) return;
        wasHeld_=true;
        // SDK has stereo delay taps. Feed mono, average the two outputs and duplicate
        // to preserve the requested identical converted L/R (explicit adapter choice).
        int i=ipos, l=(i+ldel)%(size+1), r=(i+rdel)%(size+1), s=size;
        float f0=fil0;
        for(int n=0;n<frames;++n) {
            const float a=static_cast<float>(out[0][n]);
            const float b=channels>1?static_cast<float>(out[1][n]):a;
            const float mono=0.5f*(a+b);
            const float ol=buffer[l], or_=buffer[r];
            const float tmp=wet*(mono+mono)+fbk*(ol+or_);
            f0=fil*(f0-tmp)+tmp;
            buffer[i]=lmix*f0+hmix*tmp;
            if (--i<0) i=s;
            if (--l<0) l=s;
            if (--r<0) r=s;
            const float left=dry*mono+ol, right=dry*mono+or_;
            const Sample output=static_cast<Sample>(0.5f*(left+right));
            for(int ch=0;ch<channels;++ch) out[ch][n]=output;
        }
        ipos=i;
        fil0=std::fabs(f0)<1.0e-10?0.0f:f0;
    }
    int leftDelaySamples() const noexcept {return ldel;}
    int rightDelaySamples() const noexcept {return rdel;}
private:
    void clear() noexcept {
        buffer.fill(0.0f);
        ipos=0;
        fil0=0.0f;
        wasHeld_=false;
    }
    // SDK's original normalized defaults; test baseline only, not tuned voice settings.
    const std::array<float,6> params{0.50f,0.27f,0.70f,0.50f,0.33f,0.50f};
    static constexpr int size=32766;
    std::array<float,size+2> buffer{};
    int ipos=0,ldel=4,rdel=4;
    float wet=0,dry=0,fbk=0,lmix=0,hmix=0,fil=0,fil0=0;
    double sampleRate_=0;
    bool prepared_=false,wasHeld_=false;
void recalculate() noexcept
{
	float tmp;
	ldel = (int)(size * params[0] * params[0]);
	if (ldel<4) ldel=4;

	switch (int (params[1] * 17.9f)) //fixed left/right ratios
	{
		case  17: tmp = 0.5000f; break;
		case  16: tmp = 0.6667f; break;
		case  15: tmp = 0.7500f; break;
		case  14: tmp = 0.8333f; break;
		case  13: tmp = 1.0000f; break;
		case  12: tmp = 1.2000f; break;
		case  11: tmp = 1.3333f; break;
		case  10: tmp = 1.5000f; break;
		case   9: tmp = 2.0000f; break;
		default: tmp = static_cast<float> (4.0f * params[1]); break; //variable ratio
	}
	rdel = (int)(size * params[0] * params[0] * tmp);
	if (rdel>size) rdel=size;
	if (rdel<4) rdel=4;

	fil = static_cast<float> (params[3]);

	if (params[3]>0.5f)  //simultaneously change crossover frequency & high/low mix
	{
		fil = 0.5f * fil - 0.25f; 
		lmix = -2.0f * fil;
		hmix = 1.0f;
	}
	else 
	{ 
		hmix = 2.0f * fil; 
		lmix = 1.0f - hmix;
	}
	fil = (float)std::exp (-6.2831853f * std::pow (10.0f, 2.2f + 4.5f * fil) / sampleRate_);

	fbk = static_cast<float> (0.495f * params[2]);
	wet = static_cast<float> (1.0f - params[4]);
	wet = static_cast<float> (params[5] * (1.0f - wet * wet)); //-3dB at 50% mix
	dry = static_cast<float> (params[5] * 2.0f * (1.0f - params[4] * params[4]));
}

};
}
