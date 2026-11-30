#include "TaggedRing.hpp"
#include <cassert>
int main(){
    voicebank::TaggedRing r(8);
    float a[]={1,2,3,4},b[]={5,6,7,8},o[8]{};
    assert(r.push(a,4,9)==4);
    assert(r.popMatching(o,2,9,true)==2&&o[0]==1&&o[1]==2);
    assert(r.push(b,4,18)==4);
    assert(r.popMatching(o,4,18,true)==4&&o[0]==5&&o[3]==8);
    assert(r.push(a,2,19)==2);
    assert(r.popMatching(o,4,19,true)==0);
    assert(r.push(b,2,27)==2);
    assert(r.popMatching(o,4,19,true)==0);
    assert(r.popMatching(o,2,27,true)==2&&o[0]==5);
    assert(r.push(a,4,33)==4);
    assert(r.popMatching(o,4,32,true)==0);
    assert(r.popMatching(o,4,33,true)==4&&o[0]==1&&o[3]==4);
    assert(r.push(b,4,41)==4);
    assert(r.popMatching(o,4,49)==0);
    assert(r.readable()==0);
}
