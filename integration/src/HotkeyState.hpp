#pragma once
#include <array>
#include <cstdint>
#include <atomic>
#if defined(_WIN32)
#include <windows.h>
#include <future>
#include <thread>
#include <utility>
#endif

namespace voicebank {
// Only six configured function keys are handled. No keyboard text is stored.
using HotkeyMapping = std::array<int, 6>; // F-key numbers, not virtual-key codes.
inline constexpr HotkeyMapping kDefaultHotkeys{7,8,9,10,11,12};
inline bool ValidHotkeys(const HotkeyMapping& keys) noexcept {
  for (unsigned i=0;i<keys.size();++i) {
    if (keys[i]<1 || keys[i]>24) return false;
    for (unsigned j=0;j<i;++j) if(keys[i]==keys[j]) return false;
  }
  return true;
}
// Single producer (message thread), single consumer (host idle); last selection
// wins if multiple character presses precede a host idle. Echo level is separate.
class HotkeyEvents {
  unsigned down_=0;
  unsigned mismatch_=0;
  std::atomic<int> pending_{-1};
  std::array<std::atomic<uint64_t>,12> diagnosticCounts_{};
  // One snapshot contains both the held bit and the transition number.
  // A release/repress between audio callbacks must not look like one hold.
  // Single producer, including Reset only before start or after join.
  std::atomic<uint64_t> echoState_{0};
  void SetEcho(bool held) noexcept {
    if (((echoState_.load() & 1u) != 0) != held)
      echoState_.fetch_add(1);
  }
public:
  void Reset(unsigned down=0) noexcept {
    down_=down; mismatch_=0; pending_.store(-1); SetEcho(false);
  }
  void Event(unsigned slot, bool pressed) noexcept {
    if (slot>=6) return;
    const unsigned bit=1u<<slot;
    mismatch_ &= ~bit; // an actual hook event takes precedence
    if(((down_&bit)!=0)!=pressed)diagnosticCounts_[slot*2+(pressed?0:1)].fetch_add(1,std::memory_order_relaxed);
    if (!pressed) {
      down_ &= ~bit;
      if (slot==5) SetEcho(false);
      return;
    }
    if (down_ & bit) return; // auto-repeat or held during start/remap
    down_ |= bit;
    if (slot==5) SetEcho(true);
    else pending_.store(static_cast<int>(slot));
  }
  // Recover a missed event using two consecutive physical-state samples.
  // WH_KEYBOARD_LL is called before Windows updates async key state, so
  // a single contradictory sample must not reverse a valid hook event.
  void Reconcile(unsigned physicalDown) noexcept {
    const unsigned mismatch=(physicalDown ^ down_) & 0x3fu;
    const unsigned confirmed=mismatch & mismatch_;
    for (unsigned i=0;i<6;++i) {
      const unsigned bit=1u<<i;
      if (confirmed & bit) Event(i,(physicalDown & bit)!=0);
    }
    mismatch_=mismatch & ~confirmed;
  }
  int TakeSelection() noexcept { return pending_.exchange(-1); }
  std::array<uint64_t,12> DiagnosticCounts()const noexcept{std::array<uint64_t,12> out{};for(unsigned i=0;i<out.size();++i)out[i]=diagnosticCounts_[i].load(std::memory_order_relaxed);return out;}
  uint64_t EchoState() const noexcept { return echoState_.load(); }
  bool EchoHeld() const noexcept { return (EchoState() & 1u) != 0; }
};

#if defined(_WIN32)
// Microsoft CreateEventW: an existing named object returns ERROR_ALREADY_EXISTS.
// Keep only the first handle, with lifetime independent of an owning thread.
// Local namespace covers cooperating instances in the same Windows session.
class InstanceLease {
  HANDLE handle_=nullptr;
  DWORD error_=0;
public:
  static constexpr const wchar_t* Name=L"Local\\RVCRealtime.Rvcr.Rvcp.SingleControl";
  InstanceLease()=default;
  InstanceLease(const InstanceLease&)=delete;
  InstanceLease& operator=(const InstanceLease&)=delete;
  ~InstanceLease(){if(handle_)CloseHandle(handle_);}
  bool Acquire() noexcept {
    if(handle_)return true;
    SetLastError(ERROR_SUCCESS);
    HANDLE h=CreateEventW(nullptr,TRUE,FALSE,Name);
    const DWORD error=GetLastError();
    if(!h){error_=error;return false;}
    if(error==ERROR_ALREADY_EXISTS){CloseHandle(h);error_=error;return false;}
    handle_=h;error_=0;return true;
  }
  DWORD Error()const noexcept{return error_;}
};
// Windows low-level keyboard events run on a dedicated message thread.
// The callback does not suppress events, log keys, allocate or perform I/O.
// Raw Input registration is deliberately avoided inside a plugin DLL.
class HotkeyCapture {
  HotkeyEvents events_;
  HotkeyMapping keys_=kDefaultHotkeys;
  std::thread thread_;
  HANDLE stopEvent_=nullptr;
  std::atomic<DWORD> threadId_{0};
  std::atomic<bool> active_{false};
  std::atomic<DWORD> error_{0};
  static inline thread_local HotkeyCapture* instance_=nullptr;
  // Recovery only: normal presses/releases still use the Windows hook.
  static constexpr DWORD kRecoveryPollMs=10;
  unsigned PhysicalDown() const noexcept {
    unsigned down=0;
    for (unsigned i=0;i<keys_.size();++i)
      if (GetAsyncKeyState(VK_F1+keys_[i]-1)&0x8000) down|=1u<<i;
    return down;
  }

