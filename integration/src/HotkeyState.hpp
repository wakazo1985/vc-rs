#pragma once
#include <array>
#include <cstdint>

namespace voicebank {
// Integration state only. Windows key state is obtained through GetAsyncKeyState
// on the existing iPlug2 OnIdle timer. No input hook or new timer is installed.
using HotkeyMapping = std::array<int, 6>; // F-key numbers, not virtual-key codes.
inline constexpr HotkeyMapping kDefaultHotkeys{7,8,9,10,11,12};
inline bool ValidHotkeys(const HotkeyMapping& keys) noexcept {
  for (unsigned i=0;i<keys.size();++i) {
    if (keys[i]<1 || keys[i]>24) return false;
    for (unsigned j=0;j<i;++j) if(keys[i]==keys[j]) return false;
  }
  return true;
}
struct KeyResult { int character=-1; bool echo=false; };
class HotkeyState {
  unsigned previous=0;
public:
  // A key held during startup/remapping must first be released.
  void Reset(unsigned down) noexcept { previous=down; }
  KeyResult Update(unsigned down, int selected) noexcept {
    const unsigned pressed=down & ~previous;
    previous=down;
    KeyResult r;
    for(int i=0;i<5;++i)
      if((pressed & (1u<<i)) && i!=selected) r.character=i;
    r.echo=(down & (1u<<5))!=0;
    return r;
  }
};
}
