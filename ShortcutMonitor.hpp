#pragma once
#include "ShortcutState.hpp"
#include "WorkerClient.hpp"
#include <windows.h>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <thread>

namespace voicebank {
class ShortcutMonitor {
    rvc::WorkerClient& worker_;
    std::mutex mutex_;
    std::condition_variable wake_;
    KeyMap keys_=initialKeys;
    bool stop_=false;
    std::atomic<bool> echoHeld_{false};
    std::thread thread_;

    void run(){
        ShortcutState state;
        std::unique_lock<std::mutex> lock(mutex_);
        while(!stop_){
            const auto map=keys_;
            lock.unlock();
            KeyLevels levels{};
            for(size_t i=0;i<map.size();++i)
                levels[i]=(GetAsyncKeyState(map[i])&0x8000)!=0;
            // Store the hold state before potentially accessing model paths.
            echoHeld_.store(levels[5],std::memory_order_release);
            state.update(map,levels,[this](unsigned slot){worker_.selectVoice(slot);});
            lock.lock();
            // The prior documented key monitoring interval is 10 ms.
            wake_.wait_for(lock,std::chrono::milliseconds(10),[this]{return stop_;});
        }
        echoHeld_.store(false,std::memory_order_release);
    }
public:
    explicit ShortcutMonitor(rvc::WorkerClient& worker):worker_(worker),thread_([this]{run();}){}
    ~ShortcutMonitor(){
        {std::lock_guard<std::mutex> lock(mutex_);stop_=true;}
        wake_.notify_one();
        if(thread_.joinable())thread_.join();
    }
    ShortcutMonitor(const ShortcutMonitor&)=delete;
    bool echoHeld() const noexcept{return echoHeld_.load(std::memory_order_acquire);}
    KeyMap keyMap(){std::lock_guard<std::mutex> lock(mutex_);return keys_;}
    bool setKeyMap(const KeyMap& map){
        if(!validKeys(map))return false;
        std::lock_guard<std::mutex> lock(mutex_);
        keys_=map;
        return true;
    }
};
}
