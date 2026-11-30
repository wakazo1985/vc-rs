#pragma once
#include "WorkerClient.hpp"
#include <windows.h>
#include <array>
#include <atomic>
#include <chrono>
#include <mutex>
#include <thread>

namespace voicebank {
class KeyState {
    std::array<bool,6> previous_{};
public:
    void seed(const std::array<bool,6>& now) noexcept { previous_=now; }
    template<class Select>
    bool poll(const std::array<bool,6>& now, Select select) {
        for (unsigned i=0;i<5;++i)
            if (now[i] && !previous_[i]) select(i);
        previous_=now;
        return now[5];
    }
};
class VoiceKeys {
    rvc::WorkerClient& worker_;
    std::mutex keysMutex_;
    std::array<int,6> keys_{VK_F7,VK_F8,VK_F9,VK_F10,VK_F11,VK_F12};
    std::atomic<bool> stop_{false}, echo_{false};
    std::thread poller_;
    void run() {
        KeyState state;
        std::array<int,6> previousKeys{};
        while (!stop_.load(std::memory_order_acquire)) {
            std::array<int,6> keys;
            { std::lock_guard<std::mutex> lock(keysMutex_); keys=keys_; }
            std::array<bool,6> down{};
            for (unsigned i=0;i<6;++i) down[i]=(GetAsyncKeyState(keys[i]) & 0x8000)!=0;
            if(keys!=previousKeys) { state.seed(down); previousKeys=keys; echo_.store(false); }
            else echo_.store(state.poll(down,[this](unsigned slot){worker_.selectVoice(slot);}),std::memory_order_release);
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
    }
public:
    explicit VoiceKeys(rvc::WorkerClient& worker):worker_(worker),poller_([this]{run();}) {}
    ~VoiceKeys(){stop_.store(true,std::memory_order_release);if(poller_.joinable())poller_.join();}
    bool echoHeld() const noexcept{return echo_.load(std::memory_order_acquire);}
    std::array<int,6> keyMap() {std::lock_guard<std::mutex> lock(keysMutex_);return keys_;}
    bool setKeys(const std::array<int,6>& keys) {
        for(unsigned i=0;i<keys.size();++i){if(keys[i]<1||keys[i]>254)return false;for(unsigned j=0;j<i;++j)if(keys[i]==keys[j])return false;}
        std::lock_guard<std::mutex> lock(keysMutex_);keys_=keys;return true;
    }
    bool setKey(unsigned action,int vk) {
        if(action>=keys_.size() || vk<1 || vk>254) return false;
        std::lock_guard<std::mutex> lock(keysMutex_);
        for(unsigned i=0;i<keys_.size();++i) if(i!=action && keys_[i]==vk) return false;
        keys_[action]=vk;return true;
    }
};
}