  static LRESULT CALLBACK Hook(int code, WPARAM message, LPARAM data) noexcept {
    if (code==HC_ACTION && instance_) {
      const auto* key=reinterpret_cast<const KBDLLHOOKSTRUCT*>(data);
      if (message==WM_KEYDOWN || message==WM_SYSKEYDOWN ||
          message==WM_KEYUP || message==WM_SYSKEYUP) {
        for (unsigned i=0;i<instance_->keys_.size();++i) {
          if (key->vkCode==static_cast<DWORD>(VK_F1+instance_->keys_[i]-1)) {
            instance_->events_.Event(i,message==WM_KEYDOWN || message==WM_SYSKEYDOWN);
            break;
          }
        }
      }
    }
    return CallNextHookEx(nullptr,code,message,data);
  }
  void Run(std::promise<bool> initialized) {
    MSG msg{};
    PeekMessageW(&msg,nullptr,0,0,PM_NOREMOVE); // ensure thread message queue exists
    threadId_.store(GetCurrentThreadId());
    HMODULE module=nullptr;
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                           GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           reinterpret_cast<LPCWSTR>(&Hook), &module)) {
      error_.store(GetLastError()); initialized.set_value(false); return;
    }
    instance_=this;
    const HHOOK hook=SetWindowsHookExW(WH_KEYBOARD_LL,&Hook,module,0);
    if (!hook) {
      error_.store(GetLastError()); instance_=nullptr;
      initialized.set_value(false); return;
    }
    events_.Reset(PhysicalDown());
    active_.store(true);
    initialized.set_value(true);
    // Microsoft MsgWaitForMultipleObjectsEx: a stop event remains
    // signaled even if the message queue cannot accept another message.
    // Microsoft LowLevelKeyboardProc: hooks may be silently removed;
    // GetAsyncKeyState must be queried outside the callback.
    // https://learn.microsoft.com/windows/win32/winmsg/lowlevelkeyboardproc
    // https://learn.microsoft.com/windows/win32/api/winuser/nf-winuser-getasynckeystate
    bool quit=false;
    auto lastPoll=GetTickCount64();
    while (!quit) {
      const DWORD wait=MsgWaitForMultipleObjectsEx(1,&stopEvent_,kRecoveryPollMs,QS_ALLINPUT,MWMO_INPUTAVAILABLE);
      if (wait==WAIT_OBJECT_0) break;
      if (wait!=WAIT_OBJECT_0+1 && wait!=WAIT_TIMEOUT) { error_.store(GetLastError()); break; }
      if (wait==WAIT_OBJECT_0+1) {
        while (PeekMessageW(&msg,nullptr,0,0,PM_REMOVE)) {
          if (msg.message==WM_QUIT || WaitForSingleObject(stopEvent_,0)==WAIT_OBJECT_0) { quit=true; break; }
          TranslateMessage(&msg); DispatchMessageW(&msg);
          // Bound message draining so unrelated input cannot starve recovery.
          if (GetTickCount64()-lastPoll>=kRecoveryPollMs) break;
        }
      }
      const auto now=GetTickCount64();
      if (!quit && now-lastPoll>=kRecoveryPollMs) {
        events_.Reconcile(PhysicalDown());
        lastPoll=now;
      }
    }
    UnhookWindowsHookEx(hook);
    instance_=nullptr;
    active_.store(false);
    events_.Reset();
  }
public:
  HotkeyCapture()=default;
  HotkeyCapture(const HotkeyCapture&)=delete;
  HotkeyCapture& operator=(const HotkeyCapture&)=delete;
  ~HotkeyCapture(){Stop();}
  bool Start(const HotkeyMapping& keys) {
    Stop();
    if (!ValidHotkeys(keys)) { error_.store(ERROR_INVALID_PARAMETER); return false; }
    keys_=keys; error_.store(0);
    stopEvent_=CreateEventW(nullptr,TRUE,FALSE,nullptr);
    if (!stopEvent_) { error_.store(GetLastError()); return false; }
    std::promise<bool> initialized; auto ready=initialized.get_future();
    try { thread_=std::thread(&HotkeyCapture::Run,this,std::move(initialized)); }
    catch (...) { error_.store(ERROR_NOT_ENOUGH_MEMORY); Stop(); return false; }
    const bool ok=ready.get();
    if (!ok) Stop();
    return ok;
  }
  void Stop() noexcept {
    if (thread_.joinable()) {
      if (!SetEvent(stopEvent_)) {
        error_.store(GetLastError());
        if (active_.load() && !PostThreadMessageW(threadId_.load(),WM_QUIT,0,0))
          error_.store(GetLastError());
      }
      thread_.join();
    }
    if (stopEvent_) { CloseHandle(stopEvent_); stopEvent_=nullptr; }
    active_.store(false); threadId_.store(0); events_.Reset();
  }
  bool Active() const noexcept { return active_.load(); }
  DWORD Error() const noexcept { return error_.load(); }
  int TakeSelection() noexcept { return events_.TakeSelection(); }
  std::array<uint64_t,12> DiagnosticCounts()const noexcept{return events_.DiagnosticCounts();}
  uint64_t EchoState() const noexcept { return active_.load() ? events_.EchoState() : 0; }
  bool EchoHeld() const noexcept { return (EchoState() & 1u) != 0; }
};
#endif
}
