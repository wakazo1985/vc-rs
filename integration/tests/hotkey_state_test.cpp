#include "HotkeyState.hpp"
#include <iostream>
using namespace voicebank;
#define CHECK(x) do { if (!(x)) { std::cerr << "FAIL line " << __LINE__ << "\n"; return 1; } } while(0)
int main(){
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
  std::cout << "Hotkey state and event delivery tests passed\n";
}
