#include "HotkeyState.hpp"
#include <iostream>
using namespace voicebank;
#define CHECK(x) do { if (!(x)) { std::cerr << "FAIL line " << __LINE__ << "\n"; return 1; } } while(0)
int main(){
  CHECK(ValidHotkeys(kDefaultHotkeys));
  CHECK(!ValidHotkeys({7,8,9,10,11,11}));
  CHECK(!ValidHotkeys({0,8,9,10,11,12}));
  CHECK(ValidHotkeys({1,2,3,4,5,24}));
  HotkeyState state;
  int slot=0;
  for(int i=1;i<5;++i){
    auto r=state.Update(1u<<i,slot); CHECK(r.character==i); slot=i;
    CHECK(state.Update(1u<<i,slot).character==-1);
    CHECK(state.Update(0,slot).character==-1);
    CHECK(state.Update(1u<<i,slot).character==-1);
    state.Update(0,slot);
  }
  CHECK(state.Update(1,slot).character==0);
  CHECK(state.Update(32,0).echo);
  CHECK(state.Update(32,0).echo);
  auto r=state.Update(32|4,0); CHECK(r.echo && r.character==2);
  CHECK(!state.Update(4,2).echo);
  CHECK(state.Update(0,2).character==-1);
  state.Reset(2); CHECK(state.Update(2,0).character==-1);
  state.Update(0,0); CHECK(state.Update(2,0).character==1);
  std::cout << "Hotkey state tests passed (synthetic key states only)\n";
}
