#include "HotkeyState.hpp"
#include <iostream>
#include <string>
using namespace voicebank;
#define CHECK(x) do { if (!(x)) { std::cerr << "FAIL line " << __LINE__ << "\n"; return 1; } } while(0)
#if defined(_WIN32)
static bool childLease(bool expectOwner){
  wchar_t exe[32768]{};
  if(!GetModuleFileNameW(nullptr,exe,32768))return false;
  std::wstring cmd=L"\""+std::wstring(exe)+L"\" "+(expectOwner?L"--lease-owner":L"--lease-blocked");
  STARTUPINFOW si{};si.cb=sizeof(si);PROCESS_INFORMATION pi{};
  if(!CreateProcessW(exe,cmd.data(),nullptr,nullptr,FALSE,0,nullptr,nullptr,&si,&pi))return false;
  CloseHandle(pi.hThread);
  const DWORD wait=WaitForSingleObject(pi.hProcess,10000);
  DWORD code=1;
  if(wait==WAIT_OBJECT_0)GetExitCodeProcess(pi.hProcess,&code);
  else {TerminateProcess(pi.hProcess,1);WaitForSingleObject(pi.hProcess,10000);}
  CloseHandle(pi.hProcess);
  return wait==WAIT_OBJECT_0&&code==0;
}
#endif
int main(int argc,char** argv){
#if defined(_WIN32)
  if(argc==2){
    const std::string mode=argv[1];
    InstanceLease lease;
    if(mode=="--lease-owner")return lease.Acquire()?0:1;
    if(mode=="--lease-blocked")return !lease.Acquire()&&lease.Error()==ERROR_ALREADY_EXISTS?0:1;
    return 2;
  }
  {
    InstanceLease first,second;
    CHECK(first.Acquire());
    CHECK(first.Acquire()); // idempotent
    CHECK(!second.Acquire()&&second.Error()==ERROR_ALREADY_EXISTS);
    CHECK(childLease(false));
    CHECK(!second.Acquire()); // no accidental ownership after child exits
  }
  CHECK(childLease(true)); // released on owner destruction
  {
    InstanceLease next;
    CHECK(next.Acquire());
    CHECK(childLease(false));
  }
  std::cout<<"STAGE12_LEASE_PASS same-process exclusion, cross-process exclusion, owner release and reacquisition\n";
#endif

  CHECK(ValidHotkeys(kDefaultHotkeys));
  CHECK(!ValidHotkeys({7,8,9,10,11,11}));
  CHECK(!ValidHotkeys({0,8,9,10,11,12}));
  CHECK(ValidHotkeys({1,2,3,4,5,24}));
  HotkeyEvents events;
  for (unsigned slot=0;slot<5;++slot) {
    events.Reset(); events.Event(slot,true); events.Event(slot,false);
    CHECK(events.TakeSelection()==static_cast<int>(slot));
    CHECK(events.TakeSelection()==-1);
  }
  events.Reset();
  events.Event(1,true); events.Event(1,false);
  CHECK(events.TakeSelection()==1); // full press/release between host polls
  CHECK(events.TakeSelection()==-1);
  events.Event(2,true); CHECK(events.TakeSelection()==2);
  events.Event(2,true); CHECK(events.TakeSelection()==-1);
  events.Event(2,false); events.Event(2,true); CHECK(events.TakeSelection()==2);
  events.Event(5,true); CHECK(events.EchoHeld());
  events.Event(3,true); events.Event(3,false); CHECK(events.TakeSelection()==3);
  CHECK(events.EchoHeld()); events.Event(5,false); CHECK(!events.EchoHeld());
  events.Reset(1u<<5); events.Event(5,true); CHECK(!events.EchoHeld());
  events.Event(5,false); events.Event(5,true); CHECK(events.EchoHeld());
  events.Reset(1u<<1); events.Event(1,true); CHECK(events.TakeSelection()==-1);
  events.Event(1,false); events.Event(1,true); CHECK(events.TakeSelection()==1);
  events.Event(3,true); events.Event(4,true); CHECK(events.TakeSelection()==4);
  events.Event(6,true); CHECK(events.TakeSelection()==-1);
  events.Reset();
  events.Event(5,true); const auto first=events.EchoState();
  CHECK(first & 1u);
  events.Event(5,true); CHECK(events.EchoState()==first);
  events.Event(5,false); events.Event(5,true);
  const auto second=events.EchoState();
  CHECK((second & 1u) && second!=first);
  events.Event(5,false); const auto released=events.EchoState();
  events.Event(5,false); CHECK(events.EchoState()==released);
  events.Reset(1u<<5); events.Event(5,true);
  CHECK(!events.EchoHeld());
  events.Event(5,false); events.Event(5,true);
  CHECK(events.EchoHeld() && events.EchoState()!=second);
  const auto third=events.EchoState();
  events.Reset(); events.Event(5,true);
  CHECK(events.EchoHeld() && events.EchoState()!=third);
  // Hook loss: recover a held character press and its release, without repeats.
  for (unsigned slot=0;slot<5;++slot) {
    events.Reset();
    const unsigned bit=1u<<slot;
    events.Reconcile(bit); CHECK(events.TakeSelection()==-1);
    events.Reconcile(bit); CHECK(events.TakeSelection()==static_cast<int>(slot));
    events.Reconcile(bit); CHECK(events.TakeSelection()==-1);
    events.Reconcile(0); events.Reconcile(0);
    events.Event(slot,true); CHECK(events.TakeSelection()==static_cast<int>(slot));
  }
  // A transient async-state mismatch must not undo a real press or release.
  events.Reset(); events.Event(5,true);
  const auto echo=events.EchoState();
  events.Reconcile(0); CHECK(events.EchoState()==echo);
  events.Reconcile(1u<<5); CHECK(events.EchoState()==echo);
  events.Reconcile(0); events.Reconcile(0); CHECK(!events.EchoHeld());
  events.Reconcile(1u<<5); CHECK(!events.EchoHeld());
  events.Reconcile(1u<<5); CHECK(events.EchoHeld());
  events.Event(5,false); events.Reconcile(1u<<5);
  events.Reconcile(0); CHECK(!events.EchoHeld());
  // A key held across start/remap must not activate until released/repressed.
  events.Reset((1u<<5)|(1u<<2));
  events.Reconcile((1u<<5)|(1u<<2)); events.Reconcile((1u<<5)|(1u<<2));
  CHECK(!events.EchoHeld()); CHECK(events.TakeSelection()==-1);
  events.Reconcile(0); events.Reconcile(0);
  events.Reconcile((1u<<5)|(1u<<2)); events.Reconcile((1u<<5)|(1u<<2));
  CHECK(events.EchoHeld()); CHECK(events.TakeSelection()==2);
  // Character selection remains independent of an active echo hold.
  events.Reconcile((1u<<5)|(1u<<4)); events.Reconcile((1u<<5)|(1u<<4));
  CHECK(events.EchoHeld()); CHECK(events.TakeSelection()==4);
  events.Reset();
  CHECK(!events.EchoHeld()); CHECK(events.TakeSelection()==-1);
  std::cout << "Hotkey state and event delivery tests passed; echo activation sequence verified\n";
  std::cout << "Stage08 missed transition recovery tests passed\n";
}
