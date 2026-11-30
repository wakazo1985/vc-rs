#include "AudioPackets.hpp"
#include <cassert>
#include <thread>
#include <atomic>
#include <array>
int main(){
  voicebank::SelectionEpoch s;
  assert(s.slot(s.get())==0);
  s.select(1);auto a=s.get();s.select(1);assert(s.get()==a);
  s.select(0);s.select(1);auto b=s.get();assert(b>a);
  s.discontinuity(a);assert(s.get()==b);s.restart();assert(s.get()>b&&s.slot(s.get())==1);
  voicebank::AudioPackets q(8);
  std::array<float,257> x{},y{},o{};x.fill(1);y.fill(2);
  assert(q.publish(x.data(),257,a)==257);
  assert(q.take(o.data(),13,a,64)==13&&o[12]==1);
  assert(q.publish(y.data(),257,b)==257);
  assert(q.take(o.data(),257,b,64)==257);
  for(auto f:o)assert(f==2);
  assert(q.publish(y.data(),257,b)==257);
  assert(q.take(o.data(),257,a,64)==0);
  assert(q.take(o.data(),257,b,64)==257);
  // Real concurrent producer and consumer, with multiple wraps.
  voicebank::AudioPackets concurrent(16);
  std::atomic<bool> bad{false};
  std::thread producer([&]{
    for(unsigned e=1;e<=1000;++e){
      std::array<float,128> samples{};samples.fill(static_cast<float>(e));
      while(concurrent.publish(samples.data(),128,e)!=128)std::this_thread::yield();
    }
  });
  for(unsigned e=1;e<=1000;++e){
    std::array<float,128> samples{};
    size_t n=0;while(n<128){n+=concurrent.take(samples.data()+n,128-n,e,64);std::this_thread::yield();}
    for(auto f:samples)if(f!=static_cast<float>(e))bad=true;
  }
  producer.join();assert(!bad);
}
