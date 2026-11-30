#pragma once
#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <vector>
namespace voicebank {
// Single producer / single consumer. No shared reset; each side owns its index.
class TaggedRing {
    std::vector<float> data_;
    std::vector<uint64_t> tags_;
    size_t mask_;
    alignas(64) std::atomic<size_t> write_{0};
    alignas(64) std::atomic<size_t> read_{0};
    static size_t capacity(size_t n){size_t c=1;while(c<n)c<<=1;return c;}
public:
    explicit TaggedRing(size_t n):data_(capacity(n)),tags_(data_.size()),mask_(data_.size()-1){}
    size_t readable() const noexcept {
        auto r=read_.load(std::memory_order_acquire);
        return write_.load(std::memory_order_acquire)-r;
    }
    size_t push(const float* src,size_t n,uint64_t token) noexcept {
        auto w=write_.load(std::memory_order_relaxed);
        auto r=read_.load(std::memory_order_acquire);
        n=std::min(n,data_.size()-(w-r));
        for(size_t i=0;i<n;++i){auto p=(w+i)&mask_;data_[p]=src[i];tags_[p]=token;}
        write_.store(w+n,std::memory_order_release);return n;
    }
    void discardBefore(uint64_t token) noexcept {
        auto r=read_.load(std::memory_order_relaxed);
        auto w=write_.load(std::memory_order_acquire);
        while(r!=w&&tags_[r&mask_]<token)++r;
        read_.store(r,std::memory_order_release);
    }
    size_t popMatching(float* dst,size_t n,uint64_t token,bool exact=false) noexcept {
        discardBefore(token);
        auto r=read_.load(std::memory_order_relaxed);
        auto w=write_.load(std::memory_order_acquire);
        size_t matched=0;
        while(matched<n&&matched<w-r&&tags_[(r+matched)&mask_]==token)++matched;
        if(exact&&matched<n){
            // Incomplete old group may be discarded only if a newer group is present.
            if(matched<w-r)read_.store(r+matched,std::memory_order_release);
            return 0;
        }
        for(size_t i=0;i<matched;++i)dst[i]=data_[(r+i)&mask_];
        read_.store(r+matched,std::memory_order_release);return matched;
    }
};
}
