#pragma once
#include <atomic>
#include <cstdint>
#include <windows.h>

namespace voicebank {
inline int64_t clockTicks() noexcept {
    LARGE_INTEGER n{};
    return QueryPerformanceCounter(&n) ? n.QuadPart : 0;
}
inline double elapsedMs(int64_t first,int64_t last) noexcept {
    LARGE_INTEGER f{};
    if(first<=0 || last<first || !QueryPerformanceFrequency(&f) || f.QuadPart<=0)return -1;
    return 1000.0*static_cast<double>(last-first)/static_cast<double>(f.QuadPart);
}
// Each stamp has one writer; the generation prevents attributing old results to new requests.
class TimingStamp {
public:
    void put(uint64_t generation,int64_t tick) noexcept {
        version_.store(0,std::memory_order_release);
        ticks_.store(tick,std::memory_order_relaxed);
        version_.store(generation,std::memory_order_release);
    }
    int64_t get(uint64_t generation) const noexcept {
        if(!generation || version_.load(std::memory_order_acquire)!=generation)return 0;
        auto t=ticks_.load(std::memory_order_relaxed);
        return version_.load(std::memory_order_acquire)==generation?t:0;
    }
private:
    std::atomic<uint64_t> version_{0};
    std::atomic<int64_t> ticks_{0};
};
class SwitchTiming {
public:
    void accepted(uint64_t g,int64_t t) noexcept {request_.put(g,t);}
    // Called while the original ring reset exclusion is held.
    void ready(uint64_t g,uint64_t prefill,int64_t t) noexcept {
        prefill_=prefill; popped_=0;
        delivered_.put(0,0); result_.put(0,0); ready_.put(g,t);
    }
    void result(uint64_t g,int64_t t) noexcept {
        if(!result_.get(g)) result_.put(g,t);
    }
    void popped(uint64_t g,uint64_t count,int64_t t) noexcept {
        const auto previous=popped_;popped_+=count;
        if(previous<=prefill_&&popped_>prefill_)delivered_.put(g,t);
    }
    struct Values {double readyMs,resultMs,deliveryMs;};
    Values read(uint64_t g) const noexcept {
        const auto a=request_.get(g);
        return {elapsedMs(a,ready_.get(g)),elapsedMs(a,result_.get(g)),elapsedMs(a,delivered_.get(g))};
    }
private:
    TimingStamp request_,ready_,result_,delivered_;
    uint64_t prefill_=0,popped_=0;
};
}
