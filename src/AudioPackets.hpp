#pragma once
// Queue implementation is the unchanged iPlug2 IPlugQueue from the locked SDK.
// This adapter only attaches selection epochs to fixed-size audio packets.
#include "IPlugQueue.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <cstdint>
#include <cstddef>
#include <type_traits>
namespace voicebank {
class SelectionEpoch {
    std::atomic<uint64_t> value_{8};
    static_assert(std::atomic<uint64_t>::is_always_lock_free,"x64 lock-free epoch required");
public:
    uint64_t get() const noexcept {return value_.load(std::memory_order_acquire);}
    static unsigned slot(uint64_t e) noexcept{return static_cast<unsigned>(e&7u);}
    void select(unsigned s) noexcept {
        if(s>4)return;
        auto prior=get();
        while(slot(prior)!=s && !value_.compare_exchange_weak(prior,((prior>>3)+1)*8+s,std::memory_order_acq_rel)){}
    }
    void restart() noexcept {value_.fetch_add(8,std::memory_order_acq_rel);}
    void discontinuity(uint64_t e) noexcept {value_.compare_exchange_strong(e,e+8,std::memory_order_acq_rel);}
};
struct Packet {
    static constexpr size_t frames=128;
    uint64_t epoch;
    size_t used;
    std::array<float,frames> samples;
};
static_assert(std::is_trivially_copyable<Packet>::value,"SDK queue stores POD audio packets");
class AudioPackets {
    iplug::IPlugQueue<Packet> queue_;
    size_t offset_=0; // consumer-owned; producer never resets it
public:
    explicit AudioPackets(int packets):queue_(packets){}
    size_t publish(const float* source,size_t count,uint64_t epoch) noexcept{
        size_t done=0;
        while(done<count){
            Packet p{};
            p.epoch=epoch;p.used=std::min(Packet::frames,count-done);
            std::copy_n(source+done,p.used,p.samples.data());
            if(!queue_.Push(p))break;
            done+=p.used;
        }
        return done;
    }
    size_t take(float* dest,size_t count,uint64_t epoch,size_t staleBudget) noexcept {
        size_t copied=0;
        while(queue_.ElementsAvailable()){
            const Packet& p=queue_.Peek();
            if(p.epoch>epoch)break;
            if(p.epoch<epoch){
                if(!staleBudget)break;
                --staleBudget;Packet removed;queue_.Pop(removed);offset_=0;continue;
            }
            if(copied==count)break;
            const auto n=std::min(count-copied,p.used-offset_);
            std::copy_n(p.samples.data()+offset_,n,dest+copied);
            copied+=n;offset_+=n;
            if(offset_==p.used){Packet removed;queue_.Pop(removed);offset_=0;}
        }
        return copied;
    }
};
}
