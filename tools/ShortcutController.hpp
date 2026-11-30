#pragma once
#include <array>
#include <atomic>
#include <functional>
#include <future>
#include <mutex>
#include <thread>
#include <utility>
#include <windows.h>
#pragma comment(lib, "User32.lib")

namespace voicebank {
using Keys = std::array<unsigned, 6>;

// Pure key-edge state: original + four characters + held echo.
class KeyEdges {
public:
    static bool valid(const Keys& keys) noexcept {
        for (size_t i=0; i<keys.size(); ++i) {
            if (!keys[i] || keys[i]>=255) return false;
            for (size_t j=0; j<i; ++j) if (keys[i]==keys[j]) return false;
        }
        return true;
    }
    explicit KeyEdges(const Keys& keys) : keys_(keys) {}
    // Return slot on first down, -1 on release, repeats or unrelated key.
    int event(unsigned key, bool down) noexcept {
        for (size_t i=0; i<keys_.size(); ++i) {
            if (keys_[i]!=key) continue;
            const bool first=down && !down_[i];
            down_[i]=down;
            return first ? static_cast<int>(i) : -1;
        }
        return -1;
    }
    bool echoHeld() const noexcept { return down_[5]; }
private:
    Keys keys_;
    std::array<bool,6> down_{};
};

class ShortcutController {
public:
    using Select = std::function<bool(unsigned)>;
    ShortcutController() = default;
    ~ShortcutController() { stop(); }
    ShortcutController(const ShortcutController&) = delete;
    ShortcutController& operator=(const ShortcutController&) = delete;

    // Control thread only. No defaults or implicit registrations.
    bool start(const Keys& keys, Select select) {
        if (!KeyEdges::valid(keys) || !select) return false;
        std::lock_guard<std::mutex> lock(lifecycle_);
        stopLocked();
        edges_=KeyEdges(keys);
        select_=std::move(select);
        failed_.store(false);
        active_.store(true);
        try {
            std::promise<DWORD> dispatchReady;
            auto df=dispatchReady.get_future();
            dispatch_=std::thread([this, &dispatchReady] {
                MSG msg{};
                PeekMessageW(&msg, nullptr, 0, 0, PM_NOREMOVE);
                dispatchReady.set_value(GetCurrentThreadId());
                BOOL result;
                while ((result=GetMessageW(&msg,nullptr,0,0))>0) {
                    if (msg.message==kSelection && active_.load()) {
                        try { if (!select_(static_cast<unsigned>(msg.wParam))) failed_.store(true); }
                        catch (...) { failed_.store(true); }
                    }
                }
                if (result<0) failed_.store(true);
                active_.store(false);
                echo_.store(false);
            });
            dispatchId_=df.get();
            std::promise<bool> hookReady;
            auto hf=hookReady.get_future();
            hook_=std::thread([this,&hookReady] {
                MSG msg{};
                PeekMessageW(&msg,nullptr,0,0,PM_NOREMOVE);
                hookId_.store(GetCurrentThreadId());
                current_=this;
                HMODULE module=nullptr;
                if (GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                    GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                    reinterpret_cast<LPCWSTR>(&moduleAnchor_), &module)) {
                    HHOOK hook=SetWindowsHookExW(WH_KEYBOARD_LL, callback,module,0);
                    if (hook) {
                        hookReady.set_value(true);
                        BOOL result;
                        while ((result=GetMessageW(&msg,nullptr,0,0))>0) {
                            TranslateMessage(&msg);
                            DispatchMessageW(&msg);
                        }
                        if (result<0) failed_.store(true);
                        UnhookWindowsHookEx(hook);
                        current_=nullptr;
                        active_.store(false);
                        echo_.store(false);
                        return;
                    }
                }
                current_=nullptr;
                failed_.store(true);
                active_.store(false);
                hookReady.set_value(false);
            });
            if (hf.get()) return true;
        } catch (...) { failed_.store(true); }
        stopLocked();
        return false;
    }

    void stop() {
        std::lock_guard<std::mutex> lock(lifecycle_);
        stopLocked();
    }
    bool echoHeld() const noexcept { return active_.load() && echo_.load(); }
    bool active() const noexcept { return active_.load(); }
    bool failed() const noexcept { return failed_.load(); }
private:
    static constexpr UINT kSelection=WM_APP+1;
    inline static int moduleAnchor_=0;
    inline static thread_local ShortcutController* current_=nullptr;
    static LRESULT CALLBACK callback(int code, WPARAM message, LPARAM data) noexcept {
        auto* self=current_;
        if (code==HC_ACTION && self && self->active_.load()) {
            const bool down=message==WM_KEYDOWN || message==WM_SYSKEYDOWN;
            const bool up=message==WM_KEYUP || message==WM_SYSKEYUP;
            if (down || up) {
                const auto* event=reinterpret_cast<const KBDLLHOOKSTRUCT*>(data);
                const int slot=self->edges_.event(event->vkCode,down);
                self->echo_.store(self->edges_.echoHeld());
                if (slot>=0 && slot<5 &&
                    !PostThreadMessageW(self->dispatchId_,kSelection,static_cast<WPARAM>(slot),0))
                    self->failed_.store(true);
            }
        }
        return CallNextHookEx(nullptr,code,message,data);
    }
    void stopLocked() {
        active_.store(false);
        echo_.store(false);
        const auto id=hookId_.load();
        if (hook_.joinable()) {
            if (id) PostThreadMessageW(id,WM_QUIT,0,0);
            hook_.join();
        }
        hookId_.store(0);
        if (dispatch_.joinable()) {
            if (dispatchId_) PostThreadMessageW(dispatchId_,WM_QUIT,0,0);
            dispatch_.join();
        }
        dispatchId_=0;
        select_={};
    }
    std::mutex lifecycle_;
    KeyEdges edges_{Keys{}};
    Select select_;
    std::thread hook_, dispatch_;
    std::atomic<DWORD> hookId_{0};
    DWORD dispatchId_=0;
    std::atomic<bool> active_{false}, echo_{false}, failed_{false};
};
}
