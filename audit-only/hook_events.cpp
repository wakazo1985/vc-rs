#include "HotkeyState.hpp"
#include <chrono>
#include <thread>
#include <iostream>
#include <stdexcept>
using namespace voicebank;
using namespace std::chrono_literals;
void check(bool b,const char* s){if(!b)throw std::runtime_error(s);}
template<class F> void until(F f,const char* s){
  const auto end=std::chrono::steady_clock::now()+3s;
  while(std::chrono::steady_clock::now()<end){if(f())return;std::this_thread::sleep_for(5ms);}
  throw std::runtime_error(s);
}
void key(int n,bool down){
  INPUT input{};input.type=INPUT_KEYBOARD;input.ki.wVk=WORD(VK_F1+n-1);
  input.ki.dwFlags=down?0:KEYEVENTF_KEYUP;
  check(SendInput(1,&input,sizeof(input))==1,"SendInput failed (desktop or UIPI)");
}
void press(int n){key(n,true);key(n,false);}
void selection(HotkeyCapture& c,int expected){
  until([&]{const int n=c.TakeSelection();if(n>=0)check(n==expected,"wrong selection");return n==expected;},"selection not delivered");
}
int main(){
  HotkeyCapture c;
  const HotkeyMapping map{13,14,15,16,17,18},remap{19,20,21,22,23,24};
  try{
    check(c.Start(map),"hook registration failed");
    for(int n=13;n<=17;++n){press(n);selection(c,n-13);}
    key(14,true);selection(c,1);key(14,true);std::this_thread::sleep_for(50ms);check(c.TakeSelection()==-1,"repeat selected");
    key(14,false);press(14);selection(c,1);
    key(18,true);until([&]{return c.EchoHeld();},"echo down missing");
    press(16);selection(c,3);check(c.EchoHeld(),"character selection released echo");
    key(18,false);until([&]{return !c.EchoHeld();},"echo up missing");
    key(24,true);std::this_thread::sleep_for(50ms);
    check(c.Start(remap),"remap registration failed");
    check(!c.EchoHeld(),"held key activated on remap");
    key(24,false);key(24,true);until([&]{return c.EchoHeld();},"remapped echo failed");
    key(24,false);until([&]{return !c.EchoHeld();},"remapped echo release failed");
    press(14);std::this_thread::sleep_for(50ms);check(c.TakeSelection()==-1,"old key remained active");
    for(int n=19;n<=23;++n){press(n);selection(c,n-19);}
    for(int i=0;i<10;++i){c.Stop();check(!c.Active()&&!c.EchoHeld(),"stop failed");check(c.Start(remap),"restart failed");}
    press(19);selection(c,0);
    check(!c.Start({1,1,3,4,5,6})&&!c.Active()&&c.Error()==ERROR_INVALID_PARAMETER,"invalid mapping not reported");
    check(c.Start(map),"recovery after invalid mapping failed");press(17);selection(c,4);
    c.Stop();
    std::cout<<"WINDOWS_HOOK_EVENT_PASS: all five selections, repeat, hold, remap, ten restarts, invalid map recovery\n";
    return 0;
  }catch(const std::exception& e){
    c.Stop();
    for(int n=13;n<=24;++n){INPUT in{};in.type=INPUT_KEYBOARD;in.ki.wVk=WORD(VK_F1+n-1);in.ki.dwFlags=KEYEVENTF_KEYUP;SendInput(1,&in,sizeof(in));}
    std::cerr<<"WINDOWS_HOOK_EVENT_FAIL "<<e.what()<<" error="<<c.Error()<<"\n";return 1;
  }
}
