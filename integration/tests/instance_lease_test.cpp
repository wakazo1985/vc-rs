#include "http/LocalControl.hpp" // Winsock precedes Windows.h
#include <iostream>
#include <string>
#include <thread>

using namespace voicebank;
#define CHECK(x) do { if (!(x)) { std::cerr<<"FAIL "<<__LINE__<<"\n"; return 1; } } while(0)
static bool Child(const wchar_t* argument) {
  wchar_t path[32768]{};
  DWORD length=GetModuleFileNameW(nullptr,path,32768);
  if(!length||length>=32768)return false;
  std::wstring command=L"\""+std::wstring(path)+L"\" "+argument;
  STARTUPINFOW si{};si.cb=sizeof(si);
  PROCESS_INFORMATION pi{};
  if(!CreateProcessW(path,command.data(),nullptr,nullptr,FALSE,0,nullptr,nullptr,&si,&pi))return false;
  const auto wait=WaitForSingleObject(pi.hProcess,15000);
  if(wait==WAIT_TIMEOUT){TerminateProcess(pi.hProcess,1);WaitForSingleObject(pi.hProcess,5000);}
  DWORD code=1;
  bool ok=wait==WAIT_OBJECT_0&&GetExitCodeProcess(pi.hProcess,&code)&&code==0;
  CloseHandle(pi.hThread);CloseHandle(pi.hProcess);
  return ok;
}
int main(int argc,char** argv) {
  if(argc==2){
    InstanceLease lease;
    if(std::string(argv[1])=="--conflict"){
      CHECK(!lease.Acquire());CHECK(lease.Error()==ERROR_ALREADY_EXISTS);
      return 0;
    }
    if(std::string(argv[1])=="--free"){
      CHECK(lease.Acquire());CHECK(lease.Acquire());return 0;
    }
    return 1;
  }
  {
    InstanceLease owner;
    CHECK(owner.Acquire());CHECK(owner.Acquire());
    InstanceLease standby;
    CHECK(!standby.Acquire());CHECK(standby.Error()==ERROR_ALREADY_EXISTS);
    bool acquired=true;DWORD error=0;
    std::thread other([&]{InstanceLease candidate;acquired=candidate.Acquire();error=candidate.Error();});
    other.join();CHECK(!acquired);CHECK(error==ERROR_ALREADY_EXISTS);
    CHECK(Child(L"--conflict"));
    {
      LocalControl endpoint;
      CHECK(endpoint.Port()==kControlPort);
      LocalControl collision;CHECK(collision.Port()==-1);
    }
    // Closing the HTTP server must not release the ownership lease prematurely.
    CHECK(Child(L"--conflict"));
  }
  CHECK(Child(L"--free"));
  InstanceLease next;CHECK(next.Acquire());
  LocalControl endpoint;CHECK(endpoint.Port()==kControlPort);
  CHECK(Child(L"--conflict"));
  std::cout<<"STAGE12_OWNER_PASS same process, thread, child process, port collision and release/reacquire\n";
}
